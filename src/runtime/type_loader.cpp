#include "runtime/type_loader.h"

#include "runtime/class_builder.h"

#include <functional>

#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/time_types.h"
#include "sen/kernel/type_specs_utils.h"

#include <exception>
#include <filesystem>
#include <limits>
#include <optional>
#include <set>
#include <type_traits>
#include <unordered_map>
#include <variant>

namespace godot_sen
{

namespace
{

std::vector<std::filesystem::path> toPaths(const std::vector<std::string>& in)
{
  std::vector<std::filesystem::path> out;
  out.reserve(in.size());
  for (const auto& s: in)
  {
    out.push_back(std::filesystem::u8path(s));
  }
  return out;
}

void collect(const sen::lang::TypeSetContext& context,
             std::set<std::string>& seen,
             std::vector<sen::ConstTypeHandle<sen::CustomType>>& out)
{
  for (const auto& set: context)
  {
    for (const auto& type: set.types)
    {
      if (seen.insert(std::string(type->getQualifiedName())).second)
      {
        out.push_back(type);
      }
    }
  }
}

template <typename T>
std::pair<double, double> limitsOf()
{
  return {static_cast<double>(std::numeric_limits<T>::lowest()), static_cast<double>(std::numeric_limits<T>::max())};
}

/// The range the Sen C++ generator gives a quantity without an explicit one (quantity_decl.j2:
/// std::numeric_limits<ValueType>::lowest() / max(), stored as f64).
std::pair<double, double> numericLimits(const sen::kernel::NumericType& numeric)
{
  using sen::kernel::IntegralType;
  using sen::kernel::RealType;
  return std::visit(
    [](const auto& v) -> std::pair<double, double>
    {
      using V = std::decay_t<decltype(v)>;
      if constexpr (std::is_same_v<V, IntegralType>)
      {
        switch (v)
        {
          case IntegralType::uint8Type: return limitsOf<uint8_t>();
          case IntegralType::int16Type: return limitsOf<int16_t>();
          case IntegralType::uint16Type: return limitsOf<uint16_t>();
          case IntegralType::int32Type: return limitsOf<int32_t>();
          case IntegralType::uint32Type: return limitsOf<uint32_t>();
          case IntegralType::int64Type: return limitsOf<int64_t>();
          case IntegralType::uint64Type: return limitsOf<uint64_t>();
        }
        return limitsOf<int64_t>();
      }
      else
      {
        return v == RealType::float32Type ? limitsOf<float>() : limitsOf<double>();
      }
    },
    numeric);
}

/// Rewrites a type spec the way the Sen C++ generator would have produced the type: references to aliases point
/// at the aliased type (a generated alias is a C++ `using`, so it has no meta type of its own) and quantities
/// without a range get the element type's limits.
void canonicalizeSpec(sen::kernel::CustomTypeSpec& spec, const std::function<void(std::string&)>& resolve)
{
  using namespace sen::kernel;
  std::visit(
    [&](auto& data)
    {
      using D = std::decay_t<decltype(data)>;
      if constexpr (std::is_same_v<D, QuantityTypeSpec>)
      {
        const auto [lo, hi] = numericLimits(data.elementType);
        if (!data.minValue.has_value())
        {
          data.minValue = lo;
        }
        if (!data.maxValue.has_value())
        {
          data.maxValue = hi;
        }
      }
      else if constexpr (std::is_same_v<D, SequenceTypeSpec>)
      {
        resolve(data.elementType);
      }
      else if constexpr (std::is_same_v<D, StructTypeSpec>)
      {
        for (auto& f: data.fields)
        {
          resolve(f.type);
        }
        resolve(data.parent);
      }
      else if constexpr (std::is_same_v<D, VariantTypeSpec>)
      {
        for (auto& f: data.fields)
        {
          resolve(f.type);
        }
      }
      else if constexpr (std::is_same_v<D, OptionalTypeSpec>)
      {
        resolve(data.type);
      }
      else if constexpr (std::is_same_v<D, ClassTypeSpec>)
      {
        auto method = [&](MethodSpec& m)
        {
          resolve(m.returnType);
          for (auto& a: m.args)
          {
            resolve(a.type);
          }
        };
        for (auto& p: data.properties)
        {
          resolve(p.type);
        }
        for (auto& m: data.methods)
        {
          method(m);
        }
        for (auto& e: data.events)
        {
          for (auto& a: e.args)
          {
            resolve(a.type);
          }
        }
        method(data.constructor);
      }
    },
    spec.data);
}

}  // namespace

/// Sen's native time types (sen.Duration, sen.TimeStamp), or nothing for any other name.
static std::optional<sen::ConstTypeHandle<sen::CustomType>> nativeTimeType(std::string_view qualifiedName)
{
  for (sen::ConstTypeHandle<sen::CustomType> native: {sen::ConstTypeHandle<sen::CustomType>(sen::DurationType::get()),
                                                      sen::ConstTypeHandle<sen::CustomType>(sen::TimestampType::get())})
  {
    if (native->getQualifiedName() == qualifiedName)
    {
      return native;
    }
  }
  return std::nullopt;
}

std::vector<sen::ConstTypeHandle<sen::CustomType>> canonicalizeTypes(
  const std::vector<sen::ConstTypeHandle<sen::CustomType>>& parsed,
  const sen::CustomTypeRegistry& knownTypes,
  std::vector<std::string>& errors)
{
  // dependency order, dependencies included
  sen::CustomTypeRegistry order;
  for (const auto& type: parsed)
  {
    order.add(type);
  }
  const auto inOrder = order.getAllInOrder();

  // alias name -> aliased type name (as written in the specs)
  std::unordered_map<std::string, std::string> aliases;
  for (const auto* type: inOrder)
  {
    if (type->isAliasType())
    {
      const auto spec = sen::kernel::makeCustomTypeSpec(type);
      aliases[spec.qualifiedName] = std::get<sen::kernel::AliasTypeSpec>(spec.data).aliasedType;
    }
  }
  auto resolve = [&aliases](std::string& name)
  {
    for (int depth = 0; depth < 64; ++depth)
    {
      auto itr = aliases.find(name);
      if (itr == aliases.end())
      {
        return;
      }
      name = itr->second;
    }
  };

  sen::CustomTypeRegistry built;
  std::vector<sen::ConstTypeHandle<sen::CustomType>> out;
  for (const auto* type: inOrder)
  {
    if (type->isAliasType())
    {
      continue;
    }
    if (auto known = knownTypes.get(std::string(type->getQualifiedName())); known && !known.value()->isAliasType())
    {
      continue;  // already defined (natively, or by an imported package): dependents resolve to that one
    }
    // the parser defines Sen's time types as plain quantities; compiled code uses the native ones (other kind, hash)
    if (auto native = nativeTimeType(type->getQualifiedName()))
    {
      built.add(*native);
      out.push_back(*native);
      continue;
    }
    try
    {
      auto spec = sen::kernel::makeCustomTypeSpec(type);
      canonicalizeSpec(spec, resolve);
      auto rebuilt = sen::kernel::buildNonNativeType(spec, knownTypes, built);
      if (const auto* cls = rebuilt->asClassType())
      {
        rebuilt = withProxyMakers(*cls);  // usable by the kernel (remote and local proxies)
      }
      built.add(rebuilt);
      out.push_back(std::move(rebuilt));
    }
    catch (const std::exception& e)
    {
      errors.push_back(std::string(type->getQualifiedName()) + ": " + e.what());
    }
  }
  return out;
}

TypeLoadResult loadTypes(const TypeSources& sources)
{
  TypeLoadResult result;
  std::set<std::string> seen;

  if (!sources.fomDirs.empty())
  {
    try
    {
      const auto context = sen::lang::parseFomDocuments(
        toPaths(sources.fomDirs), toPaths(sources.fomExtensions), toPaths(sources.fomMappings), sources.settings);
      collect(context, seen, result.types);
    }
    catch (const std::exception& e)
    {
      result.errors.push_back(std::string("FOM types: ") + e.what());
    }
  }

  if (!sources.stlFiles.empty())
  {
    const auto includes = toPaths(sources.stlIncludes);
    sen::lang::TypeSetContext context;
    for (const auto& file: sources.stlFiles)
    {
      try
      {
        std::ignore = sen::lang::readTypesFile(std::filesystem::u8path(file), includes, context, sources.settings);
      }
      catch (const std::exception& e)
      {
        result.errors.push_back("STL types (" + file + "): " + e.what());
      }
    }
    collect(context, seen, result.types);
  }

  return result;
}

std::size_t registerTypes(sen::CustomTypeRegistry& registry,
                          const std::vector<sen::ConstTypeHandle<sen::CustomType>>& types,
                          std::vector<std::string>& conflicts)
{
  std::size_t added = 0;
  for (const auto& type: types)
  {
    const std::string name(type->getQualifiedName());
    if (auto existing = registry.get(name))
    {
      if (existing.value()->getHash() != type->getHash())
      {
        conflicts.push_back(name);
      }
      continue;
    }
    registry.add(type);
    ++added;
  }
  return added;
}

}  // namespace godot_sen

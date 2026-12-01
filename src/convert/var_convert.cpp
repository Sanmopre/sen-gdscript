#include "convert/var_convert.h"

#include "sen/core/base/class_helpers.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/variant_type.h"

#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <limits>
#include <string>

using godot::Array;
using godot::Dictionary;
using godot::String;
using godot::Variant;

namespace godot_sen
{

namespace
{

String toGd(std::string_view s) { return String::utf8(s.data(), static_cast<int>(s.size())); }

std::string toStd(const String& s)
{
  auto cs = s.utf8();
  return std::string(cs.get_data(), static_cast<size_t>(cs.length()));
}

int64_t clampU64(uint64_t v)
{
  return v > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ? std::numeric_limits<int64_t>::max()
                                                                        : static_cast<int64_t>(v);
}

/// Generic conversion, no type information.
Variant genericToVariant(const sen::Var& var)
{
  return std::visit(sen::Overloaded {[](const std::monostate&) -> Variant { return Variant(); },
                                     [](bool v) -> Variant { return v; },
                                     [](uint8_t v) -> Variant { return static_cast<int64_t>(v); },
                                     [](int16_t v) -> Variant { return static_cast<int64_t>(v); },
                                     [](uint16_t v) -> Variant { return static_cast<int64_t>(v); },
                                     [](int32_t v) -> Variant { return static_cast<int64_t>(v); },
                                     [](uint32_t v) -> Variant { return static_cast<int64_t>(v); },
                                     [](int64_t v) -> Variant { return v; },
                                     [](uint64_t v) -> Variant { return clampU64(v); },
                                     [](float v) -> Variant { return static_cast<double>(v); },
                                     [](double v) -> Variant { return v; },
                                     [](const sen::Duration& v) -> Variant { return static_cast<int64_t>(v.getNanoseconds()); },
                                     [](const sen::TimeStamp& v) -> Variant
                                     { return static_cast<int64_t>(v.sinceEpoch().getNanoseconds()); },
                                     [](const std::string& v) -> Variant { return toGd(v); },
                                     [](const sen::VarList& v) -> Variant
                                     {
                                       Array arr;
                                       for (const auto& e: v)
                                       {
                                         arr.push_back(genericToVariant(e));
                                       }
                                       return arr;
                                     },
                                     [](const sen::VarMap& v) -> Variant
                                     {
                                       Dictionary d;
                                       for (const auto& [k, e]: v)
                                       {
                                         d[toGd(k)] = genericToVariant(e);
                                       }
                                       return d;
                                     },
                                     [](const sen::KeyedVar& v) -> Variant
                                     {
                                       Dictionary d;
                                       d["key"] = static_cast<int64_t>(std::get<0>(v));
                                       d["type"] = String::num_int64(std::get<0>(v));
                                       d["value"] = std::get<1>(v) ? genericToVariant(*std::get<1>(v)) : Variant();
                                       return d;
                                     }},
                    static_cast<const sen::Var::ValueType&>(var));
}

const sen::Type* resolveAlias(const sen::Type* type)
{
  while (type != nullptr && type->isAliasType())
  {
    type = type->asAliasType()->getAliasedType().type();
  }
  return type;
}

// -------------------------------------------------------------------------------------------------
// Godot -> Sen
// -------------------------------------------------------------------------------------------------

class FromVariant: public sen::TypeVisitor
{
public:
  explicit FromVariant(const Variant& v): v_(v) {}
  sen::Var result;

  void apply(const sen::Type& type) override
  {
    throw ConversionError("unsupported Sen type " + std::string(type.getName()));
  }

  void apply(const sen::BoolType&) override { result = static_cast<bool>(v_); }
  void apply(const sen::UInt8Type&) override { result = static_cast<uint8_t>(asInt()); }
  void apply(const sen::Int16Type&) override { result = static_cast<int16_t>(asInt()); }
  void apply(const sen::UInt16Type&) override { result = static_cast<uint16_t>(asInt()); }
  void apply(const sen::Int32Type&) override { result = static_cast<int32_t>(asInt()); }
  void apply(const sen::UInt32Type&) override { result = static_cast<uint32_t>(asInt()); }
  void apply(const sen::Int64Type&) override { result = static_cast<int64_t>(asInt()); }
  void apply(const sen::UInt64Type&) override { result = static_cast<uint64_t>(asInt()); }
  void apply(const sen::Float32Type&) override { result = static_cast<float>(asFloat()); }
  void apply(const sen::Float64Type&) override { result = asFloat(); }
  void apply(const sen::DurationType&) override { result = sen::Duration(std::chrono::nanoseconds(asInt())); }
  void apply(const sen::TimestampType&) override
  {
    result = sen::TimeStamp(sen::Duration(std::chrono::nanoseconds(asInt())));
  }

  void apply(const sen::StringType&) override
  {
    expect(v_.get_type() == Variant::STRING || v_.get_type() == Variant::STRING_NAME, "String");
    result = toStd(String(v_));
  }

  void apply(const sen::EnumType& type) override
  {
    if (v_.get_type() == Variant::INT)
    {
      const auto key = static_cast<uint32_t>(static_cast<int64_t>(v_));
      if (type.getEnumFromKey(key) == nullptr)
      {
        throw ConversionError("invalid key " + std::to_string(key) + " for enum " +
                              std::string(type.getQualifiedName()));
      }
      result = key;
      return;
    }
    expect(v_.get_type() == Variant::STRING || v_.get_type() == Variant::STRING_NAME, "int or String");
    const auto name = toStd(String(v_));
    const auto* e = type.getEnumFromName(name);
    if (e == nullptr)
    {
      throw ConversionError("invalid enumerator '" + name + "' for enum " + std::string(type.getQualifiedName()));
    }
    result = e->key;
  }

  void apply(const sen::StructType& type) override
  {
    const Dictionary dict = asDict();
    sen::VarMap map;
    for (const auto& field: type.getAllFields())
    {
      const String key = toGd(field.name);
      if (!dict.has(key))
      {
        throw ConversionError("missing field '" + field.name + "' for struct " + std::string(type.getQualifiedName()));
      }
      map.try_emplace(field.name, fromVariant(dict[key], *field.type));
    }
    result = std::move(map);
  }

  void apply(const sen::VariantType& type) override
  {
    const Dictionary dict = asDict();
    const sen::VariantField* field = nullptr;
    if (dict.has("key"))
    {
      field = type.getFieldFromKey(static_cast<uint32_t>(static_cast<int64_t>(dict["key"])));
    }
    else if (dict.has("type"))
    {
      const auto name = toStd(String(dict["type"]));
      for (const auto& f: type.getFields())
      {
        if (toStd(typeName(*f.type)) == name || std::string(f.type->getName()) == name)
        {
          field = &f;
          break;
        }
      }
    }
    if (field == nullptr)
    {
      throw ConversionError("variant value for " + std::string(type.getQualifiedName()) +
                            " needs a valid 'key' or 'type' entry");
    }
    result = sen::KeyedVar(field->key, std::make_shared<sen::Var>(fromVariant(dict["value"], *field->type)));
  }

  void apply(const sen::SequenceType& type) override
  {
    sen::VarList list;
    if (v_.get_type() == Variant::PACKED_BYTE_ARRAY)
    {
      godot::PackedByteArray bytes = v_;
      list.reserve(bytes.size());
      for (int64_t i = 0; i < bytes.size(); ++i)
      {
        list.push_back(fromVariant(static_cast<int64_t>(bytes[i]), *type.getElementType()));
      }
    }
    else
    {
      expect(v_.get_type() == Variant::ARRAY || (v_.get_type() >= Variant::PACKED_INT32_ARRAY &&
                                                  v_.get_type() <= Variant::PACKED_VECTOR4_ARRAY),
             "Array");
      Array arr = v_;
      list.reserve(arr.size());
      for (int64_t i = 0; i < arr.size(); ++i)
      {
        list.push_back(fromVariant(arr[i], *type.getElementType()));
      }
    }
    if (auto max = type.getMaxSize(); max.has_value() && list.size() > *max)
    {
      throw ConversionError("sequence " + std::string(type.getQualifiedName()) + " accepts at most " +
                            std::to_string(*max) + " elements");
    }
    result = std::move(list);
  }

  void apply(const sen::QuantityType& type) override { result = fromVariant(v_, *type.getElementType()); }
  void apply(const sen::AliasType& type) override { result = fromVariant(v_, *type.getAliasedType()); }

  void apply(const sen::OptionalType& type) override
  {
    if (v_.get_type() == Variant::NIL)
    {
      result = {};
    }
    else
    {
      result = fromVariant(v_, *type.getType());
    }
  }

private:
  void expect(bool cond, const char* what) const
  {
    if (!cond)
    {
      throw ConversionError(std::string("expected ") + what + ", got " +
                            toStd(Variant::get_type_name(v_.get_type())));
    }
  }

  int64_t asInt() const
  {
    expect(v_.get_type() == Variant::INT || v_.get_type() == Variant::FLOAT || v_.get_type() == Variant::BOOL, "int");
    return static_cast<int64_t>(v_);
  }

  double asFloat() const
  {
    expect(v_.get_type() == Variant::INT || v_.get_type() == Variant::FLOAT, "float");
    return static_cast<double>(v_);
  }

  Dictionary asDict() const
  {
    if (v_.get_type() == Variant::DICTIONARY)
    {
      return v_;
    }
    if (v_.get_type() == Variant::OBJECT)
    {
      // generated GDScript classes (SenStruct / SenVariant) expose to_dict()
      godot::Object* obj = v_;
      if (obj != nullptr && obj->has_method("to_dict"))
      {
        return obj->call("to_dict");
      }
    }
    expect(false, "Dictionary or an object with to_dict()");
    return {};
  }

  const Variant& v_;
};

}  // namespace

// -------------------------------------------------------------------------------------------------
// Sen -> Godot
// -------------------------------------------------------------------------------------------------

Variant toVariant(const sen::Var& var, const sen::Type* type)
{
  type = resolveAlias(type);
  if (type == nullptr || var.isEmpty())
  {
    return genericToVariant(var);
  }

  if (const auto* opt = type->asOptionalType())
  {
    return toVariant(var, opt->getType().type());
  }

  if (const auto* q = type->asQuantityType())
  {
    return toVariant(var, q->getElementType().type());
  }

  if (const auto* en = type->asEnumType())
  {
    if (var.holds<std::string>())
    {
      const auto* e = en->getEnumFromName(var.get<std::string>());
      return e ? Variant(static_cast<int64_t>(e->key)) : Variant(toGd(var.get<std::string>()));
    }
    return genericToVariant(var);
  }

  if (const auto* st = type->asStructType())
  {
    if (!var.holds<sen::VarMap>())
    {
      return genericToVariant(var);
    }
    const auto& map = var.get<sen::VarMap>();
    Dictionary d;
    for (const auto& field: st->getAllFields())
    {
      auto itr = map.find(field.name);
      d[toGd(field.name)] = itr == map.end() ? Variant() : toVariant(itr->second, field.type.type());
    }
    return d;
  }

  if (const auto* vt = type->asVariantType())
  {
    if (!var.holds<sen::KeyedVar>())
    {
      return genericToVariant(var);
    }
    const auto& kv = var.get<sen::KeyedVar>();
    const auto* field = vt->getFieldFromKey(std::get<0>(kv));
    Dictionary d;
    d["key"] = static_cast<int64_t>(std::get<0>(kv));
    d["type"] = field ? typeName(*field->type) : String::num_int64(std::get<0>(kv));
    d["value"] = std::get<1>(kv) ? toVariant(*std::get<1>(kv), field ? field->type.type() : nullptr) : Variant();
    return d;
  }

  if (const auto* seq = type->asSequenceType())
  {
    if (!var.holds<sen::VarList>())
    {
      return genericToVariant(var);
    }
    Array arr;
    for (const auto& e: var.get<sen::VarList>())
    {
      arr.push_back(toVariant(e, seq->getElementType().type()));
    }
    return arr;
  }

  if (type->isRealType())
  {
    return var.holds<float>() ? Variant(static_cast<double>(var.get<float>())) : genericToVariant(var);
  }

  return genericToVariant(var);
}

sen::Var fromVariant(const Variant& value, const sen::Type& type)
{
  FromVariant visitor(value);
  type.accept(visitor);
  return std::move(visitor.result);
}

// -------------------------------------------------------------------------------------------------
// Introspection
// -------------------------------------------------------------------------------------------------

String typeName(const sen::Type& type)
{
  if (const auto* custom = type.asCustomType())
  {
    auto qn = custom->getQualifiedName();
    if (!qn.empty())
    {
      return toGd(qn);
    }
  }
  return toGd(type.getName());
}

Dictionary describeType(const sen::Type& type, bool recursive)
{
  Dictionary d;
  d["name"] = typeName(type);
  d["description"] = toGd(type.getDescription());

  auto sub = [recursive](const sen::Type& t) -> Variant
  { return recursive ? Variant(describeType(t, false)) : Variant(typeName(t)); };

  if (type.isVoidType())
  {
    d["kind"] = "void";
  }
  else if (type.isBoolType())
  {
    d["kind"] = "bool";
  }
  else if (type.isRealType())
  {
    d["kind"] = "float";
  }
  else if (type.isIntegralType())
  {
    d["kind"] = "int";
  }
  else if (type.isStringType())
  {
    d["kind"] = "string";
  }
  else if (type.isDurationType())
  {
    d["kind"] = "duration";
  }
  else if (type.isTimestampType())
  {
    d["kind"] = "timestamp";
  }
  else if (const auto* en = type.asEnumType())
  {
    d["kind"] = "enum";
    Dictionary values;
    for (const auto& e: en->getEnums())
    {
      values[toGd(e.name)] = static_cast<int64_t>(e.key);
    }
    d["values"] = values;
  }
  else if (const auto* st = type.asStructType())
  {
    d["kind"] = "struct";
    Array fields;
    for (const auto& f: st->getAllFields())
    {
      Dictionary fd;
      fd["name"] = toGd(f.name);
      fd["description"] = toGd(f.description);
      fd["type"] = sub(*f.type);
      fields.push_back(fd);
    }
    d["fields"] = fields;
    if (auto parent = st->getParent())
    {
      d["parent"] = typeName(*parent.value());
    }
  }
  else if (const auto* vt = type.asVariantType())
  {
    d["kind"] = "variant";
    Array fields;
    for (const auto& f: vt->getFields())
    {
      Dictionary fd;
      fd["key"] = static_cast<int64_t>(f.key);
      fd["type"] = sub(*f.type);
      fields.push_back(fd);
    }
    d["fields"] = fields;
  }
  else if (const auto* seq = type.asSequenceType())
  {
    d["kind"] = "sequence";
    d["element"] = sub(*seq->getElementType());
    if (auto max = seq->getMaxSize())
    {
      d["max_size"] = static_cast<int64_t>(*max);
    }
    d["fixed_size"] = seq->hasFixedSize();
  }
  else if (const auto* opt = type.asOptionalType())
  {
    d["kind"] = "optional";
    d["element"] = sub(*opt->getType());
  }
  else if (const auto* q = type.asQuantityType())
  {
    d["kind"] = "quantity";
    d["element"] = typeName(*q->getElementType());
    if (auto unit = q->getUnit(); unit.has_value() && unit.value() != nullptr)
    {
      d["unit"] = toGd(unit.value()->getAbbreviation());
    }
    if (auto mn = q->getMinValue())
    {
      d["min"] = *mn;
    }
    if (auto mx = q->getMaxValue())
    {
      d["max"] = *mx;
    }
  }
  else if (const auto* al = type.asAliasType())
  {
    d["kind"] = "alias";
    d["element"] = sub(*al->getAliasedType());
  }
  else if (const auto* cls = type.asClassType())
  {
    d["kind"] = "class";
    Array parents;
    for (const auto& p: cls->getParents())
    {
      parents.push_back(typeName(*p));
    }
    d["parents"] = parents;
  }
  else
  {
    d["kind"] = "unknown";
  }
  return d;
}

}  // namespace godot_sen

#include "gd_generator.h"

#include "embedded_templates.h"
#include "naming.h"

#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/variant_type.h"

#include <inja/environment.hpp>
#include <inja/template.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace sen_godot
{

namespace
{

using Json = nlohmann::json;

/// Every set in `typeSets` plus everything they import, imports first, each set once.
void collectTypeSets(const sen::lang::TypeSet& set,
                     std::unordered_set<const sen::lang::TypeSet*>& seen,
                     std::vector<const sen::lang::TypeSet*>& ordered)
{
  if (!seen.insert(&set).second)
  {
    return;
  }
  for (const auto* imported: set.importedSets)
  {
    collectTypeSets(*imported, seen, ordered);
  }
  ordered.push_back(&set);
}

[[nodiscard]] std::vector<const sen::lang::TypeSet*> collectTypeSets(const sen::lang::TypeSetContext& typeSets)
{
  std::unordered_set<const sen::lang::TypeSet*> seen;
  std::vector<const sen::lang::TypeSet*> ordered;
  for (const auto& set: typeSets)
  {
    collectTypeSets(set, seen, ordered);
  }
  return ordered;
}

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error("sen-gdgen: " + message); }

[[nodiscard]] std::string kindOf(const sen::CustomType& type)
{
  if (type.isClassType())
  {
    return "class";
  }
  if (type.isStructType())
  {
    return "struct";
  }
  if (type.isEnumType())
  {
    return "enum";
  }
  if (type.isVariantType())
  {
    return "variant";
  }
  if (type.isSequenceType())
  {
    return "sequence";
  }
  if (type.isOptionalType())
  {
    return "optional";
  }
  if (type.isQuantityType())
  {
    return "quantity";
  }
  if (type.isAliasType())
  {
    return "alias";
  }
  fail("unsupported type kind for " + std::string(type.getQualifiedName()));
}

/// The script a type's script extends. Sen classes may have several parents; GDScript allows one,
/// so the first is used. Structs keep their single parent.
[[nodiscard]] std::string baseClassOf(const sen::CustomType& type)
{
  if (type.isClassType())
  {
    const auto& parents = type.asClassType()->getParents();
    return parents.empty() ? "SenObject" : gdClassName(parents.front()->getQualifiedName());
  }
  if (type.isStructType())
  {
    if (const auto parent = type.asStructType()->getParent())
    {
      return gdClassName(parent.value()->getQualifiedName());
    }
  }
  return "RefCounted";
}

/// The description split into lines, for `##` doc comments.
[[nodiscard]] Json docLines(std::string_view description)
{
  Json lines = Json::array();
  std::size_t start = 0;
  while (start < description.size())
  {
    auto end = description.find('\n', start);
    if (end == std::string_view::npos)
    {
      end = description.size();
    }
    auto line = description.substr(start, end - start);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\r' || line.back() == '\t'))
    {
      line.remove_suffix(1);
    }
    lines.push_back(std::string(line));
    start = end + 1;
  }
  // Leading and trailing blank lines carry nothing.
  while (!lines.empty() && lines.back().get<std::string>().empty())
  {
    lines.erase(lines.size() - 1);
  }
  while (!lines.empty() && lines.front().get<std::string>().empty())
  {
    lines.erase(0);
  }
  return lines;
}

/// Lines as the text after `##`: a space before each non-empty one, so blank lines stay bare.
[[nodiscard]] Json commentLines(const Json& lines)
{
  Json result = Json::array();
  for (const auto& line: lines)
  {
    const auto text = line.get<std::string>();
    result.push_back(text.empty() ? text : " " + text);
  }
  return result;
}

/// A GDScript number literal for `value`: integral text for integer quantities, otherwise the
/// shortest text that reads back exactly, always with a `.` or exponent so it parses as a float.
[[nodiscard]] std::string numberLiteral(double value, bool integral)
{
  if (std::isinf(value))
  {
    return value > 0 ? "INF" : "-INF";
  }
  if (integral)
  {
    return std::to_string(static_cast<long long>(value));
  }
  std::array<char, 64> buffer {};
  const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  std::string text(buffer.data(), ec == std::errc() ? end : buffer.data());
  if (text.find_first_of(".en") == std::string::npos)
  {
    text += ".0";
  }
  return text;
}

/// The type behind any chain of aliases.
[[nodiscard]] const sen::Type& resolveAliases(const sen::Type& type)
{
  const sen::Type* current = &type;
  while (current->isAliasType())
  {
    current = current->asAliasType()->getAliasedType().type();
  }
  return *current;
}

/// How a Sen type appears in GDScript: its static type, default value, and the expressions that
/// turn a wire (JSON-decoded) value into it and back.
///
/// Named custom types delegate to their own script's `from_wire`/`to_wire`, so each conversion is
/// written once, in that script. Built-ins are converted inline.
class TypeMapper
{
public:
  /// Static type for declarations. "Variant" when GDScript cannot be more precise.
  [[nodiscard]] static std::string annotation(const sen::Type& type)
  {
    if (type.isBoolType())
    {
      return "bool";
    }
    if (type.isUInt64Type())
    {
      // Above 2^63 - 1 it stays the decimal string, so it is either an int or a String.
      return "Variant";
    }
    if (type.isIntegralType() || type.isDurationType())
    {
      return "int";
    }
    if (type.isRealType())
    {
      return "float";
    }
    if (type.isStringType() || type.isTimestampType())
    {
      return "String";
    }
    if (type.isEnumType())
    {
      return gdClassName(type.asCustomType()->getQualifiedName()) + ".Value";
    }
    if (type.isStructType() || type.isVariantType())
    {
      return gdClassName(type.asCustomType()->getQualifiedName());
    }
    if (type.isSequenceType())
    {
      const auto element = annotation(*type.asSequenceType()->getElementType());
      // Typed arrays cannot nest, and Array[Variant] is just Array.
      if (element == "Variant" || element.rfind("Array", 0) == 0)
      {
        return "Array";
      }
      return "Array[" + element + "]";
    }
    if (type.isOptionalType())
    {
      // Only object types can hold null; an absent int or enum needs a Variant.
      const auto& inner = *type.asOptionalType()->getType();
      const auto& resolved = resolveAliases(inner);
      return resolved.isStructType() || resolved.isVariantType() ? annotation(inner) : "Variant";
    }
    if (type.isAliasType())
    {
      return annotation(*type.asAliasType()->getAliasedType());
    }
    if (type.isQuantityType())
    {
      return annotation(*type.asQuantityType()->getElementType());
    }
    // Object references and anything else travel as they are.
    return "Variant";
  }

  [[nodiscard]] static std::string defaultValue(const sen::Type& type)
  {
    if (type.isBoolType())
    {
      return "false";
    }
    if (type.isIntegralType() || type.isDurationType())
    {
      return "0";
    }
    if (type.isRealType())
    {
      return "0.0";
    }
    if (type.isStringType() || type.isTimestampType())
    {
      return "\"\"";
    }
    if (type.isEnumType())
    {
      return annotation(type) + "." + firstEnumerator(*type.asEnumType());
    }
    if (type.isStructType())
    {
      return gdClassName(type.asCustomType()->getQualifiedName()) + ".new()";
    }
    if (type.isSequenceType())
    {
      return "[]";
    }
    if (type.isAliasType())
    {
      return defaultValue(*type.asAliasType()->getAliasedType());
    }
    if (type.isQuantityType())
    {
      return defaultValue(*type.asQuantityType()->getElementType());
    }
    return "null";
  }

  /// Expression turning the wire value `wire` into the GDScript value.
  [[nodiscard]] static std::string decode(const sen::Type& type, const std::string& wire)
  {
    if (type.isBoolType())
    {
      return "bool(" + wire + ")";
    }
    if (type.isInt64Type() || type.isDurationType())
    {
      return "SenCodec.decode_i64(" + wire + ")";
    }
    if (type.isUInt64Type())
    {
      return "SenCodec.decode_u64(" + wire + ")";
    }
    if (type.isIntegralType())
    {
      // JSON numbers decode to float in Godot.
      return "int(" + wire + ")";
    }
    if (type.isRealType())
    {
      return "float(" + wire + ")";
    }
    if (type.isStringType() || type.isTimestampType())
    {
      return "str(" + wire + ")";
    }
    if (isScripted(type))
    {
      return gdClassName(type.asCustomType()->getQualifiedName()) + ".from_wire(" + wire + ")";
    }
    return wire;
  }

  /// Expression turning the GDScript value `value` into its wire value.
  [[nodiscard]] static std::string encode(const sen::Type& type, const std::string& value)
  {
    if (type.isInt64Type() || type.isUInt64Type() || type.isDurationType())
    {
      return "SenCodec.encode_int64(" + value + ")";
    }
    if (type.isStructType() || type.isVariantType())
    {
      return value + ".to_wire()";
    }
    if (isScripted(type))
    {
      return gdClassName(type.asCustomType()->getQualifiedName()) + ".to_wire(" + value + ")";
    }
    return value;
  }

  [[nodiscard]] static std::string firstEnumerator(const sen::EnumType& type)
  {
    const auto enums = type.getEnums();
    if (enums.empty())
    {
      fail(std::string(type.getQualifiedName()) + " has no enumerators");
    }
    return gdConstantName(enums[0].name);
  }

private:
  /// Custom types with a generated script that converts them. Duration and TimeStamp are Sen
  /// quantities but built in, so they have no script.
  [[nodiscard]] static bool isScripted(const sen::Type& type)
  {
    return type.isCustomType() && !type.isClassType() && !type.isDurationType() && !type.isTimestampType();
  }
};

/// Names taken in one script's scope, so generated members never collide or shadow each other.
class Scope
{
public:
  explicit Scope(std::string owner, std::set<std::string> inherited = {})
    : owner_(std::move(owner)), names_(std::move(inherited))
  {
  }

  /// Takes `name` for `what`; fails generation if something already took it.
  void claim(const std::string& name, const std::string& what)
  {
    if (const auto [it, inserted] = owners_.emplace(name, what); !inserted || names_.count(name) != 0)
    {
      fail(owner_ + ": " + what + " maps to '" + name + "', which " +
           (inserted ? std::string("an inherited member already uses") : it->second + " already uses"));
    }
    names_.insert(name);
  }

  /// `base`, or `base` with `_` appended until it is free. For locals and parameters, which only
  /// need to avoid shadowing.
  [[nodiscard]] std::string fresh(std::string base, const std::set<std::string>& alsoAvoid = {}) const
  {
    while (names_.count(base) != 0 || alsoAvoid.count(base) != 0)
    {
      base.push_back('_');
    }
    return base;
  }

  [[nodiscard]] const std::set<std::string>& names() const noexcept { return names_; }

private:
  std::string owner_;
  std::set<std::string> names_;
  std::map<std::string, std::string> owners_;  // name -> what took it here
};

/// Members of the generated base scripts that subclasses must not redeclare.
const std::set<std::string>& senObjectMembers()
{
  static const std::set<std::string> names {"property_changed",
                                            "event_received",
                                            "object_name",
                                            "interest_name",
                                            "client",
                                            "untyped_properties",
                                            "sen_qualified_name",
                                            "sen_kind",
                                            "sen_receive_property",
                                            "sen_receive_event",
                                            "_sen_apply_property",
                                            "_sen_apply_event",
                                            "_sen_invoke",
                                            "_sen_set_property",
                                            "_sen_read_only"};
  return names;
}

const std::set<std::string>& structMembers()
{
  static const std::set<std::string> names {
    "sen_qualified_name", "sen_kind", "from_wire", "to_wire", "_sen_read", "_sen_write"};
  return names;
}

/// Members of a class besides its first parent's: its own, plus those of any further parents,
/// since GDScript only extends the first. Keyed by Sen name, in declaration order.
template <typename List, typename Getter>
[[nodiscard]] List membersBeyondFirstParent(const sen::ClassType& type, Getter get)
{
  constexpr auto all = sen::ClassType::SearchMode::includeParents;
  const auto& parents = type.getParents();
  if (parents.empty())
  {
    return get(type, all);
  }
  std::unordered_set<std::string_view> inherited;
  for (const auto& member: get(*parents.front(), all))
  {
    inherited.insert(member->getName());
  }
  List result;
  for (const auto& member: get(type, all))
  {
    if (inherited.count(member->getName()) == 0)
    {
      result.push_back(member);
    }
  }
  return result;
}

}  // namespace

class GdGenerator::Impl
{
public:
  Impl()
  {
    // Statement blocks only. inja's default line-statement marker is `##`, which is GDScript's doc
    // comment, so move it to something GDScript never contains.
    env_.set_line_statement("%%%");
    env_.set_trim_blocks(true);
    env_.set_lstrip_blocks(true);
    env_.include_template("header", env_.parse(std::string(templates::header)));
    env_.include_template("identity", env_.parse(std::string(templates::identity)));
    kindTemplates_.emplace("class", env_.parse(std::string(templates::class_type)));
    kindTemplates_.emplace("struct", env_.parse(std::string(templates::struct_type)));
    kindTemplates_.emplace("enum", env_.parse(std::string(templates::enum_type)));
    kindTemplates_.emplace("variant", env_.parse(std::string(templates::variant_type)));
    kindTemplates_.emplace("sequence", env_.parse(std::string(templates::sequence_type)));
    kindTemplates_.emplace("optional", env_.parse(std::string(templates::optional_type)));
    kindTemplates_.emplace("quantity", env_.parse(std::string(templates::quantity_type)));
    kindTemplates_.emplace("alias", env_.parse(std::string(templates::alias_type)));
    registryTemplate_ = env_.parse(std::string(templates::registry));
  }

  FileContents generate(const sen::lang::TypeSetContext& typeSets)
  {
    FileContents outputs;
    std::map<std::string, std::string> classNameOwner;  // class_name -> qualified name
    std::map<std::string, std::string> pathOwner;       // relative path -> qualified name
    std::unordered_set<std::string> written;
    Json registry = Json::array();

    for (const auto* set: collectTypeSets(typeSets))
    {
      for (const auto& type: set->types)
      {
        const std::string qualifiedName(type->getQualifiedName());
        if (!written.insert(qualifiedName).second)
        {
          continue;
        }

        const auto className = gdClassName(qualifiedName);
        const auto path = gdScriptPath(qualifiedName);
        claim(classNameOwner, className, qualifiedName, "class_name");
        claim(pathOwner, path.generic_string(), qualifiedName, "file path");

        const auto kind = kindOf(*type);
        Json data;
        data["source"] = std::filesystem::path(set->fileName).filename().generic_string();
        data["className"] = className;
        data["baseClass"] = baseClassOf(*type);
        data["qualifiedName"] = qualifiedName;
        data["kind"] = kind;
        data["doc"] = commentLines(docLines(type->getDescription()));
        addKindData(*type, data);
        outputs.emplace(path, env_.render(kindTemplates_.at(kind), data));

        registry.push_back({{"qualifiedName", qualifiedName}, {"path", path.generic_string()}});
      }
    }

    outputs.emplace("sen_registry.gd", env_.render(registryTemplate_, Json {{"entries", registry}}));
    return outputs;
  }

private:
  void addKindData(const sen::CustomType& type, Json& data)
  {
    if (type.isClassType())
    {
      addClassData(*type.asClassType(), data);
    }
    else if (type.isStructType())
    {
      addStructData(*type.asStructType(), data);
    }
    else if (type.isEnumType())
    {
      addEnumData(*type.asEnumType(), data);
    }
    else if (type.isVariantType())
    {
      addVariantData(*type.asVariantType(), data);
    }
    else if (type.isSequenceType())
    {
      const auto& sequence = *type.asSequenceType();
      data["annotation"] = TypeMapper::annotation(sequence);
      data["elementDecode"] = TypeMapper::decode(*sequence.getElementType(), "element");
      data["elementEncode"] = TypeMapper::encode(*sequence.getElementType(), "element");
      if (const auto maxSize = sequence.getMaxSize())
      {
        data["maxSize"] = *maxSize;
        data["fixedSize"] = sequence.hasFixedSize();
      }
    }
    else if (type.isOptionalType())
    {
      const auto& inner = *type.asOptionalType()->getType();
      data["annotation"] = TypeMapper::annotation(type);
      data["innerDecode"] = TypeMapper::decode(inner, "wire");
      data["innerEncode"] = TypeMapper::encode(inner, "value");
    }
    else if (type.isQuantityType())
    {
      addQuantityData(*type.asQuantityType(), data);
    }
    else if (type.isAliasType())
    {
      const auto& aliased = *type.asAliasType()->getAliasedType();
      data["annotation"] = TypeMapper::annotation(aliased);
      data["decode"] = TypeMapper::decode(aliased, "wire");
      data["encode"] = TypeMapper::encode(aliased, "value");
    }
  }

  /// Names a struct's own fields take, plus everything it inherits.
  const std::set<std::string>& structScope(const sen::StructType& type)
  {
    if (const auto it = structScopes_.find(&type); it != structScopes_.end())
    {
      return it->second;
    }
    const auto parent = type.getParent();
    Scope scope(std::string(type.getQualifiedName()),
                parent ? structScope(*parent.value()) : structMembers());
    for (const auto& field: type.getFields())
    {
      scope.claim(gdIdentifier(field.name), "field " + field.name);
    }
    return structScopes_.emplace(&type, scope.names()).first->second;
  }

  void addStructData(const sen::StructType& type, Json& data)
  {
    std::ignore = structScope(type);

    Json fields = Json::array();
    for (const auto& field: type.getFields())
    {
      fields.push_back({{"name", field.name},
                        {"gdName", gdIdentifier(field.name)},
                        {"doc", commentLines(docLines(field.description))},
                        {"annotation", TypeMapper::annotation(*field.type)},
                        {"default", TypeMapper::defaultValue(*field.type)},
                        {"decode", TypeMapper::decode(*field.type, "wire[\"" + field.name + "\"]")},
                        {"encode", TypeMapper::encode(*field.type, gdIdentifier(field.name))}});
    }

    bool hasWireFields = !fields.empty();
    for (auto parent = type.getParent(); parent && !hasWireFields; parent = parent.value()->getParent())
    {
      hasWireFields = !parent.value()->getFields().empty();
    }

    const bool hasParent = type.getParent().has_value();
    data["fields"] = std::move(fields);
    data["hasParent"] = hasParent;
    data["hasBody"] = hasParent || !data["fields"].empty();
    data["wireParam"] = data["hasBody"].get<bool>() ? "wire" : "_wire";
    data["hasWireFields"] = hasWireFields;
  }

  static void addEnumData(const sen::EnumType& type, Json& data)
  {
    Scope scope(std::string(type.getQualifiedName()));
    Json enumerators = Json::array();
    for (const auto& enumerator: type.getEnums())
    {
      const auto gdName = gdConstantName(enumerator.name);
      scope.claim(gdName, "enumerator " + enumerator.name);
      enumerators.push_back({{"name", enumerator.name},
                             {"gdName", gdName},
                             {"key", enumerator.key},
                             {"doc", commentLines(docLines(enumerator.description))}});
    }
    data["enumerators"] = std::move(enumerators);
    data["first"] = TypeMapper::firstEnumerator(type);
  }

  static void addVariantData(const sen::VariantType& type, Json& data)
  {
    Scope scope(std::string(type.getQualifiedName()),
                {"sen_qualified_name", "sen_kind", "from_wire", "to_wire", "type", "value", "TYPES"});
    // The wire tags an alternative with its type's qualified name, or a built-in's plain name.
    // Alternatives sharing a type (FOM variants do this) therefore look the same on the wire, and
    // Sen reads such a tag as the first of them, so they get one entry here.
    const auto tagOf = [](const sen::Type& armType)
    { return std::string(armType.isCustomType() ? armType.asCustomType()->getQualifiedName() : armType.getName()); };
    std::map<std::string, std::size_t> sharing;  // tag -> alternatives with it
    for (const auto& field: type.getFields())
    {
      ++sharing[tagOf(*field.type)];
    }

    Json arms = Json::array();
    std::set<std::string> seen;
    for (const auto& field: type.getFields())
    {
      const auto& armType = *field.type;
      const auto tag = tagOf(armType);
      if (!seen.insert(tag).second)
      {
        continue;
      }
      auto doc = docLines(field.description);
      if (const auto count = sharing.at(tag); count > 1)
      {
        doc.push_back("Sen declares " + std::to_string(count) + " alternatives of this type; the wire cannot tell them apart.");
      }
      const auto gdName = snakeCase(armType.getName());
      scope.claim("of_" + gdName, "alternative " + tag);
      scope.claim("is_" + gdName, "alternative " + tag);
      arms.push_back({{"tag", tag},
                      {"gdName", gdName},
                      {"doc", commentLines(doc)},
                      {"annotation", TypeMapper::annotation(armType)},
                      {"decode", TypeMapper::decode(armType, "inner")},
                      {"encode", TypeMapper::encode(armType, "value")}});
    }
    if (arms.empty())
    {
      fail(std::string(type.getQualifiedName()) + " has no alternatives");
    }
    data["arms"] = std::move(arms);
  }

  static void addQuantityData(const sen::QuantityType& type, Json& data)
  {
    const auto& element = *type.getElementType();
    data["annotation"] = TypeMapper::annotation(element);
    data["decode"] = TypeMapper::decode(element, "wire");
    data["encode"] = TypeMapper::encode(element, "value");
    if (const auto unit = type.getUnit(); unit && !unit.value()->getAbbreviation().empty())
    {
      data["unitAbbreviation"] = std::string(unit.value()->getAbbreviation());
      data["unitName"] = std::string(unit.value()->getNamePlural());
    }
    const bool integral = element.isIntegralType();
    if (const auto min = type.getMinValue())
    {
      data["minValue"] = numberLiteral(*min, integral);
    }
    if (const auto max = type.getMaxValue())
    {
      data["maxValue"] = numberLiteral(*max, integral);
    }
  }

  /// Names a class's script declares, plus everything it inherits.
  const std::set<std::string>& classScope(const sen::ClassType& type)
  {
    if (const auto it = classScopes_.find(&type); it != classScopes_.end())
    {
      return it->second;
    }
    auto data = classMembers(type);
    return classScopes_.emplace(&type, data.second).first->second;
  }

  /// The members of `type`'s script, as template data, and the names its scope ends up holding.
  std::pair<Json, std::set<std::string>> classMembers(const sen::ClassType& type)
  {
    const auto& parents = type.getParents();
    Scope scope(std::string(type.getQualifiedName()),
                parents.empty() ? senObjectMembers() : classScope(*parents.front()));

    const auto properties = membersBeyondFirstParent<sen::PropertyList>(
      type, [](const sen::ClassType& cls, auto mode) { return cls.getProperties(mode); });
    const auto events = membersBeyondFirstParent<sen::EventList>(
      type, [](const sen::ClassType& cls, auto mode) { return cls.getEvents(mode); });
    auto methods = membersBeyondFirstParent<sen::MethodList>(
      type, [](const sen::ClassType& cls, auto mode) { return cls.getMethods(mode); });
    // Property accessors are reached through the properties, and local-only methods cannot be
    // called over the wire.
    methods.erase(std::remove_if(methods.begin(),
                                 methods.end(),
                                 [](const auto& method)
                                 {
                                   return method->getLocalOnly() || !std::holds_alternative<sen::NonPropertyRelated>(
                                                                      method->getPropertyRelation());
                                 }),
                  methods.end());

    // Claim every member name first, so locals and parameters can avoid all of them.
    for (const auto& property: properties)
    {
      const std::string name(property->getName());
      // Only the bare name can hit a reserved word; the derived ones use the plain snake_case.
      const auto snake = snakeCase(name);
      scope.claim(gdIdentifier(name), "property " + name);
      scope.claim("_" + snake, "property " + name);
      if (isDynamic(*property))
      {
        scope.claim(snake + "_changed", "property " + name);
      }
      if (property->getCategory() == sen::PropertyCategory::dynamicRW)
      {
        scope.claim("set_" + snake, "property " + name);
      }
    }
    for (const auto& event: events)
    {
      scope.claim(gdIdentifier(event->getName()), "event " + std::string(event->getName()));
    }
    for (const auto& method: methods)
    {
      scope.claim(gdIdentifier(method->getName()), "method " + std::string(method->getName()));
    }

    Json propertyData = Json::array();
    for (const auto& property: properties)
    {
      const auto& propertyType = *property->getType();
      const auto snake = snakeCase(property->getName());
      const auto setterParam = scope.fresh("value");
      propertyData.push_back({{"name", std::string(property->getName())},
                              {"gdName", gdIdentifier(property->getName())},
                              {"backing", "_" + snake},
                              {"signal", snake + "_changed"},
                              {"setter", "set_" + snake},
                              {"setterParam", setterParam},
                              {"setterEncode", TypeMapper::encode(propertyType, setterParam)},
                              {"doc", commentLines(docLines(property->getDescription()))},
                              {"dynamic", isDynamic(*property)},
                              {"writable", property->getCategory() == sen::PropertyCategory::dynamicRW},
                              {"annotation", TypeMapper::annotation(propertyType)},
                              {"default", TypeMapper::defaultValue(propertyType)},
                              // Godot warns about an enum variable without a default, even one
                              // that only wraps the backing field.
                              {"enum", resolveAliases(propertyType).isEnumType()},
                              {"decode", TypeMapper::decode(propertyType, scope.fresh("wire"))}});
    }

    Json eventData = Json::array();
    const auto wireArgs = scope.fresh("wire_args");
    for (const auto& event: events)
    {
      const auto params = parameters(*event, scope);
      std::string decodedArgs;
      std::string emitArgs;
      const auto args = event->getArgs();
      for (std::size_t i = 0; i < args.size(); ++i)
      {
        const auto separator = i == 0 ? "" : ", ";
        decodedArgs += separator + TypeMapper::decode(*args[i].type, wireArgs + "[" + std::to_string(i) + "]");
        emitArgs += separator + scope.fresh("args") + "[" + std::to_string(i) + "]";
      }
      eventData.push_back({{"name", std::string(event->getName())},
                           {"gdName", gdIdentifier(event->getName())},
                           {"doc", commentLines(callableDoc(*event, params))},
                           {"params", params.declaration},
                           {"argCount", args.size()},
                           {"decodedArgs", decodedArgs},
                           {"emitArgs", emitArgs}});
    }

    Json methodData = Json::array();
    for (const auto& method: methods)
    {
      const auto params = parameters(*method, scope);
      const auto wireLocal = scope.fresh("wire", params.names);
      const auto& returnType = *method->getReturnType();
      std::string wireArgsList;
      const auto args = method->getArgs();
      for (std::size_t i = 0; i < args.size(); ++i)
      {
        wireArgsList += (i == 0 ? "" : ", ") + TypeMapper::encode(*args[i].type, params.ordered[i]);
      }
      const bool returnsValue = !returnType.isVoidType();
      methodData.push_back({{"name", std::string(method->getName())},
                            {"gdName", gdIdentifier(method->getName())},
                            {"doc", commentLines(callableDoc(*method, params))},
                            {"params", params.declaration},
                            {"wireArgs", wireArgsList},
                            {"wireLocal", wireLocal},
                            {"returnsValue", returnsValue},
                            {"returnAnnotation", returnsValue ? TypeMapper::annotation(returnType) : "void"},
                            {"returnDefault", returnsValue ? TypeMapper::defaultValue(returnType) : ""},
                            {"returnDecode", returnsValue ? TypeMapper::decode(returnType, wireLocal) : ""}});
    }

    Json data;
    data["properties"] = std::move(propertyData);
    data["events"] = std::move(eventData);
    data["methods"] = std::move(methodData);
    data["locals"] = {{"wire", scope.fresh("wire")},
                      {"property", scope.fresh("property")},
                      {"event", scope.fresh("event")},
                      {"wireArgs", wireArgs},
                      {"args", scope.fresh("args")}};
    return {std::move(data), scope.names()};
  }

  void addClassData(const sen::ClassType& type, Json& data)
  {
    auto [members, names] = classMembers(type);
    classScopes_.emplace(&type, std::move(names));
    data.update(members);
  }

  /// A callable's arguments as GDScript parameters, renamed where they would shadow a member.
  struct Parameters
  {
    std::string declaration;           // `a: int, b: float`
    std::vector<std::string> ordered;  // GDScript names in order
    std::set<std::string> names;
  };

  [[nodiscard]] static Parameters parameters(const sen::Callable& callable, const Scope& scope)
  {
    Parameters result;
    for (const auto& arg: callable.getArgs())
    {
      const auto name = scope.fresh(gdIdentifier(arg.name), result.names);
      if (!result.declaration.empty())
      {
        result.declaration += ", ";
      }
      result.declaration += name + ": " + TypeMapper::annotation(*arg.type);
      result.ordered.push_back(name);
      result.names.insert(name);
    }
    return result;
  }

  /// The callable's description, then one line per described argument.
  [[nodiscard]] static Json callableDoc(const sen::Callable& callable, const Parameters& params)
  {
    auto lines = docLines(callable.getDescription());
    const auto args = callable.getArgs();
    for (std::size_t i = 0; i < args.size(); ++i)
    {
      const auto argLines = docLines(args[i].description);
      if (argLines.empty())
      {
        continue;
      }
      if (!lines.empty() && i == 0)
      {
        lines.push_back("");
      }
      lines.push_back("[param " + params.ordered[i] + "]: " + argLines.front().get<std::string>());
      for (std::size_t line = 1; line < argLines.size(); ++line)
      {
        lines.push_back(argLines[line]);
      }
    }
    return lines;
  }

  [[nodiscard]] static bool isDynamic(const sen::Property& property)
  {
    const auto category = property.getCategory();
    return category == sen::PropertyCategory::dynamicRO || category == sen::PropertyCategory::dynamicRW;
  }

  static void claim(std::map<std::string, std::string>& owners,
                    const std::string& key,
                    const std::string& qualifiedName,
                    std::string_view what)
  {
    const auto [it, inserted] = owners.emplace(key, qualifiedName);
    if (!inserted)
    {
      fail(it->second + " and " + qualifiedName + " both map to the " + std::string(what) + " '" + key + "'");
    }
  }

  inja::Environment env_;
  std::map<std::string, inja::Template> kindTemplates_;
  inja::Template registryTemplate_;
  std::unordered_map<const sen::StructType*, std::set<std::string>> structScopes_;
  std::unordered_map<const sen::ClassType*, std::set<std::string>> classScopes_;
};

GdGenerator::GdGenerator(): pimpl_(std::make_unique<Impl>()) {}
GdGenerator::~GdGenerator() = default;

GdGenerator::FileContents GdGenerator::generate(const sen::lang::TypeSetContext& typeSets)
{
  return pimpl_->generate(typeSets);
}

}  // namespace sen_godot

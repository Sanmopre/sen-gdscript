#include "codegen/gdscript_generator.h"

#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/variant_type.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>

namespace godot_sen
{

namespace
{

const std::set<std::string>& gdKeywords()
{
  static const std::set<std::string> words = {
    "if",     "elif",       "else",    "for",     "while",   "match",  "when",       "break",   "continue",
    "pass",   "return",     "class",   "class_name", "extends", "is",   "in",         "as",      "self",
    "super",  "signal",     "func",    "static",  "const",   "enum",   "var",        "breakpoint", "preload",
    "await",  "yield",      "assert",  "void",    "PI",      "TAU",    "INF",        "NAN",     "and",
    "or",     "not",        "true",    "false",   "null",    "trait",  "namespace",  "abstract", "tool",
    "onready", "export",    "get",     "set",
    // Object / RefCounted API
    "free",   "call",       "callv",   "connect", "disconnect", "emit_signal", "get_class", "is_class",
    "notification", "to_string", "get_meta", "set_meta", "has_meta", "has_method", "get_script", "set_script",
    "reference", "unreference", "init_ref", "get_reference_count", "get_property_list", "get_method_list",
    "get_signal_list", "is_connected", "has_signal", "get_instance_id", "duplicate", "new", "propagate_call",
    "set_deferred", "call_deferred", "get_indexed", "set_indexed", "is_queued_for_deletion", "cancel_free",
    "tr", "tr_n", "can_translate_messages", "set_message_translation", "get_incoming_connections",
    "property_can_revert", "property_get_revert", "add_user_signal", "has_user_signal", "remove_user_signal",
    "is_blocking_signals", "set_block_signals", "notify_property_list_changed", "get_meta_list",
    "remove_meta", "get_signal_connection_list", "get_class_name", "script_changed", "property_list_changed",
    "_init", "_ready", "_notification", "_get", "_set", "_to_string", "_get_property_list",
    // our base classes
    "sen_object", "removed", "get_sen_class", "from_dict", "to_dict", "SEN_TYPE", "SEN_CLASS", "KEYS", "make", "is_valid",
    "_invoke", "_bind", "_plain", "_as_dict", "_sen_dispatch_property", "_sen_dispatch_event",
    "_on_property_changed", "_on_event_received", "_on_removed", "get_object_name", "describe"};
  return words;
}

std::string sanitizeIdentifier(std::string_view in)
{
  std::string out;
  out.reserve(in.size() + 1);
  for (char c: in)
  {
    out.push_back(std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '_');
  }
  if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0])))
  {
    out.insert(out.begin(), '_');
  }
  return out;
}

std::string pascal(std::string_view in)
{
  std::string out;
  bool up = true;
  for (char c: in)
  {
    if (!std::isalnum(static_cast<unsigned char>(c)))
    {
      up = true;
      continue;
    }
    out.push_back(up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
    up = false;
  }
  if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0])))
  {
    out.insert(out.begin(), '_');
  }
  return out;
}

std::string escape(std::string_view s)
{
  std::string out;
  for (char c: s)
  {
    switch (c)
    {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(c);
    }
  }
  return out;
}

/// "## line" doc comments, indented.
std::string doc(std::string_view text, const std::string& indent)
{
  if (text.empty())
  {
    return {};
  }
  std::string out;
  std::istringstream ss {std::string(text)};
  std::string line;
  while (std::getline(ss, line))
  {
    if (!line.empty() && line.back() == '\r')
    {
      line.pop_back();
    }
    out += indent + "## " + line + "\n";
  }
  return out;
}

const sen::Type* unalias(const sen::Type* t)
{
  while (t != nullptr && t->isAliasType())
  {
    t = t->asAliasType()->getAliasedType().type();
  }
  return t;
}

std::string senTypeName(const sen::Type& type)
{
  if (const auto* c = type.asCustomType(); c && !c->getQualifiedName().empty())
  {
    return std::string(c->getQualifiedName());
  }
  return std::string(type.getName());
}

/// Unique name within `used`, appending "_" until free; records it.
std::string claim(std::string name, std::set<std::string>& used)
{
  while (used.count(name) != 0 || gdKeywords().count(name) != 0)
  {
    name += "_";
  }
  used.insert(name);
  return name;
}

}  // namespace

GDScriptGenerator::GDScriptGenerator(GeneratorOptions options): options_(std::move(options)) {}

// -------------------------------------------------------------------------------------------------
// Naming
// -------------------------------------------------------------------------------------------------

std::string GDScriptGenerator::fileFor(const sen::lang::TypeSet& set) const
{
  std::string stem = std::filesystem::path(set.fileName).stem().string();
  if (stem.empty())
  {
    std::string joined;
    for (const auto& p: set.package)
    {
      joined += (joined.empty() ? "" : "_") + p;
    }
    stem = joined;
  }
  std::string out;
  for (char c: stem)
  {
    out.push_back(std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(c)) : '_');
  }
  return out + ".gd";
}

std::string GDScriptGenerator::pkgClassFor(const sen::lang::TypeSet& set) const
{
  return options_.classPrefix + pascal(std::filesystem::path(fileFor(set)).stem().string());
}

std::string GDScriptGenerator::innerName(const sen::CustomType& type)
{
  auto itr = refs_.find(std::string(type.getQualifiedName()));
  return itr == refs_.end() ? std::string() : itr->second.inner;
}

std::string GDScriptGenerator::memberName(const std::string& name, const std::set<std::string>& extraReserved) const
{
  std::string out = sanitizeIdentifier(name);
  while (gdKeywords().count(out) != 0 || extraReserved.count(out) != 0)
  {
    out += "_";
  }
  return out;
}

std::string GDScriptGenerator::qualifiedRef(const sen::Type& type) const
{
  const auto* custom = type.asCustomType();
  if (custom == nullptr)
  {
    return {};
  }
  auto itr = refs_.find(std::string(custom->getQualifiedName()));
  if (itr == refs_.end())
  {
    return {};
  }
  return itr->second.pkgClass + "." + itr->second.inner;
}

// -------------------------------------------------------------------------------------------------
// Type mapping
// -------------------------------------------------------------------------------------------------

std::string GDScriptGenerator::typeHint(const sen::Type& typeIn) const
{
  const auto* type = unalias(&typeIn);
  if (type->isBoolType())
  {
    return "bool";
  }
  if (type->isRealType())
  {
    return "float";
  }
  if (type->isIntegralType() || type->isDurationType() || type->isTimestampType())
  {
    return "int";
  }
  if (type->isStringType())
  {
    return "String";
  }
  if (const auto* q = type->asQuantityType())
  {
    return typeHint(*q->getElementType());
  }
  if (const auto* e = type->asEnumType())
  {
    return e->getEnums().empty() ? "int" : qualifiedRef(*e);
  }
  if (type->isStructType())
  {
    return qualifiedRef(*type);
  }
  if (type->isSequenceType())
  {
    return "Array";
  }
  if (type->isVariantType())
  {
    return "Dictionary";
  }
  return {};  // optional, class, void, unknown -> Variant
}

std::string GDScriptGenerator::defaultValue(const sen::Type& typeIn) const
{
  const auto* type = unalias(&typeIn);
  if (type->isBoolType())
  {
    return "false";
  }
  if (type->isRealType())
  {
    return "0.0";
  }
  if (type->isIntegralType() || type->isDurationType() || type->isTimestampType())
  {
    return "0";
  }
  if (type->isStringType())
  {
    return "\"\"";
  }
  if (const auto* q = type->asQuantityType())
  {
    return defaultValue(*q->getElementType());
  }
  if (const auto* e = type->asEnumType())
  {
    if (e->getEnums().empty())
    {
      return "0";
    }
    auto ref = qualifiedRef(*e);
    return ref.empty() ? std::to_string(e->getEnums()[0].key) : ref + "." + memberName(e->getEnums()[0].name);
  }
  if (type->isStructType())
  {
    auto ref = qualifiedRef(*type);
    return ref.empty() ? "{}" : ref + ".new()";
  }
  if (type->isSequenceType())
  {
    return "[]";
  }
  if (type->isVariantType())
  {
    return "{}";
  }
  return "null";
}

std::string GDScriptGenerator::fromPlain(const sen::Type& typeIn, const std::string& expr, int depth) const
{
  const auto* type = unalias(&typeIn);
  if (type->isStructType())
  {
    auto ref = qualifiedRef(*type);
    return ref.empty() ? expr : ref + ".from_dict(SenStruct._as_dict(" + expr + "))";
  }
  if (const auto* seq = type->asSequenceType())
  {
    const std::string var = "e" + std::to_string(depth);
    auto inner = fromPlain(*seq->getElementType(), var, depth + 1);
    if (inner == var)
    {
      return expr;
    }
    return "SenStruct._as_array(" + expr + ").map(func(" + var + "): return " + inner + ")";
  }
  if (const auto* opt = type->asOptionalType())
  {
    const std::string var = "o" + std::to_string(depth);
    auto inner = fromPlain(*opt->getType(), var, depth + 1);
    if (inner == var)
    {
      return expr;
    }
    return "SenStruct._opt(" + expr + ", func(" + var + "): return " + inner + ")";
  }
  return expr;
}

// -------------------------------------------------------------------------------------------------
// Generation
// -------------------------------------------------------------------------------------------------

void GDScriptGenerator::indexTypeSet(const sen::lang::TypeSet& set)
{
  const auto pkgClass = pkgClassFor(set);
  auto& used = usedInner_[pkgClass];
  for (const auto& handle: set.types)
  {
    const auto& type = *handle;
    if (!(type.isEnumType() || type.isStructType() || type.isClassType() || type.isVariantType()))
    {
      continue;
    }
    std::string name = pascal(type.getName());
    // avoid engine classes and builtin types (an inner class cannot shadow them)
    while (used.count(name) != 0 || gdKeywords().count(name) != 0 ||
           (options_.isReservedClassName && options_.isReservedClassName(name)))
    {
      name += "_";
    }
    used.insert(name);
    refs_[std::string(type.getQualifiedName())] = TypeRef {pkgClass, name};
    if (type.isClassType())
    {
      registryClasses_[std::string(type.getQualifiedName())] = pkgClass + "." + name;
    }
  }
  // the bases for implementing classes in GDScript, named after their proxy ("Foo" -> "FooBase")
  for (const auto& handle: set.types)
  {
    if (!handle->isClassType())
    {
      continue;
    }
    const std::string qn(handle->getQualifiedName());
    std::string name = refs_[qn].inner + "Base";
    while (used.count(name) != 0 || gdKeywords().count(name) != 0 ||
           (options_.isReservedClassName && options_.isReservedClassName(name)))
    {
      name += "_";
    }
    used.insert(name);
    localBases_[qn] = TypeRef {pkgClass, name};
  }
}

std::vector<GeneratedFile> GDScriptGenerator::generate(const sen::lang::TypeSetContext& context)
{
  // the same file can be reached several times (directly and through imports): keep the first
  std::vector<const sen::lang::TypeSet*> sets;
  std::set<std::string> seenSets;
  for (const auto& set: context)
  {
    std::string pkg;
    for (const auto& p: set.package)
    {
      pkg += p + ".";
    }
    const auto cls = pkgClassFor(set);
    if (!seenSets.insert(pkg + "|" + cls).second)
    {
      continue;  // same package file reached again (e.g. through an import)
    }
    if (usedPkgClasses_.count(cls) != 0)
    {
      warnings_.push_back("two packages map to the same file " + fileFor(set) + "; only the first is generated");
      continue;
    }
    usedPkgClasses_.insert(cls);
    sets.push_back(&set);
    indexTypeSet(set);
  }

  std::vector<GeneratedFile> files;
  std::map<std::string, std::string> fileOfPkg;
  for (const auto* setPtr: sets)
  {
    const auto& set = *setPtr;
    if (set.types.empty())
    {
      continue;
    }
    files.push_back(generateTypeSet(set));
    fileOfPkg[files.back().className] = files.back().fileName;
  }

  // registry
  GeneratedFile reg;
  reg.fileName = "sen_type_registry.gd";
  reg.className = options_.registryClassName;
  std::string& out = reg.content;
  out += "# Generated by godot_sen. Do not edit.\n";
  out += "## Maps Sen qualified type names to the generated GDScript types.\n";
  out += "class_name " + reg.className + "\nextends RefCounted\n\n";
  out += "## qualified Sen class name -> [script path, inner class name]\n";
  out += "const CLASSES := {\n";
  for (const auto& [qn, loc]: registryClasses_)
  {
    const auto dot = loc.find('.');
    const auto pkg = loc.substr(0, dot);
    out += "\t\"" + escape(qn) + "\": [\"" + options_.resPrefix + "/" + fileOfPkg[pkg] + "\", \"" +
           loc.substr(dot + 1) + "\"],\n";
  }
  out += "}\n\n## qualified Sen class name -> [script path, inner base class to implement it in GDScript]\n";
  out += "const BASES := {\n";
  for (const auto& [qn, ref]: localBases_)
  {
    out += "\t\"" + escape(qn) + "\": [\"" + options_.resPrefix + "/" + fileOfPkg[ref.pkgClass] + "\", \"" + ref.inner +
           "\"],\n";
  }
  out += "}\n\n## qualified Sen struct/enum/variant name -> [script path, inner name]\nconst TYPES := {\n";
  for (const auto& [qn, ref]: refs_)
  {
    if (registryClasses_.count(qn) != 0)
    {
      continue;
    }
    out += "\t\"" + escape(qn) + "\": [\"" + options_.resPrefix + "/" + fileOfPkg[ref.pkgClass] + "\", \"" +
           ref.inner + "\"],\n";
  }
  out += "}\n\n";
  out += R"(static var _cache := {}

## Returns the generated inner class for a Sen qualified type name (or null).
static func get_generated(qualified_name: String) -> Variant:
	if _cache.has(qualified_name):
		return _cache[qualified_name]
	var entry = CLASSES.get(qualified_name, TYPES.get(qualified_name))
	var result = null
	if entry != null:
		var script: Script = load(entry[0])
		if script != null:
			result = script.get_script_constant_map().get(entry[1])
	_cache[qualified_name] = result
	return result

## Wraps a SenObject in the most specific generated proxy class available.
static func wrap(obj: SenObject) -> SenObjectProxy:
	if obj == null:
		return null
	for cls in obj.get_class_lineage():
		var proxy = get_generated(cls)
		if proxy != null:
			return proxy.new(obj)
	return SenObjectProxy.new(obj)

## The generated base class for implementing a Sen class in GDScript (extend it), or null.
static func base_class(qualified_name: String) -> Variant:
	var entry = BASES.get(qualified_name)
	if entry == null:
		return null
	var script: Script = load(entry[0])
	return script.get_script_constant_map().get(entry[1]) if script != null else null

## Builds a typed struct instance from a plain Dictionary (as delivered by SenObject).
static func make_struct(qualified_name: String, value: Dictionary) -> Variant:
	var s = get_generated(qualified_name)
	return s.from_dict(value) if s != null else value
)";
  reg.typeCount = refs_.size();
  files.push_back(std::move(reg));
  return files;
}

GeneratedFile GDScriptGenerator::generateTypeSet(const sen::lang::TypeSet& set)
{
  GeneratedFile file;
  file.fileName = fileFor(set);
  file.className = pkgClassFor(set);

  std::string pkg;
  for (const auto& p: set.package)
  {
    pkg += (pkg.empty() ? "" : ".") + p;
  }

  std::string& out = file.content;
  out += "# Generated by godot_sen from '" + std::filesystem::path(set.fileName).filename().string() +
         "'. Do not edit.\n";
  out += "@warning_ignore_start(\"int_as_enum_without_cast\", \"int_as_enum_without_match\", "
         "\"shadowed_variable\", \"shadowed_variable_base_class\", \"shadowed_global_identifier\", "
         "\"unused_parameter\", \"untyped_declaration\", \"inferred_declaration\", \"unsafe_method_access\", "
         "\"unsafe_property_access\", \"unsafe_call_argument\", \"return_value_discarded\")\n";
  out += "class_name " + file.className + "\nextends RefCounted\n\n";
  out += "const SEN_PACKAGE := \"" + escape(pkg) + "\"\n\n";

  for (const auto& handle: set.types)
  {
    const auto& type = *handle;
    if (const auto* e = type.asEnumType())
    {
      emitEnum(out, *e);
    }
    else if (const auto* s = type.asStructType())
    {
      emitStruct(out, *s);
    }
    else if (const auto* v = type.asVariantType())
    {
      emitVariant(out, *v);
    }
    else if (const auto* c = type.asClassType())
    {
      emitClass(out, *c);
      emitLocalBase(out, *c);
    }
    else
    {
      emitAliasOrSequence(out, type);
    }
    ++file.typeCount;
  }
  return file;
}

void GDScriptGenerator::emitEnum(std::string& out, const sen::EnumType& type)
{
  const auto name = innerName(type);
  out += doc(type.getDescription(), "");
  out += "## Sen enum `" + std::string(type.getQualifiedName()) + "`\n";
  if (type.getEnums().empty())
  {
    out += "enum " + name + " {}\n\n";
    return;
  }
  out += "enum " + name + " {\n";
  std::set<std::string> used;
  for (const auto& e: type.getEnums())
  {
    out += doc(e.description, "\t");
    out += "\t" + claim(sanitizeIdentifier(e.name), used) + " = " + std::to_string(e.key) + ",\n";
  }
  out += "}\n\n";
}

void GDScriptGenerator::emitStruct(std::string& out, const sen::StructType& type)
{
  const auto name = innerName(type);
  const auto fields = type.getAllFields();

  out += doc(type.getDescription(), "");
  out += "class " + name + " extends SenStruct:\n";
  out += "\tconst SEN_TYPE := \"" + escape(type.getQualifiedName()) + "\"\n";

  std::set<std::string> used;
  std::vector<std::pair<const sen::StructField*, std::string>> named;
  for (const auto& f: fields)
  {
    named.emplace_back(&f, claim(memberName(f.name), used));
  }

  for (const auto& [f, member]: named)
  {
    out += doc(f->description, "\t");
    const auto hint = typeHint(*f->type);
    out += "\tvar " + member + (hint.empty() ? "" : ": " + hint) + " = " + defaultValue(*f->type) + "\n";
  }
  out += "\n\tstatic func from_dict(d: Dictionary) -> " + name + ":\n";
  out += "\t\tvar s := " + name + ".new()\n";
  for (const auto& [f, member]: named)
  {
    out += "\t\tif d.has(\"" + escape(f->name) + "\"):\n";
    out += "\t\t\ts." + member + " = " + fromPlain(*f->type, "d[\"" + escape(f->name) + "\"]") + "\n";
  }
  out += "\t\treturn s\n\n";
  out += "\tfunc to_dict() -> Dictionary:\n";
  out += "\t\treturn {";
  bool first = true;
  for (const auto& [f, member]: named)
  {
    out += std::string(first ? "" : ", ") + "\"" + escape(f->name) + "\": _plain(" + member + ")";
    first = false;
  }
  out += "}\n\n";
}

void GDScriptGenerator::emitVariant(std::string& out, const sen::VariantType& type)
{
  const auto name = innerName(type);
  out += doc(type.getDescription(), "");
  out += "## Values of this variant are Dictionaries {\"key\": int, \"type\": String, \"value\": ...}.\n";
  out += "class " + name + " extends RefCounted:\n";
  out += "\tconst SEN_TYPE := \"" + escape(type.getQualifiedName()) + "\"\n";
  out += "\t## key -> Sen type name of the value\n\tconst KEYS := {";
  bool first = true;
  for (const auto& f: type.getFields())
  {
    out += std::string(first ? "" : ", ") + std::to_string(f.key) + ": \"" + escape(senTypeName(*f.type)) + "\"";
    first = false;
  }
  out += "}\n\n";
  out += "\tstatic func make(key: int, value: Variant) -> Dictionary:\n";
  out += "\t\treturn {\"key\": key, \"value\": value}\n\n";
  out += "\t## Converts the value of a variant Dictionary into its typed representation.\n";
  out += "\tstatic func typed_value(v: Dictionary) -> Variant:\n";
  out += "\t\tmatch int(v.get(\"key\", -1)):\n";
  bool any = false;
  for (const auto& f: type.getFields())
  {
    auto conv = fromPlain(*f.type, "v.get(\"value\")");
    if (conv != "v.get(\"value\")")
    {
      out += "\t\t\t" + std::to_string(f.key) + ": return " + conv + "\n";
      any = true;
    }
  }
  if (!any)
  {
    out += "\t\t\t_: pass\n";
  }
  out += "\t\treturn v.get(\"value\")\n\n";
}

void GDScriptGenerator::emitAliasOrSequence(std::string& out, const sen::CustomType& type)
{
  std::string kind = "type";
  std::string target;
  if (const auto* a = type.asAliasType())
  {
    kind = "alias";
    target = senTypeName(*a->getAliasedType());
  }
  else if (const auto* s = type.asSequenceType())
  {
    kind = "sequence";
    target = senTypeName(*s->getElementType());
    if (auto m = s->getMaxSize())
    {
      target += (s->hasFixedSize() ? ", size " : ", max ") + std::to_string(*m);
    }
  }
  else if (const auto* q = type.asQuantityType())
  {
    kind = "quantity";
    target = senTypeName(*q->getElementType());
    if (auto u = q->getUnit(); u.has_value() && u.value() != nullptr)
    {
      target += " [" + std::string(u.value()->getAbbreviation()) + "]";
    }
  }
  else if (const auto* o = type.asOptionalType())
  {
    kind = "optional";
    target = senTypeName(*o->getType());
  }
  out += "# " + kind + " " + std::string(type.getName()) + " -> " + target + "\n\n";
}

const GDScriptGenerator::ClassNames& GDScriptGenerator::namesFor(const sen::ClassType& type)
{
  const std::string qn(type.getQualifiedName());
  if (auto itr = classNames_.find(qn); itr != classNames_.end())
  {
    return itr->second;
  }

  ClassNames names;
  for (const auto& p: type.getParents())
  {
    auto ref = qualifiedRef(*p);
    if (!ref.empty())
    {
      names.base = ref;
      names.baseType = p.type();
      break;
    }
  }

  if (names.baseType != nullptr)
  {
    const auto& baseNames = namesFor(*names.baseType);
    names.used = baseNames.used;
    names.props = baseNames.props;
    names.propSignals = baseNames.propSignals;
    names.setters = baseNames.setters;
    names.methods = baseNames.methods;
    names.events = baseNames.events;
    for (const auto& p: names.baseType->getProperties(sen::ClassType::SearchMode::includeParents))
    {
      names.inheritedProps.insert(std::string(p->getName()));
    }
    for (const auto& m: names.baseType->getMethods(sen::ClassType::SearchMode::includeParents))
    {
      names.inheritedMethods.insert(std::string(m->getName()));
    }
    for (const auto& e: names.baseType->getEvents(sen::ClassType::SearchMode::includeParents))
    {
      names.inheritedEvents.insert(std::string(e->getName()));
    }
  }

  const auto allProps = type.getProperties(sen::ClassType::SearchMode::includeParents);
  for (const auto& p: allProps)
  {
    const std::string n(p->getName());
    if (names.props.count(n) != 0)
    {
      continue;
    }
    names.props[n] = claim(memberName(n), names.used);
    names.propSignals[n] = claim(memberName(n + "_changed"), names.used);
    if (p->getCategory() == sen::PropertyCategory::dynamicRW)
    {
      names.setters[n] = claim(memberName("set_" + n), names.used);
    }
  }
  for (const auto& m: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (!std::holds_alternative<sen::NonPropertyRelated>(m->getPropertyRelation()) || m->getLocalOnly())
    {
      continue;
    }
    const std::string n(m->getName());
    if (names.methods.count(n) == 0)
    {
      names.methods[n] = claim(memberName(n), names.used);
    }
  }
  for (const auto& e: type.getEvents(sen::ClassType::SearchMode::includeParents))
  {
    const std::string n(e->getName());
    bool isPropChange = false;
    for (const auto& p: allProps)
    {
      if (&p->getChangeEvent() == e.get() || p->getChangeEvent().getName() == e->getName())
      {
        isPropChange = true;
        break;
      }
    }
    if (!isPropChange && names.events.count(n) == 0)
    {
      names.events[n] = claim(memberName(n), names.used);
    }
  }

  return classNames_.emplace(qn, std::move(names)).first->second;
}

void GDScriptGenerator::emitClass(std::string& out, const sen::ClassType& type)
{
  const auto name = innerName(type);

  const auto& names = namesFor(type);
  const std::string& base = names.base;
  const auto& inheritedProps = names.inheritedProps;
  const auto& inheritedMethods = names.inheritedMethods;
  const auto& inheritedEvents = names.inheritedEvents;
  auto propNames = names.props;
  auto propSignals = names.propSignals;
  auto setterNames = names.setters;
  auto methodNames = names.methods;
  auto eventNames = names.events;

  const auto allProps = type.getProperties(sen::ClassType::SearchMode::includeParents);
  const auto allMethods = type.getMethods(sen::ClassType::SearchMode::includeParents);
  const auto allEvents = type.getEvents(sen::ClassType::SearchMode::includeParents);

  out += doc(type.getDescription(), "");
  out += "## Proxy for Sen class `" + std::string(type.getQualifiedName()) + "`.\n";
  out += "## Usage: var p := " + name + ".new(sen_object)\n";
  out += "class " + name + " extends " + base + ":\n";
  out += "\tfunc get_sen_class() -> String:\n\t\treturn \"" + escape(type.getQualifiedName()) + "\"\n\n";

  // signals
  for (const auto& p: allProps)
  {
    const std::string n(p->getName());
    if (inheritedProps.count(n) != 0)
    {
      continue;
    }
    const auto hint = typeHint(*p->getType());
    out += "\tsignal " + propSignals[n] + "(value" + (hint.empty() ? "" : ": " + hint) + ")\n";
  }
  for (const auto& e: allEvents)
  {
    const std::string n(e->getName());
    if (eventNames.count(n) == 0 || inheritedEvents.count(n) != 0)
    {
      continue;
    }
    out += doc(e->getDescription(), "\t");
    out += "\tsignal " + eventNames[n] + "(";
    std::set<std::string> argUsed;
    bool first = true;
    for (const auto& a: e->getArgs())
    {
      const auto hint = typeHint(*a.type);
      out += std::string(first ? "" : ", ") + claim(memberName(a.name), argUsed) + (hint.empty() ? "" : ": " + hint);
      first = false;
    }
    out += ")\n";
  }
  out += "\n";

  // properties
  for (const auto& p: allProps)
  {
    const std::string n(p->getName());
    if (inheritedProps.count(n) != 0)
    {
      continue;
    }
    const auto hint = typeHint(*p->getType());
    out += doc(p->getDescription(), "\t");
    out += "\tvar " + propNames[n] + (hint.empty() ? "" : ": " + hint) + ":\n";
    out += "\t\tget:\n\t\t\treturn " + fromPlain(*p->getType(), "sen_object.get_property(&\"" + escape(n) + "\")") + "\n";
    if (p->getCategory() == sen::PropertyCategory::dynamicRW)
    {
      out += "\t\tset(value):\n\t\t\tsen_object.set_property(&\"" + escape(n) + "\", value)\n";
      out += "\n\t## Sets `" + n + "` on the remote object; returns the pending call.\n";
      out += "\tfunc " + setterNames[n] + "(value" + (hint.empty() ? "" : ": " + hint) + ") -> SenCall:\n";
      out += "\t\treturn sen_object.set_property(&\"" + escape(n) + "\", value)\n";
    }
    out += "\n";
  }

  // methods
  for (const auto& m: allMethods)
  {
    const std::string n(m->getName());
    if (methodNames.count(n) == 0 || inheritedMethods.count(n) != 0)
    {
      continue;
    }
    out += doc(m->getDescription(), "\t");
    const auto ret = typeHint(*m->getReturnType());
    if (!m->getReturnType()->isVoidType())
    {
      out += "\t## Returns a SenCall whose result is " + (ret.empty() ? std::string("a Variant") : ret) + ".\n";
    }
    out += "\tfunc " + methodNames[n] + "(";
    std::set<std::string> argUsed;
    std::vector<std::string> argNames;
    bool first = true;
    for (const auto& a: m->getArgs())
    {
      const auto hint = typeHint(*a.type);
      argNames.push_back(claim(memberName(a.name), argUsed));
      out += std::string(first ? "" : ", ") + argNames.back() + (hint.empty() ? "" : ": " + hint);
      first = false;
    }
    out += ") -> SenCall:\n\t\treturn _invoke(&\"" + escape(n) + "\", [";
    for (size_t i = 0; i < argNames.size(); ++i)
    {
      out += (i == 0 ? "" : ", ") + argNames[i];
    }
    out += "]";
    const auto conv = fromPlain(*m->getReturnType(), "r");
    if (conv != "r")
    {
      out += ", func(r): return " + conv;
    }
    out += ")\n\n";
  }

  // dispatchers
  out += "\tfunc _sen_dispatch_property(name: StringName, value: Variant) -> void:\n\t\tmatch name:\n";
  bool anyProp = false;
  for (const auto& p: allProps)
  {
    const std::string n(p->getName());
    if (inheritedProps.count(n) != 0)
    {
      continue;
    }
    out += "\t\t\t&\"" + escape(n) + "\": " + propSignals[n] + ".emit(" + fromPlain(*p->getType(), "value") + ")\n";
    anyProp = true;
  }
  out += std::string("\t\t\t_: super(name, value)\n") + (anyProp ? "" : "") + "\n";

  out += "\tfunc _sen_dispatch_event(name: StringName, args: Array) -> void:\n\t\tmatch name:\n";
  for (const auto& e: allEvents)
  {
    const std::string n(e->getName());
    if (eventNames.count(n) == 0 || inheritedEvents.count(n) != 0)
    {
      continue;
    }
    out += "\t\t\t&\"" + escape(n) + "\": " + eventNames[n] + ".emit(";
    size_t i = 0;
    for (const auto& a: e->getArgs())
    {
      out += (i == 0 ? "" : ", ") + fromPlain(*a.type, "args[" + std::to_string(i) + "]");
      ++i;
    }
    out += ")\n";
  }
  out += "\t\t\t_: super(name, args)\n\n";
}

std::string GDScriptGenerator::localBaseRef(const sen::ClassType& type) const
{
  auto itr = localBases_.find(std::string(type.getQualifiedName()));
  return itr == localBases_.end() ? std::string() : itr->second.pkgClass + "." + itr->second.inner;
}

void GDScriptGenerator::emitLocalBase(std::string& out, const sen::ClassType& type)
{
  const auto selfItr = localBases_.find(std::string(type.getQualifiedName()));
  if (selfItr == localBases_.end())
  {
    return;
  }
  const auto& name = selfItr->second.inner;
  const auto& names = namesFor(type);
  const std::string base = names.baseType != nullptr ? localBaseRef(*names.baseType) : std::string();
  const auto& inheritedProps = names.inheritedProps;
  const auto& inheritedMethods = names.inheritedMethods;
  const auto& inheritedEvents = names.inheritedEvents;
  auto propNames = names.props;
  auto methodNames = names.methods;
  auto eventNames = names.events;
  const std::string qn(type.getQualifiedName());

  out += "## Base for implementing Sen class `" + qn + "` in GDScript and publishing it.\n";
  out += "## Extend it, override the `_<method>` functions (return the result, or `fail(\"why\")`; `await` is allowed),\n";
  out += "## then: `Sen.publish(\"session.bus\", MyImpl.new(\"name\").sen_local, {static values})`, or `obj.publish(bus)`.\n";
  if (type.isAbstract() || type.isInterface())
  {
    out += "## `" + qn + "` is abstract: publish a subclass of it.\n";
  }
  out += "class " + name + " extends " + (base.empty() ? std::string("SenLocalObjectBase") : base) + ":\n";
  out += "\tfunc get_sen_class() -> String:\n\t\treturn \"" + escape(qn) + "\"\n\n";

  std::vector<std::string> binds;

  // properties: typed accessors (writes go out with the next commit)
  for (const auto& p: type.getProperties(sen::ClassType::SearchMode::includeParents))
  {
    const std::string n(p->getName());
    if (inheritedProps.count(n) != 0)
    {
      continue;
    }
    const auto hint = typeHint(*p->getType());
    out += doc(p->getDescription(), "\t");
    out += "\tvar " + propNames[n] + (hint.empty() ? "" : ": " + hint) + ":\n";
    out += "\t\tget:\n\t\t\treturn " + fromPlain(*p->getType(), "_get_prop(&\"" + escape(n) + "\")") + "\n";
    out += "\t\tset(value):\n\t\t\t_set_prop(&\"" + escape(n) + "\", value)\n\n";
    if (p->getCheckedSet() && p->getCategory() == sen::PropertyCategory::dynamicRW)
    {
      const auto fn = memberName("_accept_" + n);
      out += "\t## Validates a write to `" + n + "` from outside: return true to accept, false or a message to refuse.\n";
      out += "\tfunc " + fn + "(value" + (hint.empty() ? "" : ": " + hint) + ") -> Variant:\n\t\treturn true\n\n";
      out += "\tfunc _sen_check_" + propNames[n] + "(value: Variant) -> Variant:\n\t\treturn " + fn + "(" +
             fromPlain(*p->getType(), "value") + ")\n\n";
      binds.push_back("\t\tsen_local.set_validator(&\"" + escape(n) + "\", _sen_check_" + propNames[n] + ")\n");
    }
  }

  // events
  for (const auto& e: type.getEvents(sen::ClassType::SearchMode::includeParents))
  {
    const std::string n(e->getName());
    if (eventNames.count(n) == 0 || inheritedEvents.count(n) != 0)
    {
      continue;
    }
    out += doc(e->getDescription(), "\t");
    out += "\t## Emits `" + n + "`: with the next commit (to everyone), or `now` (local listeners only).\n";
    out += "\tfunc emit_" + eventNames[n] + "(";
    std::set<std::string> argUsed {"now"};
    std::vector<std::string> args;
    for (const auto& a: e->getArgs())
    {
      const auto hint = typeHint(*a.type);
      args.push_back(claim(memberName(a.name), argUsed));
      out += args.back() + (hint.empty() ? "" : ": " + hint) + ", ";
    }
    out += "now := false) -> void:\n\t\t_emit(&\"" + escape(n) + "\", [";
    for (size_t i = 0; i < args.size(); ++i)
    {
      out += (i == 0 ? "" : ", ") + args[i];
    }
    out += "], now)\n\n";
  }

  // methods: virtuals to override + the dispatcher bound to the object
  for (const auto& m: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    const std::string n(m->getName());
    if (methodNames.count(n) == 0 || inheritedMethods.count(n) != 0)
    {
      continue;
    }
    out += doc(m->getDescription(), "\t");
    const auto ret = typeHint(*m->getReturnType());
    out += "\t## Override to implement `" + n + "`" +
           (m->getReturnType()->isVoidType() ? std::string(".") : " (return " + (ret.empty() ? "a value" : ret) + ").") +
           "\n";
    out += "\tfunc _" + methodNames[n] + "(";
    std::set<std::string> argUsed;
    std::vector<std::string> conv;
    size_t i = 0;
    for (const auto& a: m->getArgs())
    {
      const auto hint = typeHint(*a.type);
      out += std::string(i == 0 ? "" : ", ") + claim(memberName(a.name), argUsed) + (hint.empty() ? "" : ": " + hint);
      conv.push_back(fromPlain(*a.type, "req.args[" + std::to_string(i) + "]"));
      ++i;
    }
    out += "):\n\t\treturn NOT_IMPLEMENTED\n\n";
    out += "\tfunc _sen_call_" + methodNames[n] + "(req: SenMethodRequest) -> void:\n";
    out += "\t\t_sen_answer(req, await _" + methodNames[n] + "(";
    for (size_t j = 0; j < conv.size(); ++j)
    {
      out += (j == 0 ? "" : ", ") + conv[j];
    }
    out += "))\n\n";
    binds.push_back("\t\tsen_local.implement(&\"" + escape(n) + "\", _sen_call_" + methodNames[n] + ")\n");
  }

  out += "\tfunc _sen_bind() -> void:\n\t\tsuper()\n";
  for (const auto& b: binds)
  {
    out += b;
  }
  out += "\n";
}

}  // namespace godot_sen

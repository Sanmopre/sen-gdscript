// Generates typed GDScript from Sen type sets (parsed from STL or HLA FOM files).
#pragma once

#include "sen/core/lang/stl_resolver.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace godot_sen
{

struct GeneratedFile
{
  std::string fileName;     // relative to the output dir, e.g. "rpr_base_v2_0.gd"
  std::string className;    // global class_name
  std::string content;
  size_t typeCount = 0;
};

struct GeneratorOptions
{
  std::string resPrefix = "res://sen_types";  // where files will live (for the registry)
  std::string classPrefix = "Sen";            // prefix of package class_names
  std::string registryClassName = "SenTypeRegistry";  // class_name of sen_type_registry.gd (unique per output dir)
  /// Returns true if `name` collides with an engine/global class (cannot be used as inner class name).
  std::function<bool(const std::string&)> isReservedClassName;
};

class GDScriptGenerator
{
public:
  explicit GDScriptGenerator(GeneratorOptions options);

  /// Generates one file per type set plus "sen_type_registry.gd".
  [[nodiscard]] std::vector<GeneratedFile> generate(const sen::lang::TypeSetContext& context);

  [[nodiscard]] const std::vector<std::string>& getWarnings() const noexcept { return warnings_; }

private:
  struct ClassNames
  {
    std::string base = "SenObjectProxy";
    const sen::ClassType* baseType = nullptr;
    std::set<std::string> used;
    std::map<std::string, std::string> props, propSignals, setters, methods, events;
    std::set<std::string> inheritedProps, inheritedMethods, inheritedEvents;
  };
  const ClassNames& namesFor(const sen::ClassType& type);
  std::map<std::string, ClassNames> classNames_;

  struct TypeRef
  {
    std::string pkgClass;  // global class name of the package file
    std::string inner;     // inner class / enum name
  };

  void indexTypeSet(const sen::lang::TypeSet& set);
  GeneratedFile generateTypeSet(const sen::lang::TypeSet& set);

  void emitEnum(std::string& out, const sen::EnumType& type);
  void emitStruct(std::string& out, const sen::StructType& type);
  void emitVariant(std::string& out, const sen::VariantType& type);
  void emitClass(std::string& out, const sen::ClassType& type);
  /// The base a GDScript class extends to implement (publish) the Sen class.
  void emitLocalBase(std::string& out, const sen::ClassType& type);
  /// "PkgClass.InnerBase" for a class, or "" if it has none.
  std::string localBaseRef(const sen::ClassType& type) const;
  void emitAliasOrSequence(std::string& out, const sen::CustomType& type);

  /// GDScript static type hint for a Sen type ("" means untyped/Variant).
  std::string typeHint(const sen::Type& type) const;
  /// Default value literal.
  std::string defaultValue(const sen::Type& type) const;
  /// Expression converting a plain (Dictionary-based) value into the typed representation.
  /// Returns `expr` itself when no conversion is needed.
  std::string fromPlain(const sen::Type& type, const std::string& expr, int depth = 0) const;
  /// Fully qualified reference to a generated type (e.g. "SenRprBase.Foo"), or "".
  std::string qualifiedRef(const sen::Type& type) const;

  std::string fileFor(const sen::lang::TypeSet& set) const;
  std::string pkgClassFor(const sen::lang::TypeSet& set) const;
  std::string innerName(const sen::CustomType& type);
  std::string memberName(const std::string& name, const std::set<std::string>& extraReserved = {}) const;

private:
  GeneratorOptions options_;
  std::map<std::string, TypeRef> refs_;                      // qualified sen name -> location
  std::map<std::string, std::string> registryClasses_;       // qualified class name -> "pkgClass.Inner"
  std::map<std::string, TypeRef> localBases_;                // qualified class name -> its ...Base class
  std::map<std::string, std::set<std::string>> usedInner_;   // pkgClass -> inner names in use
  std::set<std::string> usedPkgClasses_;
  std::vector<std::string> warnings_;
};

}  // namespace godot_sen

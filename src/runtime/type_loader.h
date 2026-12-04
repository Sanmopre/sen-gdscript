// Loads Sen types at runtime from STL files and HLA FOMs (the same inputs as the GDScript generator), so that
// objects of those classes can be published from GDScript without compiling a Sen package.
#pragma once

#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/lang/stl_resolver.h"

#include <string>
#include <vector>

namespace godot_sen
{

struct TypeSources
{
  std::vector<std::string> stlFiles;      // absolute paths
  std::vector<std::string> stlIncludes;   // absolute paths
  std::vector<std::string> fomDirs;       // absolute paths
  std::vector<std::string> fomMappings;   // absolute paths
  std::vector<std::string> fomExtensions; // absolute paths
  sen::lang::TypeSettings settings;       // codegen settings: checked properties, deferred methods

  [[nodiscard]] bool empty() const noexcept { return stlFiles.empty() && fomDirs.empty(); }
};

struct TypeLoadResult
{
  std::vector<sen::ConstTypeHandle<sen::CustomType>> types;  // every parsed type, in dependency order
  std::vector<std::string> errors;
};

/// Parses the sources. Never throws: problems are returned in `errors` (one per failed input group).
[[nodiscard]] TypeLoadResult loadTypes(const TypeSources& sources);

/// Rebuilds parsed types into the form a compiled Sen package gives them, so that their hashes match peers that
/// use generated C++: aliases are replaced by the aliased type (and dropped), quantities without a range get the
/// element type's numeric limits. Returns the rebuilt types in dependency order. `knownTypes` resolves types the
/// parsed set refers to but does not contain. Failures are appended to `errors`.
[[nodiscard]] std::vector<sen::ConstTypeHandle<sen::CustomType>> canonicalizeTypes(
  const std::vector<sen::ConstTypeHandle<sen::CustomType>>& parsed,
  const sen::CustomTypeRegistry& knownTypes,
  std::vector<std::string>& errors);

/// Adds the types that `registry` does not know yet (by qualified name). Types already present, e.g. from an
/// imported compiled package, are kept. Returns how many were added; names of skipped types whose hash differs
/// from the registered one are appended to `conflicts`.
std::size_t registerTypes(sen::CustomTypeRegistry& registry,
                          const std::vector<sen::ConstTypeHandle<sen::CustomType>>& types,
                          std::vector<std::string>& conflicts);

}  // namespace godot_sen

// How Sen names map onto GDScript names and project paths.

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sen_godot
{

/// Global `class_name` for a Sen type: every segment of the qualified name in PascalCase,
/// concatenated. `animals.Cat` -> `AnimalsCat`, `sen.kernel.basic_types.Foo` -> `SenKernelBasicTypesFoo`.
/// GDScript has one flat global class namespace, so the package must be part of the name.
[[nodiscard]] std::string gdClassName(std::string_view qualifiedName);

/// snake_case form of an identifier, the GDScript convention for file names.
/// `MetersU32` -> `meters_u32`, `HTTPServer` -> `http_server`.
[[nodiscard]] std::string snakeCase(std::string_view name);

/// GDScript identifier for a Sen member, field or argument name: snake_case, with `_` appended
/// when that is a GDScript keyword or a name every Object already has. `nextPosition` ->
/// `next_position`, `class` -> `class_`, `script` -> `script_`.
[[nodiscard]] std::string gdIdentifier(std::string_view name);

/// GDScript enumerator name: UPPER_SNAKE_CASE, guarded like `gdIdentifier`. `northEast` -> `NORTH_EAST`.
[[nodiscard]] std::string gdConstantName(std::string_view name);

/// Output path of a type's script, relative to the output directory: one directory per package
/// segment, then the snake_case type name. `animals.Cat` -> `animals/cat.gd`.
[[nodiscard]] std::filesystem::path gdScriptPath(std::string_view qualifiedName);

}  // namespace sen_godot

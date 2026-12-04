// Conversion between sen::Var and godot::Variant, driven by the Sen type when available.
#pragma once

#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <stdexcept>

namespace godot_sen
{

/// Thrown when a Godot value cannot be converted into the expected Sen type.
class ConversionError: public std::runtime_error
{
public:
  using std::runtime_error::runtime_error;
};

/// Sen -> Godot. `type` may be null (generic conversion).
[[nodiscard]] godot::Variant toVariant(const sen::Var& var, const sen::Type* type);

/// Godot -> Sen, validated against `type`. Throws ConversionError.
[[nodiscard]] sen::Var fromVariant(const godot::Variant& value, const sen::Type& type);

/// A Dictionary describing a Sen type (kind, name, fields, enums, ...).
[[nodiscard]] godot::Dictionary describeType(const sen::Type& type, bool recursive = true);

/// One line per type node (path, kind, name, hash and the details that feed the hash), recursively, each type
/// expanded once. Meant for diffing two definitions of the same type.
[[nodiscard]] godot::String typeSignature(const sen::Type& type);

/// Short human-readable name of a type ("f32", "pkg.MyStruct", "sequence<u8>").
[[nodiscard]] godot::String typeName(const sen::Type& type);

}  // namespace godot_sen

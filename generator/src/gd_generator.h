// Turns resolved Sen type sets into GDScript files.

#pragma once

#include "sen/core/lang/stl_resolver.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace sen_godot
{

/// Renders one `.gd` script per Sen type, plus `sen_registry.gd` mapping qualified names to those
/// scripts. Holds the parsed templates, so reuse one instance across calls.
class GdGenerator
{
public:
  /// Relative output path -> file contents.
  using FileContents = std::map<std::filesystem::path, std::string>;

  GdGenerator();
  ~GdGenerator();
  GdGenerator(const GdGenerator&) = delete;
  GdGenerator& operator=(const GdGenerator&) = delete;

  /// Generates every type in `typeSets` and in the sets they import. Throws if two types map to
  /// the same `class_name` or file path.
  [[nodiscard]] FileContents generate(const sen::lang::TypeSetContext& typeSets);

private:
  class Impl;
  std::unique_ptr<Impl> pimpl_;
};

}  // namespace sen_godot

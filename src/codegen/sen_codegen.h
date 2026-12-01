#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

namespace godot_sen
{

/// Generates typed GDScript from Sen STL files or HLA FOM XML files.
class SenCodegen: public godot::RefCounted
{
  GDCLASS(SenCodegen, godot::RefCounted)

public:
  /// fom_dirs: directories of FOM modules (each one becomes a package), mappings: Sen mapping XML files.
  static godot::Dictionary generate_from_fom(const godot::PackedStringArray& fomDirs,
                                             const godot::PackedStringArray& mappings,
                                             const godot::String& outDir,
                                             const godot::PackedStringArray& extensions);

  /// stl_files: STL files to generate, include_paths: where to look for imports.
  static godot::Dictionary generate_from_stl(const godot::PackedStringArray& stlFiles,
                                             const godot::PackedStringArray& includePaths,
                                             const godot::String& outDir);

protected:
  static void _bind_methods();
};

}  // namespace godot_sen

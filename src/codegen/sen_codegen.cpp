#include "codegen/sen_codegen.h"

#include "codegen/gdscript_generator.h"

#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <filesystem>
#include <fstream>
#include <set>

using namespace godot;

namespace godot_sen
{

namespace
{

std::string sd(const String& s)
{
  auto cs = s.utf8();
  return std::string(cs.get_data(), static_cast<size_t>(cs.length()));
}
String gd(const std::string& s) { return String::utf8(s.c_str(), static_cast<int>(s.size())); }

std::filesystem::path toPath(const String& p)
{
  String global = p.begins_with("res://") || p.begins_with("user://") ? ProjectSettings::get_singleton()->globalize_path(p)
                                                                      : p;
  return std::filesystem::u8path(sd(global));
}

std::function<bool(const std::string&)> makeReservedCheck()
{
  auto names = std::make_shared<std::set<std::string>>();
  for (int i = 0; i < Variant::VARIANT_MAX; ++i)
  {
    names->insert(sd(Variant::get_type_name(static_cast<Variant::Type>(i))));
  }
  for (const auto& c: ClassDBSingleton::get_singleton()->get_class_list())
  {
    names->insert(sd(c));
  }
  // global script classes (other than our own generated packages, which use the "Sen" prefix)
  auto globals = ProjectSettings::get_singleton()->get_global_class_list();
  for (int64_t i = 0; i < globals.size(); ++i)
  {
    Dictionary d = globals[i];
    names->insert(sd(String(d.get("class", ""))));
  }
  // @GlobalScope enums (not in ClassDB): a type annotation with one of these names resolves to the enum
  for (const char* globalEnum: {"Side", "Corner", "Orientation", "ClockDirection", "HorizontalAlignment",
                                "VerticalAlignment", "InlineAlignment", "EulerOrder", "Key", "KeyModifierMask",
                                "KeyLocation", "MouseButton", "MouseButtonMask", "JoyButton", "JoyAxis", "MIDIMessage",
                                "Error", "PropertyHint", "PropertyUsageFlags", "MethodFlags"})
  {
    names->insert(globalEnum);
  }
  for (const char* extra: {"Variant", "Object", "GDScript", "Callable", "Signal", "SenObject", "SenCall", "SenClient",
                           "SenSubscription", "SenCodegen", "SenStruct", "SenObjectProxy", "SenLocalObject",
                           "SenMethodRequest", "SenLocalObjectBase", "SenSources"})
  {
    names->insert(extra);
  }
  return [names](const std::string& n) { return names->count(n) != 0; };
}

Dictionary writeFiles(const sen::lang::TypeSetContext& context, const String& outDir)
{
  Dictionary report;
  PackedStringArray written;
  PackedStringArray warnings;

  GeneratorOptions options;
  options.resPrefix = sd(outDir.trim_suffix("/"));
  // one registry per output folder: name it after the folder so several folders can coexist
  // (res://sen_types -> SenTypeRegistry, res://sen_types/fom -> SenFomTypeRegistry)
  {
    const String folder = outDir.trim_suffix("/").get_file();
    String stem = folder == "sen_types" || folder.is_empty() ? String() : folder.to_pascal_case();
    if (!stem.is_empty() && !stem.substr(0, 1).is_valid_identifier())
    {
      stem = "_" + stem;
    }
    options.registryClassName = "Sen" + sd(stem) + "TypeRegistry";
  }
  options.isReservedClassName = makeReservedCheck();
  GDScriptGenerator generator(options);
  auto files = generator.generate(context);

  const auto dir = toPath(outDir);
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec)
  {
    report["ok"] = false;
    report["error"] = gd("cannot create " + dir.u8string() + ": " + ec.message());
    return report;
  }

  int64_t types = 0;
  for (const auto& f: files)
  {
    std::ofstream out(dir / f.fileName, std::ios::binary | std::ios::trunc);
    if (!out)
    {
      warnings.push_back(gd("cannot write " + f.fileName));
      continue;
    }
    out << f.content;
    written.push_back(outDir.trim_suffix("/") + "/" + gd(f.fileName));
    types += static_cast<int64_t>(f.fileName == "sen_type_registry.gd" ? 0 : f.typeCount);
  }
  for (const auto& w: generator.getWarnings())
  {
    warnings.push_back(gd(w));
  }

  report["ok"] = true;
  report["files"] = written;
  report["types"] = types;
  report["warnings"] = warnings;
  return report;
}

Dictionary failure(const String& error)
{
  Dictionary report;
  report["ok"] = false;
  report["error"] = error;
  UtilityFunctions::push_error("SenCodegen: ", error);
  return report;
}

}  // namespace

Dictionary SenCodegen::generate_from_fom(const PackedStringArray& fomDirs,
                                         const PackedStringArray& mappings,
                                         const String& outDir,
                                         const PackedStringArray& extensions)
{
  try
  {
    std::vector<std::filesystem::path> dirs;
    std::vector<std::filesystem::path> maps;
    std::vector<std::filesystem::path> exts;
    for (const auto& d: fomDirs)
    {
      dirs.push_back(toPath(d));
    }
    for (const auto& m: mappings)
    {
      maps.push_back(toPath(m));
    }
    for (const auto& e: extensions)
    {
      exts.push_back(toPath(e));
    }
    const auto context = sen::lang::parseFomDocuments(dirs, exts, maps, {});
    return writeFiles(context, outDir);
  }
  catch (const std::exception& e)
  {
    return failure(gd(e.what()));
  }
}

Dictionary SenCodegen::generate_from_stl(const PackedStringArray& stlFiles,
                                         const PackedStringArray& includePaths,
                                         const String& outDir)
{
  try
  {
    std::vector<std::filesystem::path> includes;
    for (const auto& i: includePaths)
    {
      includes.push_back(toPath(i));
    }
    sen::lang::TypeSetContext context;
    for (const auto& f: stlFiles)
    {
      std::ignore = sen::lang::readTypesFile(toPath(f), includes, context, {});
    }
    return writeFiles(context, outDir);
  }
  catch (const std::exception& e)
  {
    return failure(gd(e.what()));
  }
}

void SenCodegen::_bind_methods()
{
  ClassDB::bind_static_method("SenCodegen",
                              D_METHOD("generate_from_fom", "fom_dirs", "mappings", "out_dir", "extensions"),
                              &SenCodegen::generate_from_fom,
                              DEFVAL(PackedStringArray()));
  ClassDB::bind_static_method("SenCodegen",
                              D_METHOD("generate_from_stl", "stl_files", "include_paths", "out_dir"),
                              &SenCodegen::generate_from_stl);
}

}  // namespace godot_sen

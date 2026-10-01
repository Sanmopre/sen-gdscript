// sen-gdgen: generates GDScript bindings for Sen types from STL or HLA FOM files.

#include "cli_input.h"
#include "gd_generator.h"

#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"

#include <CLI/App.hpp>
#include <CLI/CLI.hpp>  // NOLINT(misc-include-cleaner): CLI11 needs all headers to link its vtables

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <tuple>

namespace
{

[[nodiscard]] bool hasContents(const std::filesystem::path& path, const std::string& contents)
{
  std::ifstream in(path, std::ios::binary);
  if (!in)
  {
    return false;
  }
  const std::string existing {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  return existing == contents;
}

/// Writes every file, leaving unchanged ones untouched so Godot does not reload them. Prints each
/// path either way: the editor plugin reads this list to find stale files.
void writeOutputs(const std::filesystem::path& outDir, const sen_godot::GdGenerator::FileContents& contents)
{
  for (const auto& [relPath, body]: contents)
  {
    const auto outPath = outDir / relPath;
    if (hasContents(outPath, body))
    {
      std::cout << "gd> " << outPath.generic_string() << '\n';
      continue;
    }
    std::filesystem::create_directories(outPath.parent_path());
    std::ofstream out(outPath, std::ios::binary);
    out << body;
    if (!out)
    {
      throw std::runtime_error("cannot write " + outPath.string());
    }
    std::cout << "gd> " << outPath.generic_string() << '\n';
  }
}

void generate(const sen::lang::TypeSetContext& typeSets, const std::filesystem::path& outDir)
{
  sen_godot::GdGenerator generator;
  writeOutputs(outDir, generator.generate(typeSets));
}

}  // namespace

int main(int argc, char* argv[])
{
  CLI::App app {"Generates GDScript bindings for Sen types"};
  app.name("sen-gdgen");
  app.require_subcommand(1);

  std::string outDir;
  auto addOutDir = [&outDir](CLI::App* sub)
  {
    // `-o`, not cli_gen's `-d`: the fom subcommand already uses `-d` for its input directories.
    sub->add_option("-o, --out-dir", outDir, "Output directory for the generated .gd files")->required();
  };

  auto* stl = sen_godot::setupStlInput(app,
                                       [&outDir](auto args)
                                       {
                                         const auto settings = sen_godot::readTypeSettings(args->codegenOptionsFile);
                                         sen::lang::TypeSetContext typeSets;
                                         for (const auto& fileName: args->inputs)
                                         {
                                           std::ignore =
                                             sen::lang::readTypesFile(fileName, args->includePaths, typeSets, settings);
                                         }
                                         generate(typeSets, outDir);
                                       });
  addOutDir(stl);

  auto* fom = sen_godot::setupFomInput(app,
                                       [&outDir](auto args)
                                       {
                                         const auto settings = sen_godot::readTypeSettings(args->codegenOptionsFile);
                                         generate(sen::lang::parseFomDocuments(args->paths, args->mappingFiles, settings),
                                                  outDir);
                                       });
  addOutDir(fom);

  try
  {
    CLI11_PARSE(app, argc, argv)
  }
  catch (const std::exception& e)
  {
    std::cerr << "sen-gdgen: " << e.what() << '\n';
    return 1;
  }
  return 0;
}

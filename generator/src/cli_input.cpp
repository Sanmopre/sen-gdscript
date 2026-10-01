#include "cli_input.h"

#include <CLI/App.hpp>
#include <CLI/CLI.hpp>  // NOLINT(misc-include-cleaner): CLI11 needs all headers to link its vtables
#include <CLI/Validators.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace
{

[[nodiscard]] nlohmann::json readJsonFile(const std::filesystem::path& path)
{
  std::ifstream in(path);
  if (!in)
  {
    throw std::runtime_error("cannot open settings file " + path.string());
  }
  return nlohmann::json::parse(in);
}

void populateStringSet(const nlohmann::json& settings, std::string_view listName, std::unordered_set<std::string>& set)
{
  const auto itr = settings.find(listName);
  if (itr == settings.end())
  {
    return;
  }

  if (!itr->empty() && !itr->is_array())
  {
    throw std::runtime_error(std::string("expecting a list for ").append(listName));
  }

  for (const auto& memberName: *itr)
  {
    if (!memberName.is_string())
    {
      throw std::runtime_error(std::string("expecting strings in the list ").append(listName));
    }
    set.insert(memberName.get<std::string>());
  }
}

}  // namespace

namespace sen_godot
{

CLI::App* setupStlInput(CLI::App& app, std::function<void(std::shared_ptr<StlArgs>)>&& action)
{
  auto args = std::make_shared<StlArgs>();

  auto* stl = app.add_subcommand("stl", "Process STL files");
  stl->add_option("stl_files", args->inputs, "STL files")->required()->check(CLI::ExistingFile);
  stl->add_option("-i, --import", args->includePaths, "Paths where other STL files can be found");
  stl->add_option("-b,--base-path,--base_path", args->basePath, "Accepted for cli_gen parity; unused");
  stl->add_option("-s, --settings", args->codegenOptionsFile, "Code generation settings file")
    ->check(CLI::ExistingFile);
  stl->callback([args, act = std::move(action)]() { act(args); });
  return stl;
}

CLI::App* setupFomInput(CLI::App& app, std::function<void(std::shared_ptr<FomArgs>)>&& action)
{
  auto args = std::make_shared<FomArgs>();

  auto* fom = app.add_subcommand("fom", "Process HLA FOM files");
  fom->add_option("-m, --mappings", args->mappingFiles, "XML defining custom mappings between sen and HLA")
    ->delimiter(',')
    ->check(CLI::ExistingFile);
  fom->add_option("-d, --directories", args->paths, "Directories containing FOM XML files")
    ->check(CLI::ExistingDirectory)
    ->required();
  fom->add_option("-s, --settings", args->codegenOptionsFile, "Code generation settings file")
    ->check(CLI::ExistingFile);
  fom->callback([args, act = std::move(action)]() { act(args); });
  return fom;
}

sen::lang::TypeSettings readTypeSettings(const std::filesystem::path& path)
{
  if (path.empty())
  {
    return {};
  }

  const auto file = readJsonFile(path);
  sen::lang::TypeSettings result;

  if (auto classesItr = file.find("classes"); classesItr != file.end())
  {
    for (const auto& classElem: classesItr->items())
    {
      sen::lang::ClassAnnotations classAnnotations;
      populateStringSet(classElem.value(), "deferredMethods", classAnnotations.deferredMethods);
      populateStringSet(classElem.value(), "checkedProperties", classAnnotations.checkedProperties);
      result.classAnnotations[classElem.key()] = classAnnotations;
    }
  }

  return result;
}

}  // namespace sen_godot

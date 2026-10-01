// Command-line inputs shared by every sen-gdgen subcommand. Mirrors Sen's own cli_gen (`stl` and
// `fom` subcommands with the same flags) so both tools take the same arguments.

#pragma once

#include "sen/core/lang/stl_resolver.h"

#include <CLI/App.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sen_godot
{

struct StlArgs
{
  std::vector<std::filesystem::path> inputs;
  std::vector<std::filesystem::path> includePaths;
  // Accepted for parity with cli_gen; only its C++ generator reads it.
  std::string basePath;
  std::string codegenOptionsFile;
};

struct FomArgs
{
  std::vector<std::filesystem::path> paths;
  std::vector<std::filesystem::path> mappingFiles;
  std::string codegenOptionsFile;
};

CLI::App* setupStlInput(CLI::App& app, std::function<void(std::shared_ptr<StlArgs>)>&& action);

CLI::App* setupFomInput(CLI::App& app, std::function<void(std::shared_ptr<FomArgs>)>&& action);

/// Reads a cli_gen code generation settings file. An empty path yields default settings.
[[nodiscard]] sen::lang::TypeSettings readTypeSettings(const std::filesystem::path& path);

}  // namespace sen_godot

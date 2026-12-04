#include "runtime/sen_runtime.h"

#include "sen/kernel/bootloader.h"
#include "sen/kernel/kernel_config.h"

#include <exception>
#include <filesystem>

#ifdef _WIN32
#  include <windows.h>
#endif

namespace godot_sen
{

SenRuntime::SenRuntime() = default;

SenRuntime::~SenRuntime() { stop(); }

void SenRuntime::addLibrarySearchDir(const std::string& dir)
{
#ifdef _WIN32
  // Sen loads plugins with LoadLibraryA (standard search order). SetDllDirectory adds `dir` to it.
  std::wstring wide = std::filesystem::path(dir).wstring();
  SetDllDirectoryW(wide.c_str());
  // Also prepend to PATH so that dependent DLLs of packages resolve from the same place.
  std::string path = std::getenv("PATH") ? std::getenv("PATH") : "";
  if (path.find(dir) == std::string::npos)
  {
    path = dir + ";" + path;
    _putenv_s("PATH", path.c_str());
  }
#else
  (void)dir;
#endif
}

std::string SenRuntime::start(const RuntimeOptions& options)
{
  if (kernel_)
  {
    return {};
  }

  try
  {
    std::unique_ptr<sen::kernel::Bootloader> boot;
    if (!options.configYamlPath.empty())
    {
      boot = sen::kernel::Bootloader::fromYamlFile(options.configYamlPath, false);
    }
    else
    {
      std::string yaml = "kernel:\n  appName: " + options.appName + "\n";
      if (options.enableNetwork)
      {
        yaml += "load:\n  - name: ether\n    group: 10\n";
      }
      boot = sen::kernel::Bootloader::fromYamlString(yaml, false);
    }

    auto config = boot->getConfig();

    auto params = config.getParams();
    params.crashReportDisabled = true;  // never install crash handlers inside Godot
    if (params.appName.empty())
    {
      params.appName = options.appName;
    }
    config.setParams(params);

    component_ = std::make_unique<BridgeComponent>(&commands_, &notifications_, options.freqHz, options.imports, options.typeSources);

    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.component.instance = component_.get();
    toLoad.component.info.name = "godot_bridge";
    toLoad.component.info.description = "Godot <-> Sen bridge";
    toLoad.component.config.group = 3;
    toLoad.config.group = 3;
    config.addToLoad(std::move(toLoad));

    kernel_ = std::make_unique<sen::kernel::Kernel>(std::move(config));
    std::ignore = kernel_->run(sen::kernel::KernelBlockMode::doNotBlock);
  }
  catch (const std::exception& e)
  {
    kernel_.reset();
    component_.reset();
    return e.what();
  }
  catch (...)
  {
    kernel_.reset();
    component_.reset();
    return "unknown error while starting the Sen kernel";
  }

  return {};
}

void SenRuntime::stop()
{
  if (kernel_)
  {
    kernel_->requestStop(0);  // in doNotBlock mode, this performs the shutdown on the calling thread
    kernel_.reset();
  }
  component_.reset();
  commands_.clear();
}

const sen::CustomTypeRegistry* SenRuntime::getImportedTypes() const noexcept
{
  return component_ ? component_->getImportedTypes() : nullptr;
}

const sen::CustomTypeRegistry* SenRuntime::getKernelTypes() const noexcept
{
  return component_ ? component_->getKernelTypes() : nullptr;
}

}  // namespace godot_sen

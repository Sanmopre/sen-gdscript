// Owns the embedded Sen kernel and the queues to/from the Godot main thread.
#pragma once

#include "runtime/bridge_component.h"
#include "runtime/messages.h"
#include "runtime/type_loader.h"

#include "sen/kernel/kernel.h"

#include <memory>
#include <string>
#include <vector>

namespace godot_sen
{

struct RuntimeOptions
{
  std::string configYamlPath;        // optional absolute path to a Sen YAML (kernel/components/ether...)
  bool enableNetwork = true;         // add ether when no YAML is given
  double freqHz = 60.0;              // bridge component frequency
  std::vector<std::string> imports;  // Sen packages to import (for local types)
  std::string appName = "godot";
  TypeSources typeSources;           // types loaded at runtime (STL / FOM), for publishing
};

class SenRuntime
{
public:
  SenRuntime();
  ~SenRuntime();

  /// Starts the kernel. Returns an empty string on success, or an error description.
  [[nodiscard]] std::string start(const RuntimeOptions& options);
  void stop();
  [[nodiscard]] bool isStarted() const noexcept { return kernel_ != nullptr; }

  void post(Command&& cmd) { commands_.push(std::move(cmd)); }
  [[nodiscard]] std::vector<Notification> takeNotifications() { return notifications_.take(); }

  [[nodiscard]] const sen::CustomTypeRegistry* getImportedTypes() const noexcept;

  /// The kernel's type registry (native, imported and runtime-loaded types). Thread-safe lookups.
  [[nodiscard]] const sen::CustomTypeRegistry* getKernelTypes() const noexcept;

  /// Adds a directory to the DLL search path (Windows) so Sen plugins/packages are found.
  static void addLibrarySearchDir(const std::string& dir);

private:
  SwapQueue<Command> commands_;
  SwapQueue<Notification> notifications_;
  std::unique_ptr<BridgeComponent> component_;
  std::unique_ptr<sen::kernel::Kernel> kernel_;
};

}  // namespace godot_sen

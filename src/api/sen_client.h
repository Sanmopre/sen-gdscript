#pragma once

#include "api/sen_call.h"
#include "api/sen_object.h"
#include "api/sen_subscription.h"
#include "runtime/sen_runtime.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <map>
#include <memory>
#include <string>

namespace godot_sen
{

/// Entry point: embeds a Sen kernel in Godot. Add it as an autoload (or a node in your scene).
class SenClient: public godot::Node
{
  GDCLASS(SenClient, godot::Node)

public:
  SenClient();
  ~SenClient() override;

  // --- configuration (set before start)
  void set_config_path(const godot::String& p) { configPath_ = p; }
  godot::String get_config_path() const { return configPath_; }
  void set_network_enabled(bool v) { network_ = v; }
  bool is_network_enabled() const { return network_; }
  void set_frequency_hz(double v) { freqHz_ = v; }
  double get_frequency_hz() const { return freqHz_; }
  void set_imports(const godot::PackedStringArray& v) { imports_ = v; }
  godot::PackedStringArray get_imports() const { return imports_; }
  void set_auto_start(bool v) { autoStart_ = v; }
  bool get_auto_start() const { return autoStart_; }
  void set_library_paths(const godot::PackedStringArray& v) { libraryPaths_ = v; }
  godot::PackedStringArray get_library_paths() const { return libraryPaths_; }
  void set_run_in_editor(bool v) { runInEditor_ = v; }
  bool get_run_in_editor() const { return runInEditor_; }

  // --- API
  godot::Error start();
  void stop();
  bool is_running() const;
  godot::Ref<SenSubscription> open(const godot::String& query);
  godot::Ref<SenObject> get_object(int64_t id) const;
  godot::Array get_objects() const;
  godot::Dictionary get_type(const godot::String& qualifiedName) const;
  godot::PackedStringArray list_types() const;
  void poll();

  // --- internal
  godot::Ref<SenCall> submitInvoke(SenObject* obj, std::string member, bool isSetter, sen::VarList args,
                                   const sen::Type* returnType);
  void closeSubscription(SenSubscription* sub);
  static godot::Ref<SenCall> failedCall(const godot::String& method, const godot::String& error);

  void _notification(int what);
  void _process(double delta) override;
  void _ready() override;

protected:
  static void _bind_methods();

private:
  struct PendingCall
  {
    godot::Ref<SenCall> call;
    const sen::Type* returnType = nullptr;
    std::unique_ptr<sen::ConstTypeHandle<sen::ClassType>> keepAlive;
  };

  struct ObjEntry
  {
    godot::Ref<SenObject> object;
    int refs = 0;
  };

  void handle(NtfObjectAdded& n);
  void handle(NtfObjectRemoved& n);
  void handle(NtfPropertyChanged& n);
  void handle(NtfEvent& n);
  void handle(NtfCallDone& n);
  void handle(NtfSubscriptionError& n);
  void handle(NtfLog& n);

  godot::String configPath_;
  bool network_ = true;
  double freqHz_ = 60.0;
  godot::PackedStringArray imports_;
  godot::PackedStringArray libraryPaths_;
  bool autoStart_ = true;
  bool runInEditor_ = false;

  std::unique_ptr<SenRuntime> runtime_;
  int64_t nextSubId_ = 1;
  int64_t nextCallId_ = 1;
  godot::HashMap<int64_t, godot::Ref<SenSubscription>> subscriptions_;
  godot::HashMap<uint32_t, ObjEntry> objects_;
  std::map<int64_t, PendingCall> pendingCalls_;
  std::map<std::string, sen::ConstTypeHandle<sen::ClassType>> seenClasses_;

  static SenClient* active_;
};

}  // namespace godot_sen

#pragma once

#include "api/sen_call.h"
#include "api/sen_local_object.h"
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
  // types loaded at runtime from STL / FOM files (to publish objects of those classes)
  void set_stl_files(const godot::PackedStringArray& v) { stlFiles_ = v; }
  godot::PackedStringArray get_stl_files() const { return stlFiles_; }
  void set_stl_include_paths(const godot::PackedStringArray& v) { stlIncludes_ = v; }
  godot::PackedStringArray get_stl_include_paths() const { return stlIncludes_; }
  void set_fom_dirs(const godot::PackedStringArray& v) { fomDirs_ = v; }
  godot::PackedStringArray get_fom_dirs() const { return fomDirs_; }
  void set_fom_mappings(const godot::PackedStringArray& v) { fomMappings_ = v; }
  godot::PackedStringArray get_fom_mappings() const { return fomMappings_; }
  // Sen codegen settings JSON files ({"classes": {"pkg.Class": {"checkedProperties": [..], "deferredMethods": [..]}}})
  void set_codegen_settings(const godot::PackedStringArray& v) { codegenSettings_ = v; }
  godot::PackedStringArray get_codegen_settings() const { return codegenSettings_; }

  // --- API
  godot::Error start();
  void stop();
  bool is_running() const;
  godot::Ref<SenSubscription> open(const godot::String& query);
  godot::Ref<SenObject> get_object(int64_t id) const;
  godot::Array get_objects() const;
  godot::Dictionary get_type(const godot::String& qualifiedName) const;
  godot::PackedStringArray list_types() const;
  int64_t get_type_hash(const godot::String& qualifiedName) const;
  godot::String get_type_signature(const godot::String& qualifiedName) const;
  void poll();
  godot::Error publish(const godot::String& bus, const godot::Ref<SenLocalObject>& object,
                       const godot::Dictionary& values = godot::Dictionary());
  void unpublish(const godot::Ref<SenLocalObject>& object);
  godot::Array get_published_objects() const;

  // --- internal
  [[nodiscard]] static SenClient* getActive() { return active_; }
  [[nodiscard]] sen::MaybeConstTypeHandle<sen::ClassType> findClass(const std::string& name) const;
  void postCommand(Command&& cmd);
  void flushLocalObject(SenLocalObject* object);
  void unpublish(SenLocalObject* object);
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
  void handle(NtfPublished& n);
  void handle(NtfPublishFailed& n);
  void handle(NtfMethodCall& n);
  void handle(NtfRemoteSet& n);
  void handle(NtfLocalError& n);
  [[nodiscard]] SenLocalObject* findLocal(int64_t localKey) const;
  [[nodiscard]] sen::MaybeConstTypeHandle<> findType(const std::string& name) const;

  godot::String configPath_;
  bool network_ = true;
  double freqHz_ = 60.0;
  godot::PackedStringArray imports_;
  godot::PackedStringArray libraryPaths_;
  bool autoStart_ = true;
  bool runInEditor_ = false;
  godot::PackedStringArray stlFiles_;
  godot::PackedStringArray stlIncludes_;
  godot::PackedStringArray fomDirs_;
  godot::PackedStringArray fomMappings_;
  godot::PackedStringArray codegenSettings_;

  std::unique_ptr<SenRuntime> runtime_;
  int64_t nextSubId_ = 1;
  int64_t nextCallId_ = 1;
  godot::HashMap<int64_t, godot::Ref<SenSubscription>> subscriptions_;
  godot::HashMap<uint32_t, ObjEntry> objects_;
  std::map<int64_t, PendingCall> pendingCalls_;
  std::map<std::string, sen::ConstTypeHandle<sen::ClassType>> seenClasses_;
  godot::HashMap<int64_t, godot::Ref<SenLocalObject>> localObjects_;  // publishing or published

  static SenClient* active_;
};

}  // namespace godot_sen

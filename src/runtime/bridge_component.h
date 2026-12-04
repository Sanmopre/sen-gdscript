// A Sen component, instantiated in memory inside the embedded kernel, that serves Godot.
// Every sen::Object access happens on this component's thread.
#pragma once

#include "runtime/messages.h"
#include "runtime/scripted_object.h"
#include "runtime/type_loader.h"

#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/package_manager.h"

#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace godot_sen
{

class BridgeComponent final: public sen::kernel::Component
{
public:
  BridgeComponent(SwapQueue<Command>* commands,
                  SwapQueue<Notification>* notifications,
                  double freqHz,
                  std::vector<std::string> imports,
                  TypeSources typeSources = {});
  ~BridgeComponent() override;

  sen::kernel::FuncResult load(sen::kernel::LoadApi&& api) override;
  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override;
  [[nodiscard]] bool isRealTimeOnly() const noexcept override { return true; }

  [[nodiscard]] bool isRunning() const noexcept { return running_.load(); }

  /// Types imported from packages (valid after load()).
  [[nodiscard]] const sen::CustomTypeRegistry* getImportedTypes() const noexcept;

  /// The kernel registry (valid after load()).
  [[nodiscard]] const sen::CustomTypeRegistry* getKernelTypes() const noexcept { return kernelTypes_; }

private:
  struct Subscription
  {
    int64_t id = 0;
    std::shared_ptr<sen::ObjectSource> source;
    std::shared_ptr<sen::ObjectProvider> provider;
    std::string providerName;
    std::unique_ptr<sen::ObjectList<sen::Object>> list;
  };

  struct Tracked
  {
    std::shared_ptr<sen::Object> object;
    std::vector<sen::ConnectionGuard> guards;
    std::set<int64_t> subscriptions;
  };

  void processCommands();
  void handle(CmdOpen& cmd);
  void handle(CmdClose& cmd);
  void handle(CmdInvoke& cmd);
  void handle(CmdPublish& cmd);
  void handle(CmdUnpublish& cmd);
  void handle(CmdSetNext& cmd);
  void handle(CmdEmitEvent& cmd);
  void handle(CmdMethodReply& cmd);

  void parkCall(int64_t localKey, ScriptedObject& obj, ParkedCall&& call);
  void unpublish(int64_t localKey, const std::string& reason);

  void objectAdded(int64_t subId, sen::Object* obj);
  void objectRemoved(int64_t subId, sen::Object* obj);
  void closeSubscription(Subscription& sub);

  void log(int level, std::string msg);

private:
  SwapQueue<Command>* commands_;
  SwapQueue<Notification>* notifications_;
  double freqHz_;
  std::vector<std::string> imports_;
  TypeSources typeSources_;
  sen::CustomTypeRegistry* kernelTypes_ = nullptr;

  sen::kernel::RunApi* api_ = nullptr;
  std::unique_ptr<sen::kernel::PackageManager> packageManager_;
  std::map<int64_t, std::unique_ptr<Subscription>> subscriptions_;
  std::map<ObjectKey, Tracked> tracked_;

  struct Published
  {
    std::shared_ptr<ScriptedObject> object;
    std::shared_ptr<sen::ObjectSource> source;
  };
  struct Parked
  {
    int64_t localKey = 0;
    std::weak_ptr<sen::Object> object;
    ParkedCall call;
  };
  std::map<int64_t, Published> published_;  // by localKey
  std::map<int64_t, Parked> parked_;        // by callId
  int64_t nextCallId_ = 1;
  std::atomic_bool running_ = false;
};

}  // namespace godot_sen

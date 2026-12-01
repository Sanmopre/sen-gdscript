#include "runtime/bridge_component.h"

#include "sen/core/base/duration.h"
#include "sen/core/base/hash32.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/interest.h"

#include <exception>
#include <string>
#include <utility>

namespace godot_sen
{

namespace
{

std::string describeException(const std::exception_ptr& ptr)
{
  try
  {
    std::rethrow_exception(ptr);
  }
  catch (const std::exception& e)
  {
    return e.what();
  }
  catch (...)
  {
    return "unknown error";
  }
}

}  // namespace

BridgeComponent::BridgeComponent(SwapQueue<Command>* commands,
                                 SwapQueue<Notification>* notifications,
                                 double freqHz,
                                 std::vector<std::string> imports)
  : commands_(commands), notifications_(notifications), freqHz_(freqHz), imports_(std::move(imports))
{
}

BridgeComponent::~BridgeComponent() = default;

const sen::CustomTypeRegistry* BridgeComponent::getImportedTypes() const noexcept
{
  return packageManager_ ? &packageManager_->getImportedTypes() : nullptr;
}

sen::kernel::FuncResult BridgeComponent::load(sen::kernel::LoadApi&& api)
{
  packageManager_ = std::make_unique<sen::kernel::PackageManager>(api.getTypes());
  if (!imports_.empty())
  {
    try
    {
      packageManager_->import(imports_);
    }
    catch (const std::exception& e)
    {
      log(2, std::string("could not import Sen packages: ") + e.what());
    }
  }
  return done();
}

sen::kernel::FuncResult BridgeComponent::run(sen::kernel::RunApi& api)
{
  api_ = &api;
  running_ = true;
  log(0, "bridge component running");

  auto result = api.execLoop(sen::Duration::fromHertz(freqHz_), [this]() { processCommands(); }, false);

  // tear everything down on our own thread
  for (auto& [id, sub]: subscriptions_)
  {
    closeSubscription(*sub);
  }
  subscriptions_.clear();
  tracked_.clear();

  running_ = false;
  api_ = nullptr;
  return result;
}

void BridgeComponent::log(int level, std::string msg) { notifications_->push(NtfLog {level, std::move(msg)}); }

void BridgeComponent::processCommands()
{
  auto cmds = commands_->take();
  for (auto& cmd: cmds)
  {
    try
    {
      std::visit([this](auto& c) { handle(c); }, cmd);
    }
    catch (const std::exception& e)
    {
      log(2, std::string("error processing command: ") + e.what());
    }
  }
}

// -------------------------------------------------------------------------------------------------
// Subscriptions
// -------------------------------------------------------------------------------------------------

void BridgeComponent::handle(CmdOpen& cmd)
{
  std::shared_ptr<sen::Interest> interest;
  try
  {
    interest = sen::Interest::make(cmd.query, api_->getTypes());
  }
  catch (const std::exception& e)
  {
    notifications_->push(NtfSubscriptionError {cmd.subId, std::string("invalid query: ") + e.what()});
    return;
  }

  if (!interest->getBusCondition().has_value())
  {
    notifications_->push(NtfSubscriptionError {cmd.subId, "the query must specify a bus (SELECT ... FROM session.bus)"});
    return;
  }

  const auto& bus = interest->getBusCondition().value();
  const std::string busAddr = bus.sessionName + "." + bus.busName;

  auto sub = std::make_unique<Subscription>();
  sub->id = cmd.subId;
  sub->source = api_->getSource(busAddr);
  sub->providerName = busAddr + ".godot." + std::to_string(cmd.subId);
  sub->provider = sub->source->getOrCreateNamedProvider(sub->providerName, interest);
  sub->list = std::make_unique<sen::ObjectList<sen::Object>>();

  const int64_t subId = cmd.subId;
  std::ignore = sub->list->onAdded(
    [this, subId](const auto& iterators)
    {
      for (auto* obj: iterators)
      {
        objectAdded(subId, obj);
      }
    });
  std::ignore = sub->list->onRemoved(
    [this, subId](const auto& iterators)
    {
      for (auto* obj: iterators)
      {
        objectRemoved(subId, obj);
      }
    });

  auto* raw = sub.get();
  subscriptions_[cmd.subId] = std::move(sub);
  raw->provider->addListener(raw->list.get(), true);
}

void BridgeComponent::handle(CmdClose& cmd)
{
  auto itr = subscriptions_.find(cmd.subId);
  if (itr == subscriptions_.end())
  {
    return;
  }
  closeSubscription(*itr->second);
  subscriptions_.erase(itr);
}

void BridgeComponent::closeSubscription(Subscription& sub)
{
  if (sub.provider && sub.list)
  {
    sub.provider->removeListener(sub.list.get(), true);  // fires onRemoved for the remaining objects
  }
  if (sub.source)
  {
    sub.source->removeNamedProvider(sub.providerName);
  }
  sub.provider.reset();
  sub.source.reset();
}

void BridgeComponent::objectAdded(int64_t subId, sen::Object* obj)
{
  const ObjectKey key = obj->getId().get();
  auto [itr, inserted] = tracked_.try_emplace(key);
  auto& entry = itr->second;
  entry.subscriptions.insert(subId);

  const auto cls = obj->getClass();

  if (inserted)
  {
    entry.object = obj->shared_from_this();
    auto* queue = api_->getWorkQueue();

    for (const auto& prop: cls->getProperties(sen::ClassType::SearchMode::includeParents))
    {
      const sen::Property* p = prop.get();
      auto weak = std::weak_ptr<sen::Object>(entry.object);
      entry.guards.push_back(obj->onPropertyChangedUntyped(
        p,
        {queue,
         [this, weak, p, key](const auto& /*args*/)
         {
           if (auto o = weak.lock())
           {
             notifications_->push(NtfPropertyChanged {key, std::string(p->getName()), o->getPropertyUntyped(p)});
           }
         }}));
    }

    for (const auto& ev: cls->getEvents(sen::ClassType::SearchMode::includeParents))
    {
      const sen::Event* e = ev.get();
      entry.guards.push_back(obj->onEventUntyped(
        e,
        {queue,
         [this, e, key](const auto& args)
         { notifications_->push(NtfEvent {key, std::string(e->getName()), sen::VarList(args)}); }}));
    }
  }

  // every subscription gets its own "added" with a fresh snapshot
  NtfObjectAdded added {subId, key, obj->getName(), obj->getLocalName(), cls, {}};
  for (const auto& prop: cls->getProperties(sen::ClassType::SearchMode::includeParents))
  {
    try
    {
      added.properties.try_emplace(std::string(prop->getName()), obj->getPropertyUntyped(prop.get()));
    }
    catch (const std::exception& e)
    {
      log(1, std::string("could not read property ") + std::string(prop->getName()) + ": " + e.what());
    }
  }
  notifications_->push(std::move(added));
}

void BridgeComponent::objectRemoved(int64_t subId, sen::Object* obj)
{
  const ObjectKey key = obj->getId().get();
  notifications_->push(NtfObjectRemoved {subId, key});

  auto itr = tracked_.find(key);
  if (itr == tracked_.end())
  {
    return;
  }
  itr->second.subscriptions.erase(subId);
  if (itr->second.subscriptions.empty())
  {
    tracked_.erase(itr);
  }
}

// -------------------------------------------------------------------------------------------------
// Calls
// -------------------------------------------------------------------------------------------------

void BridgeComponent::handle(CmdInvoke& cmd)
{
  auto fail = [this, &cmd](std::string err) { notifications_->push(NtfCallDone {cmd.callId, false, {}, std::move(err)}); };

  auto itr = tracked_.find(cmd.objectId);
  if (itr == tracked_.end())
  {
    fail("object is no longer available");
    return;
  }

  auto& obj = itr->second.object;
  const auto cls = obj->getClass();

  const sen::Method* method = nullptr;
  if (cmd.isSetter)
  {
    const auto* prop = cls->searchPropertyByName(cmd.method);
    if (prop == nullptr)
    {
      fail("no property named '" + cmd.method + "'");
      return;
    }
    if (prop->getCategory() != sen::PropertyCategory::dynamicRW)
    {
      fail("property '" + cmd.method + "' is not writable");
      return;
    }
    method = &prop->getSetterMethod();
  }
  else
  {
    method = cls->searchMethodByName(cmd.method);
    if (method == nullptr)
    {
      fail("no method named '" + cmd.method + "' in class " + std::string(cls->getQualifiedName()));
      return;
    }
  }

  const int64_t callId = cmd.callId;
  const bool isVoid = method->getReturnType()->isVoidType();
  obj->invokeUntyped(method,
                     cmd.args,
                     {api_->getWorkQueue(),
                      [this, callId, isVoid](const sen::MethodResult<sen::Var>& result)
                      {
                        if (result.isOk())
                        {
                          notifications_->push(
                            NtfCallDone {callId, true, isVoid ? sen::Var {} : result.getValue(), {}});
                        }
                        else
                        {
                          notifications_->push(NtfCallDone {callId, false, {}, describeException(result.getError())});
                        }
                      }});
}

}  // namespace godot_sen

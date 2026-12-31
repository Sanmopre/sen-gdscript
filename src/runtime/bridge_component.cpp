#include "runtime/bridge_component.h"

#include "sen/core/base/duration.h"
#include "sen/core/base/hash32.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/obj/callback.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/obj/interest.h"

#include <chrono>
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
                                 std::vector<std::string> imports,
                                 TypeSources typeSources)
  : commands_(commands)
  , notifications_(notifications)
  , freqHz_(freqHz)
  , imports_(std::move(imports))
  , typeSources_(std::move(typeSources))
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

  kernelTypes_ = &api.getTypes();
  if (!typeSources_.empty())
  {
    const auto t0 = std::chrono::steady_clock::now();
    auto loaded = loadTypes(typeSources_);
    for (const auto& err: loaded.errors)
    {
      log(2, "could not load Sen types: " + err);
    }
    std::vector<std::string> canonErrors;
    const auto canonical = canonicalizeTypes(loaded.types, api.getTypes(), canonErrors);
    for (const auto& err: canonErrors)
    {
      log(2, "could not rebuild Sen type " + err);
    }
    std::vector<std::string> conflicts;
    const auto added = registerTypes(api.getTypes(), canonical, conflicts);
    for (const auto& name: conflicts)
    {
      log(1, "type " + name + " is already known with a different definition; keeping the known one");
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    log(0, "loaded " + std::to_string(added) + " Sen types at runtime (" + std::to_string(loaded.types.size()) +
             " parsed) in " + std::to_string(ms) + " ms");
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
  while (!published_.empty())
  {
    unpublish(published_.begin()->first, "Sen kernel stopped");
  }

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
             notifications_->push(NtfPropertyChanged {key,
                                                     std::string(p->getName()),
                                                     o->getPropertyUntyped(p),
                                                     o->getLastCommitTime().sinceEpoch().getNanoseconds(),
                                                     steadyMicros()});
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

// -------------------------------------------------------------------------------------------------
// Publishing
// -------------------------------------------------------------------------------------------------

void BridgeComponent::handle(CmdPublish& cmd)
{
  if (published_.count(cmd.localKey) != 0)
  {
    notifications_->push(NtfPublishFailed {cmd.localKey, "the object is already published"});
    return;
  }
  try
  {
    const auto cls = ScriptedObject::publishableClass(cmd.cls);
    const int64_t key = cmd.localKey;
    ScriptedObject::Hooks hooks;
    hooks.onCall = [this, key](ScriptedObject& obj, ParkedCall&& call) { parkCall(key, obj, std::move(call)); };
    hooks.onRemoteSet = [this, key](ScriptedObject& /*obj*/, const sen::Property* prop, const sen::Var& value)
    { notifications_->push(NtfRemoteSet {key, std::string(prop->getName()), value}); };

    auto obj = std::make_shared<ScriptedObject>(cmd.name, cls, cmd.values, std::move(hooks));
    auto source = api_->getSource(cmd.bus);
    if (!source->add(obj))
    {
      notifications_->push(NtfPublishFailed {key, "the bus refused the object (is the name '" + cmd.name +
                                                    "' already used on " + cmd.bus + "?)"});
      return;
    }
    published_[key] = Published {obj, source};
    notifications_->push(NtfPublished {key, obj->getId().get()});
  }
  catch (const std::exception& e)
  {
    notifications_->push(NtfPublishFailed {cmd.localKey, e.what()});
  }
}

void BridgeComponent::handle(CmdUnpublish& cmd) { unpublish(cmd.localKey, "the object was unpublished"); }

void BridgeComponent::unpublish(int64_t localKey, const std::string& reason)
{
  auto itr = published_.find(localKey);
  if (itr == published_.end())
  {
    return;
  }
  auto entry = std::move(itr->second);
  published_.erase(itr);

  // answer what is still waiting for GDScript
  for (auto p = parked_.begin(); p != parked_.end();)
  {
    if (p->second.localKey == localKey)
    {
      auto parked = std::move(p->second);
      p = parked_.erase(p);
      const std::string err = reason;
      std::visit([&err](auto& fwd) { fwd([err](auto& /*out*/) { throw std::runtime_error(err); }); },
                 parked.call.forwarder);
    }
    else
    {
      ++p;
    }
  }
  entry.source->remove(entry.object);
}

void BridgeComponent::handle(CmdSetNext& cmd)
{
  auto itr = published_.find(cmd.localKey);
  if (itr == published_.end())
  {
    return;
  }
  for (auto& [name, value]: cmd.values)
  {
    try
    {
      itr->second.object->setNext(name, std::move(value));
    }
    catch (const std::exception& e)
    {
      notifications_->push(NtfLocalError {cmd.localKey, "property '" + name + "': " + e.what()});
    }
  }
}

void BridgeComponent::handle(CmdEmitEvent& cmd)
{
  auto itr = published_.find(cmd.localKey);
  if (itr == published_.end())
  {
    notifications_->push(NtfLocalError {cmd.localKey, "event '" + cmd.event + "' emitted while not published"});
    return;
  }
  try
  {
    itr->second.object->emitEvent(cmd.event, std::move(cmd.args), cmd.now);
  }
  catch (const std::exception& e)
  {
    notifications_->push(NtfLocalError {cmd.localKey, e.what()});
  }
}

void BridgeComponent::parkCall(int64_t localKey, ScriptedObject& obj, ParkedCall&& call)
{
  const int64_t callId = nextCallId_++;
  NtfMethodCall ntf;
  ntf.localKey = localKey;
  ntf.callId = callId;
  ntf.isCheckedSet = call.kind == ParkedCall::Kind::checkedSet;
  ntf.member = ntf.isCheckedSet ? std::string(call.property->getName()) : std::string(call.method->getName());
  ntf.args = call.args;
  parked_.emplace(callId, Parked {localKey, obj.weak_from_this(), std::move(call)});
  notifications_->push(std::move(ntf));
}

void BridgeComponent::handle(CmdMethodReply& cmd)
{
  auto itr = parked_.find(cmd.callId);
  if (itr == parked_.end())
  {
    return;  // already answered (e.g. the object was unpublished)
  }
  auto parked = std::move(itr->second);
  parked_.erase(itr);

  auto owner = std::dynamic_pointer_cast<ScriptedObject>(parked.object.lock());
  auto& call = parked.call;

  // what to run inside the forwarder: may throw, which Sen reports to the caller as the call's error
  std::function<void(sen::OutputStream*, sen::Var*)> body;
  if (!cmd.ok)
  {
    body = [err = cmd.error](sen::OutputStream*, sen::Var*) { throw std::runtime_error(err); };
  }
  else if (call.kind == ParkedCall::Kind::checkedSet)
  {
    body = [owner, prop = call.property, value = call.args.at(0)](sen::OutputStream*, sen::Var*)
    {
      if (!owner)
      {
        throw std::runtime_error("object no longer exists");
      }
      owner->applyAcceptedSet(prop, value);
    };
  }
  else
  {
    const auto* returnType = call.method->getReturnType().type();
    sen::Var result = std::move(cmd.result);
    if (!returnType->isVoidType())
    {
      try
      {
        ScriptedObject::adapt(*returnType, result);
      }
      catch (const std::exception& e)
      {
        body = [err = std::string("invalid return value: ") + e.what()](sen::OutputStream*, sen::Var*)
        { throw std::runtime_error(err); };
        notifications_->push(NtfLocalError {parked.localKey, "method '" + std::string(call.method->getName()) +
                                                               "' returned an invalid value: " + e.what()});
      }
    }
    if (!body)
    {
      body = [returnType, result = std::move(result)](sen::OutputStream* out, sen::Var* ret)
      {
        if (returnType->isVoidType())
        {
          return;
        }
        if (out != nullptr)
        {
          sen::impl::writeToStream(result, *out, *returnType);
        }
        else
        {
          *ret = result;
        }
      };
    }
  }

  if (auto* s = std::get_if<sen::StreamCallForwarder>(&call.forwarder))
  {
    (*s)([&body](sen::OutputStream& out) { body(&out, nullptr); });
  }
  else
  {
    std::get<sen::VariantCallForwarder>(call.forwarder)([&body](sen::Var& ret) { body(nullptr, &ret); });
  }
}

}  // namespace godot_sen

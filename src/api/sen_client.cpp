#include "api/sen_client.h"

#include "convert/var_convert.h"

#include "sen/core/meta/type_registry.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace godot_sen
{

SenClient* SenClient::active_ = nullptr;

namespace
{
String gd(std::string_view s) { return String::utf8(s.data(), static_cast<int>(s.size())); }
std::string sd(const String& s)
{
  auto cs = s.utf8();
  return std::string(cs.get_data(), static_cast<size_t>(cs.length()));
}
std::string globalPath(const String& p)
{
  if (p.is_empty())
  {
    return {};
  }
  return sd(ProjectSettings::get_singleton()->globalize_path(p));
}
}  // namespace

SenClient::SenClient() = default;

SenClient::~SenClient() { stop(); }

void SenClient::_ready()
{
  set_process(true);
  if (autoStart_ && (!Engine::get_singleton()->is_editor_hint() || runInEditor_))
  {
    start();
  }
}

void SenClient::_notification(int what)
{
  if (what == NOTIFICATION_PREDELETE || what == NOTIFICATION_WM_CLOSE_REQUEST)
  {
    stop();
  }
}

void SenClient::_process(double /*delta*/) { poll(); }

Error SenClient::start()
{
  if (runtime_ && runtime_->isStarted())
  {
    return OK;
  }
  if (active_ != nullptr && active_ != this)
  {
    UtilityFunctions::push_error("SenClient: another SenClient already runs a Sen kernel in this process");
    return ERR_ALREADY_IN_USE;
  }

  for (const auto& dir: libraryPaths_)
  {
    SenRuntime::addLibrarySearchDir(globalPath(dir));
  }

  RuntimeOptions options;
  options.configYamlPath = globalPath(configPath_);
  options.enableNetwork = network_;
  options.freqHz = freqHz_ > 0 ? freqHz_ : 60.0;
  for (const auto& imp: imports_)
  {
    options.imports.push_back(sd(imp));
  }

  runtime_ = std::make_unique<SenRuntime>();
  const auto err = runtime_->start(options);
  if (!err.empty())
  {
    runtime_.reset();
    UtilityFunctions::push_error("SenClient: could not start the Sen kernel: ", gd(err));
    emit_signal("error", gd(err));
    return FAILED;
  }

  active_ = this;
  // re-open subscriptions created before start()
  for (auto& kv: subscriptions_)
  {
    runtime_->post(CmdOpen {kv.key, sd(kv.value->get_query())});
  }
  emit_signal("started");
  return OK;
}

void SenClient::stop()
{
  if (!runtime_)
  {
    return;
  }
  runtime_->stop();
  runtime_.reset();
  if (active_ == this)
  {
    active_ = nullptr;
  }

  for (auto& kv: objects_)
  {
    kv.value.object->invalidate();
  }
  objects_.clear();
  for (auto& [id, pending]: pendingCalls_)
  {
    pending.call->finish(false, Variant(), "Sen kernel stopped");
  }
  pendingCalls_.clear();
  for (auto& kv: subscriptions_)
  {
    kv.value->markClosed();
  }
  subscriptions_.clear();
  emit_signal("stopped");
}

bool SenClient::is_running() const { return runtime_ && runtime_->isStarted(); }

Ref<SenSubscription> SenClient::open(const String& query)
{
  Ref<SenSubscription> sub;
  sub.instantiate();
  const int64_t id = nextSubId_++;
  sub->setup(ObjectID(get_instance_id()), id, query);
  subscriptions_[id] = sub;
  if (runtime_)
  {
    runtime_->post(CmdOpen {id, sd(query)});
  }
  return sub;
}

void SenClient::closeSubscription(SenSubscription* sub)
{
  const int64_t id = sub->get_id();
  if (!subscriptions_.has(id))
  {
    return;
  }
  if (runtime_)
  {
    runtime_->post(CmdClose {id});
  }
  // removal notifications for its objects will arrive; keep the entry until then is not needed:
  // we drop objects immediately for this subscription.
  for (const auto& v: sub->get_objects())
  {
    Ref<SenObject> obj = v;
    NtfObjectRemoved n {id, static_cast<uint32_t>(obj->get_id())};
    handle(n);
  }
  sub->markClosed();
  subscriptions_.erase(id);
}

Ref<SenObject> SenClient::get_object(int64_t id) const
{
  if (auto* e = objects_.getptr(static_cast<uint32_t>(id)))
  {
    return e->object;
  }
  return {};
}

Array SenClient::get_objects() const
{
  Array out;
  for (const auto& kv: objects_)
  {
    out.push_back(kv.value.object);
  }
  return out;
}

Dictionary SenClient::get_type(const String& qualifiedName) const
{
  const auto name = sd(qualifiedName);
  if (auto itr = seenClasses_.find(name); itr != seenClasses_.end())
  {
    return describeType(*itr->second);
  }
  if (runtime_)
  {
    if (const auto* reg = runtime_->getImportedTypes())
    {
      if (auto t = reg->get(name))
      {
        return describeType(*t.value());
      }
    }
  }
  return {};
}

PackedStringArray SenClient::list_types() const
{
  PackedStringArray out;
  for (const auto& [name, cls]: seenClasses_)
  {
    out.push_back(gd(name));
  }
  if (runtime_)
  {
    if (const auto* reg = runtime_->getImportedTypes())
    {
      for (const auto& [name, t]: reg->getAll())
      {
        if (seenClasses_.count(name) == 0)
        {
          out.push_back(gd(name));
        }
      }
    }
  }
  return out;
}

Ref<SenCall> SenClient::failedCall(const String& method, const String& error)
{
  Ref<SenCall> call;
  call.instantiate();
  call->set_method_name(method);
  UtilityFunctions::push_warning("Sen call '", method, "' failed: ", error);
  // complete on the next frame so that `await call.completed` works
  call->call_deferred("_finish", false, Variant(), error);
  return call;
}

Ref<SenCall> SenClient::submitInvoke(SenObject* obj, std::string member, bool isSetter, sen::VarList args,
                                     const sen::Type* returnType)
{
  if (!runtime_)
  {
    return failedCall(gd(member), "Sen kernel is not running");
  }
  Ref<SenCall> call;
  call.instantiate();
  const int64_t id = nextCallId_++;
  call->set_id(id);
  call->set_method_name(gd(member));

  PendingCall pending;
  pending.call = call;
  pending.returnType = returnType;
  pending.keepAlive = std::make_unique<sen::ConstTypeHandle<sen::ClassType>>(obj->getClassHandle());
  pendingCalls_.emplace(id, std::move(pending));

  runtime_->post(CmdInvoke {id, static_cast<uint32_t>(obj->get_id()), std::move(member), isSetter, std::move(args)});
  return call;
}

// -------------------------------------------------------------------------------------------------
// Notifications
// -------------------------------------------------------------------------------------------------

void SenClient::poll()
{
  if (!runtime_)
  {
    return;
  }
  auto notifications = runtime_->takeNotifications();
  for (auto& n: notifications)
  {
    std::visit([this](auto& x) { handle(x); }, n);
  }
}

void SenClient::handle(NtfObjectAdded& n)
{
  auto* sub = subscriptions_.getptr(n.subId);
  if (sub == nullptr || (*sub)->contains(n.objectId))
  {
    return;  // closed meanwhile, or duplicate
  }
  seenClasses_.try_emplace(std::string(n.cls->getQualifiedName()), n.cls);

  auto* entry = objects_.getptr(n.objectId);
  if (entry == nullptr)
  {
    ObjEntry e;
    e.object.instantiate();
    e.object->init(this, n);
    objects_[n.objectId] = e;
    entry = objects_.getptr(n.objectId);
  }
  else
  {
    entry->object->updateSnapshot(n.properties);
  }
  entry->refs++;
  Ref<SenObject> obj = entry->object;
  (*sub)->added(obj);
  emit_signal("object_added", obj);
}

void SenClient::handle(NtfObjectRemoved& n)
{
  auto* sub = subscriptions_.getptr(n.subId);
  if (sub == nullptr || !(*sub)->contains(n.objectId))
  {
    return;
  }
  Ref<SenSubscription> subRef = *sub;
  subRef->removed(n.objectId);

  auto* entry = objects_.getptr(n.objectId);
  if (entry == nullptr)
  {
    return;
  }
  if (--entry->refs <= 0)
  {
    Ref<SenObject> obj = entry->object;
    objects_.erase(n.objectId);
    obj->invalidate();
    emit_signal("object_removed", obj);
  }
}

void SenClient::handle(NtfPropertyChanged& n)
{
  if (auto* entry = objects_.getptr(n.objectId))
  {
    Ref<SenObject> obj = entry->object;
    obj->applyPropertyChange(n);
  }
}

void SenClient::handle(NtfEvent& n)
{
  if (auto* entry = objects_.getptr(n.objectId))
  {
    Ref<SenObject> obj = entry->object;
    obj->applyEvent(n);
  }
}

void SenClient::handle(NtfCallDone& n)
{
  auto itr = pendingCalls_.find(n.callId);
  if (itr == pendingCalls_.end())
  {
    return;
  }
  auto pending = std::move(itr->second);
  pendingCalls_.erase(itr);
  if (!n.ok)
  {
    UtilityFunctions::push_warning("Sen call '", pending.call->get_method_name(), "' failed: ", gd(n.error));
  }
  pending.call->finish(n.ok, n.ok ? toVariant(n.result, pending.returnType) : Variant(), gd(n.error));
}

void SenClient::handle(NtfSubscriptionError& n)
{
  if (auto* sub = subscriptions_.getptr(n.subId))
  {
    Ref<SenSubscription> s = *sub;
    subscriptions_.erase(n.subId);
    UtilityFunctions::push_error("Sen subscription '", s->get_query(), "' failed: ", gd(n.error));
    s->failed(gd(n.error));
  }
}

void SenClient::handle(NtfLog& n)
{
  const String msg = "[sen] " + gd(n.message);
  if (n.level >= 2)
  {
    UtilityFunctions::push_error(msg);
  }
  else if (n.level == 1)
  {
    UtilityFunctions::push_warning(msg);
  }
  else
  {
    UtilityFunctions::print_verbose(msg);
  }
  emit_signal("log", n.level, msg);
}

// -------------------------------------------------------------------------------------------------
// Bindings
// -------------------------------------------------------------------------------------------------

void SenClient::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("set_config_path", "path"), &SenClient::set_config_path);
  ClassDB::bind_method(D_METHOD("get_config_path"), &SenClient::get_config_path);
  ClassDB::bind_method(D_METHOD("set_network_enabled", "enabled"), &SenClient::set_network_enabled);
  ClassDB::bind_method(D_METHOD("is_network_enabled"), &SenClient::is_network_enabled);
  ClassDB::bind_method(D_METHOD("set_frequency_hz", "hz"), &SenClient::set_frequency_hz);
  ClassDB::bind_method(D_METHOD("get_frequency_hz"), &SenClient::get_frequency_hz);
  ClassDB::bind_method(D_METHOD("set_imports", "packages"), &SenClient::set_imports);
  ClassDB::bind_method(D_METHOD("get_imports"), &SenClient::get_imports);
  ClassDB::bind_method(D_METHOD("set_auto_start", "enabled"), &SenClient::set_auto_start);
  ClassDB::bind_method(D_METHOD("get_auto_start"), &SenClient::get_auto_start);
  ClassDB::bind_method(D_METHOD("set_library_paths", "paths"), &SenClient::set_library_paths);
  ClassDB::bind_method(D_METHOD("get_library_paths"), &SenClient::get_library_paths);
  ClassDB::bind_method(D_METHOD("set_run_in_editor", "enabled"), &SenClient::set_run_in_editor);
  ClassDB::bind_method(D_METHOD("get_run_in_editor"), &SenClient::get_run_in_editor);

  ClassDB::bind_method(D_METHOD("start"), &SenClient::start);
  ClassDB::bind_method(D_METHOD("stop"), &SenClient::stop);
  ClassDB::bind_method(D_METHOD("is_running"), &SenClient::is_running);
  ClassDB::bind_method(D_METHOD("open", "query"), &SenClient::open);
  ClassDB::bind_method(D_METHOD("get_object", "id"), &SenClient::get_object);
  ClassDB::bind_method(D_METHOD("get_objects"), &SenClient::get_objects);
  ClassDB::bind_method(D_METHOD("get_type", "qualified_name"), &SenClient::get_type);
  ClassDB::bind_method(D_METHOD("list_types"), &SenClient::list_types);
  ClassDB::bind_method(D_METHOD("poll"), &SenClient::poll);

  ADD_PROPERTY(PropertyInfo(Variant::STRING, "config_path", PROPERTY_HINT_FILE, "*.yaml"), "set_config_path",
               "get_config_path");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "network_enabled"), "set_network_enabled", "is_network_enabled");
  ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frequency_hz"), "set_frequency_hz", "get_frequency_hz");
  ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "imports"), "set_imports", "get_imports");
  ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "library_paths"), "set_library_paths",
               "get_library_paths");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "auto_start"), "set_auto_start", "get_auto_start");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "run_in_editor"), "set_run_in_editor", "get_run_in_editor");

  ADD_SIGNAL(MethodInfo("started"));
  ADD_SIGNAL(MethodInfo("stopped"));
  ADD_SIGNAL(MethodInfo("error", PropertyInfo(Variant::STRING, "message")));
  ADD_SIGNAL(MethodInfo("log", PropertyInfo(Variant::INT, "level"), PropertyInfo(Variant::STRING, "message")));
  ADD_SIGNAL(MethodInfo("object_added", PropertyInfo(Variant::OBJECT, "object", PROPERTY_HINT_RESOURCE_TYPE, "SenObject")));
  ADD_SIGNAL(MethodInfo("object_removed", PropertyInfo(Variant::OBJECT, "object", PROPERTY_HINT_RESOURCE_TYPE, "SenObject")));
}

}  // namespace godot_sen

#include "api/sen_object.h"

#include "api/sen_call.h"
#include "api/sen_client.h"
#include "convert/var_convert.h"

#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace godot_sen
{

namespace
{
String gd(std::string_view s) { return String::utf8(s.data(), static_cast<int>(s.size())); }
std::string sd(const String& s)
{
  auto cs = s.utf8();
  return std::string(cs.get_data(), static_cast<size_t>(cs.length()));
}

Dictionary describeCallable(const sen::Callable& c)
{
  Dictionary d;
  d["name"] = gd(c.getName());
  d["description"] = gd(c.getDescription());
  Array args;
  for (const auto& a: c.getArgs())
  {
    Dictionary ad;
    ad["name"] = gd(a.name);
    ad["description"] = gd(a.description);
    ad["type"] = describeType(*a.type, false);
    args.push_back(ad);
  }
  d["args"] = args;
  return d;
}
}  // namespace

void SenObject::init(SenClient* client, const NtfObjectAdded& added)
{
  client_ = ObjectID(client->get_instance_id());
  id_ = added.objectId;
  name_ = gd(added.name);
  localName_ = gd(added.localName);
  cls_ = std::make_unique<sen::ConstTypeHandle<sen::ClassType>>(added.cls);
  className_ = gd(added.cls->getQualifiedName());
  valid_ = true;
  updateSnapshot(added.properties);
}

void SenObject::updateSnapshot(const sen::VarMap& props)
{
  const auto& cls = *cls_;
  for (const auto& [name, value]: props)
  {
    const auto* prop = cls->searchPropertyByName(name);
    props_[StringName(gd(name))] = toVariant(value, prop ? prop->getType().type() : nullptr);
  }
}

void SenObject::applyPropertyChange(const NtfPropertyChanged& change)
{
  const StringName key(gd(change.property));
  times_[key] = Times {change.commitNs, change.arrivalUs};
  if (auto* held = deferred_.getptr(key))
  {
    held->value = change.value;
    held->fresh = true;
    return;
  }
  const auto* prop = (*cls_)->searchPropertyByName(change.property);
  Variant value = toVariant(change.value, prop ? prop->getType().type() : nullptr);
  props_[key] = value;
  emit_signal("property_changed", key, value);
}

void SenObject::defer_property(const StringName& name)
{
  if (!deferred_.has(name))
  {
    deferred_[name] = Deferred {};
  }
}

void SenObject::resolve(const StringName& name) const
{
  auto* held = deferred_.getptr(name);
  if (held == nullptr || !held->fresh)
  {
    return;
  }
  held->fresh = false;
  const auto* prop = (*cls_)->searchPropertyByName(std::string(String(name).utf8().get_data()));
  props_[name] = toVariant(held->value, prop ? prop->getType().type() : nullptr);
}

Dictionary SenObject::get_properties() const
{
  for (const auto& kv: deferred_)
  {
    resolve(kv.key);
  }
  return props_.duplicate();
}

double SenObject::get_property_age(const StringName& name) const
{
  const auto* t = times_.getptr(name);
  return t == nullptr ? -1.0 : static_cast<double>(steadyMicros() - t->arrivalUs) * 1e-6;
}

double SenObject::get_property_commit_time(const StringName& name) const
{
  const auto* t = times_.getptr(name);
  return t == nullptr ? 0.0 : static_cast<double>(t->commitNs) * 1e-9;
}

void SenObject::applyEvent(const NtfEvent& ev)
{
  const auto* event = (*cls_)->searchEventByName(ev.event);
  Array args;
  for (size_t i = 0; i < ev.args.size(); ++i)
  {
    const sen::Type* t = nullptr;
    if (event != nullptr && i < event->getArgs().size())
    {
      t = event->getArgs()[i].type.type();
    }
    args.push_back(toVariant(ev.args[i], t));
  }
  emit_signal("event_received", StringName(gd(ev.event)), args);
}

void SenObject::invalidate()
{
  if (valid_)
  {
    valid_ = false;
    emit_signal("removed");
  }
}

bool SenObject::is_a(const String& qualifiedClassName) const
{
  return cls_ && (*cls_)->isSameOrInheritsFrom(sd(qualifiedClassName));
}

int64_t SenObject::get_class_hash(const String& qualifiedClassName) const
{
  if (!cls_)
  {
    return 0;
  }
  const auto wanted = sd(qualifiedClassName);
  std::vector<const sen::ClassType*> queue {cls_->type()};
  for (size_t i = 0; i < queue.size(); ++i)
  {
    if (wanted.empty() || queue[i]->getQualifiedName() == wanted)
    {
      return static_cast<int64_t>(queue[i]->getHash().get());
    }
    for (const auto& p: queue[i]->getParents())
    {
      queue.push_back(p.type());
    }
  }
  return 0;
}

PackedStringArray SenObject::get_class_lineage() const
{
  PackedStringArray out;
  if (!cls_)
  {
    return out;
  }
  std::vector<const sen::ClassType*> queue {cls_->type()};
  for (size_t i = 0; i < queue.size(); ++i)
  {
    const String n = gd(queue[i]->getQualifiedName());
    if (!out.has(n))
    {
      out.push_back(n);
    }
    for (const auto& p: queue[i]->getParents())
    {
      queue.push_back(p.type());
    }
  }
  return out;
}

Variant SenObject::get_property(const StringName& name) const
{
  if (!props_.has(name))
  {
    UtilityFunctions::push_error("SenObject '", name_, "' has no property '", name, "'");
    return {};
  }
  resolve(name);
  return props_[name];
}

PackedStringArray SenObject::get_property_names() const
{
  PackedStringArray out;
  if (cls_)
  {
    for (const auto& p: (*cls_)->getProperties(sen::ClassType::SearchMode::includeParents))
    {
      out.push_back(gd(p->getName()));
    }
  }
  return out;
}

PackedStringArray SenObject::get_method_names() const
{
  PackedStringArray out;
  if (cls_)
  {
    for (const auto& m: (*cls_)->getMethods(sen::ClassType::SearchMode::includeParents))
    {
      out.push_back(gd(m->getName()));
    }
  }
  return out;
}

PackedStringArray SenObject::get_event_names() const
{
  PackedStringArray out;
  if (cls_)
  {
    for (const auto& e: (*cls_)->getEvents(sen::ClassType::SearchMode::includeParents))
    {
      out.push_back(gd(e->getName()));
    }
  }
  return out;
}

Ref<SenCall> SenObject::set_property(const StringName& name, const Variant& value)
{
  auto* client = Object::cast_to<SenClient>(ObjectDB::get_instance(client_));
  const sen::Property* prop = cls_ ? (*cls_)->searchPropertyByName(sd(String(name))) : nullptr;
  if (prop == nullptr)
  {
    return SenClient::failedCall(String(name), "no property named '" + String(name) + "' in " + className_);
  }
  if (prop->getCategory() != sen::PropertyCategory::dynamicRW)
  {
    return SenClient::failedCall(String(name), "property '" + String(name) + "' is not writable");
  }
  sen::VarList args;
  try
  {
    args.push_back(fromVariant(value, *prop->getType()));
  }
  catch (const std::exception& e)
  {
    return SenClient::failedCall(String(name), "cannot convert value for '" + String(name) + "': " + gd(e.what()));
  }
  if (client == nullptr || !valid_)
  {
    return SenClient::failedCall(String(name), "object is not valid");
  }
  return client->submitInvoke(this, sd(String(name)), true, std::move(args), nullptr);
}

Ref<SenCall> SenObject::call_method(const StringName& name, const Array& args)
{
  auto* client = Object::cast_to<SenClient>(ObjectDB::get_instance(client_));
  const sen::Method* method = cls_ ? (*cls_)->searchMethodByName(sd(String(name))) : nullptr;
  if (method == nullptr)
  {
    return SenClient::failedCall(String(name), "no method named '" + String(name) + "' in " + className_);
  }
  const auto metaArgs = method->getArgs();
  if (static_cast<size_t>(args.size()) != metaArgs.size())
  {
    return SenClient::failedCall(String(name),
                                 vformat("method '%s' expects %d arguments, got %d", String(name),
                                         static_cast<int64_t>(metaArgs.size()), args.size()));
  }
  sen::VarList varArgs;
  varArgs.reserve(metaArgs.size());
  for (size_t i = 0; i < metaArgs.size(); ++i)
  {
    try
    {
      varArgs.push_back(fromVariant(args[static_cast<int64_t>(i)], *metaArgs[i].type));
    }
    catch (const std::exception& e)
    {
      return SenClient::failedCall(String(name),
                                   "argument '" + gd(metaArgs[i].name) + "' of '" + String(name) + "': " + gd(e.what()));
    }
  }
  if (client == nullptr || !valid_)
  {
    return SenClient::failedCall(String(name), "object is not valid");
  }
  return client->submitInvoke(this, sd(String(name)), false, std::move(varArgs), method->getReturnType().type());
}

Dictionary SenObject::describe() const
{
  Dictionary d;
  d["name"] = name_;
  d["class"] = className_;
  if (!cls_)
  {
    return d;
  }
  const auto& cls = *cls_;
  d["description"] = gd(cls->getDescription());

  Array parents;
  for (const auto& p: cls->getParents())
  {
    parents.push_back(gd(p->getQualifiedName()));
  }
  d["parents"] = parents;

  Array props;
  for (const auto& p: cls->getProperties(sen::ClassType::SearchMode::includeParents))
  {
    Dictionary pd;
    pd["name"] = gd(p->getName());
    pd["description"] = gd(p->getDescription());
    pd["type"] = describeType(*p->getType(), false);
    pd["writable"] = p->getCategory() == sen::PropertyCategory::dynamicRW;
    pd["static"] = p->getCategory() == sen::PropertyCategory::staticRO ||
                   p->getCategory() == sen::PropertyCategory::staticRW;
    props.push_back(pd);
  }
  d["properties"] = props;

  Array methods;
  for (const auto& m: cls->getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (!std::holds_alternative<sen::NonPropertyRelated>(m->getPropertyRelation()))
    {
      continue;  // getters/setters are exposed through properties
    }
    Dictionary md = describeCallable(*m);
    md["return_type"] = describeType(*m->getReturnType(), false);
    methods.push_back(md);
  }
  d["methods"] = methods;

  Array events;
  for (const auto& e: cls->getEvents(sen::ClassType::SearchMode::includeParents))
  {
    events.push_back(describeCallable(*e));
  }
  d["events"] = events;
  return d;
}

String SenObject::_to_string() const { return "<SenObject " + className_ + " '" + name_ + "'>"; }

bool SenObject::_get(const StringName& name, Variant& ret) const
{
  if (props_.has(name))
  {
    resolve(name);
    ret = props_[name];
    return true;
  }
  return false;
}

bool SenObject::_set(const StringName& name, const Variant& value)
{
  if (props_.has(name))
  {
    set_property(name, value);
    return true;
  }
  return false;
}

void SenObject::_get_property_list(List<PropertyInfo>* list) const
{
  Array keys = props_.keys();
  for (int64_t i = 0; i < keys.size(); ++i)
  {
    list->push_back(PropertyInfo(props_[keys[i]].get_type(), keys[i], PROPERTY_HINT_NONE, "",
                                 PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_READ_ONLY));
  }
}

void SenObject::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("get_id"), &SenObject::get_id);
  ClassDB::bind_method(D_METHOD("get_name"), &SenObject::get_name);
  ClassDB::bind_method(D_METHOD("get_local_name"), &SenObject::get_local_name);
  ClassDB::bind_method(D_METHOD("get_sen_class"), &SenObject::get_sen_class);
  ClassDB::bind_method(D_METHOD("is_valid"), &SenObject::is_valid);
  ClassDB::bind_method(D_METHOD("is_a", "qualified_class_name"), &SenObject::is_a);
  ClassDB::bind_method(D_METHOD("get_class_lineage"), &SenObject::get_class_lineage);
  ClassDB::bind_method(D_METHOD("get_class_hash", "qualified_class"), &SenObject::get_class_hash, DEFVAL(String()));
  ClassDB::bind_method(D_METHOD("get_property", "name"), &SenObject::get_property);
  ClassDB::bind_method(D_METHOD("get_properties"), &SenObject::get_properties);
  ClassDB::bind_method(D_METHOD("has_property", "name"), &SenObject::has_property);
  ClassDB::bind_method(D_METHOD("get_property_names"), &SenObject::get_property_names);
  ClassDB::bind_method(D_METHOD("get_method_names"), &SenObject::get_method_names);
  ClassDB::bind_method(D_METHOD("get_event_names"), &SenObject::get_event_names);
  ClassDB::bind_method(D_METHOD("set_property", "name", "value"), &SenObject::set_property);
  ClassDB::bind_method(D_METHOD("call_method", "name", "args"), &SenObject::call_method, DEFVAL(Array()));
  ClassDB::bind_method(D_METHOD("describe"), &SenObject::describe);
  ClassDB::bind_method(D_METHOD("defer_property", "name"), &SenObject::defer_property);
  ClassDB::bind_method(D_METHOD("get_property_age", "name"), &SenObject::get_property_age);
  ClassDB::bind_method(D_METHOD("get_property_commit_time", "name"), &SenObject::get_property_commit_time);

  ADD_PROPERTY(PropertyInfo(Variant::INT, "id"), "", "get_id");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "name"), "", "get_name");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "local_name"), "", "get_local_name");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "sen_class"), "", "get_sen_class");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "valid"), "", "is_valid");

  ADD_SIGNAL(MethodInfo("property_changed",
                        PropertyInfo(Variant::STRING_NAME, "name"),
                        PropertyInfo(Variant::NIL, "value", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NIL_IS_VARIANT)));
  ADD_SIGNAL(MethodInfo("event_received", PropertyInfo(Variant::STRING_NAME, "name"),
                        PropertyInfo(Variant::ARRAY, "args")));
  ADD_SIGNAL(MethodInfo("removed"));
}

}  // namespace godot_sen

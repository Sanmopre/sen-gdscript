#include "api/sen_subscription.h"

#include "api/sen_client.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>

using namespace godot;

namespace godot_sen
{

void SenSubscription::setup(ObjectID client, int64_t id, const String& query)
{
  client_ = client;
  id_ = id;
  query_ = query;
}

Array SenSubscription::get_objects() const
{
  Array out;
  for (const auto& key: order_)
  {
    if (auto* obj = objects_.getptr(key))
    {
      out.push_back(*obj);
    }
  }
  return out;
}

Ref<SenObject> SenSubscription::find_by_name(const String& name) const
{
  for (const auto& kv: objects_)
  {
    if (kv.value->get_name() == name || kv.value->get_local_name() == name)
    {
      return kv.value;
    }
  }
  return {};
}

Array SenSubscription::find_by_class(const String& qualifiedClassName) const
{
  Array out;
  for (const auto& key: order_)
  {
    if (auto* obj = objects_.getptr(key); obj && (*obj)->is_a(qualifiedClassName))
    {
      out.push_back(*obj);
    }
  }
  return out;
}

void SenSubscription::close()
{
  if (!open_)
  {
    return;
  }
  if (auto* client = Object::cast_to<SenClient>(ObjectDB::get_instance(client_)))
  {
    client->closeSubscription(this);
  }
  open_ = false;
}

void SenSubscription::added(const Ref<SenObject>& obj)
{
  const auto key = static_cast<uint32_t>(obj->get_id());
  if (!objects_.has(key))
  {
    order_.push_back(key);
  }
  objects_[key] = obj;
  emit_signal("object_added", obj);
}

Ref<SenObject> SenSubscription::removed(uint32_t objectId)
{
  auto* found = objects_.getptr(objectId);
  if (found == nullptr)
  {
    return {};
  }
  Ref<SenObject> obj = *found;
  objects_.erase(objectId);
  order_.erase(objectId);
  emit_signal("object_removed", obj);
  return obj;
}

void SenSubscription::failed(const String& error)
{
  open_ = false;
  emit_signal("error", error);
}

void SenSubscription::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("get_id"), &SenSubscription::get_id);
  ClassDB::bind_method(D_METHOD("get_query"), &SenSubscription::get_query);
  ClassDB::bind_method(D_METHOD("get_objects"), &SenSubscription::get_objects);
  ClassDB::bind_method(D_METHOD("find_by_name", "name"), &SenSubscription::find_by_name);
  ClassDB::bind_method(D_METHOD("find_by_class", "qualified_class_name"), &SenSubscription::find_by_class);
  ClassDB::bind_method(D_METHOD("size"), &SenSubscription::size);
  ClassDB::bind_method(D_METHOD("is_open"), &SenSubscription::is_open);
  ClassDB::bind_method(D_METHOD("close"), &SenSubscription::close);

  ADD_PROPERTY(PropertyInfo(Variant::STRING, "query"), "", "get_query");
  ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "objects"), "", "get_objects");

  ADD_SIGNAL(MethodInfo("object_added", PropertyInfo(Variant::OBJECT, "object", PROPERTY_HINT_RESOURCE_TYPE, "SenObject")));
  ADD_SIGNAL(MethodInfo("object_removed", PropertyInfo(Variant::OBJECT, "object", PROPERTY_HINT_RESOURCE_TYPE, "SenObject")));
  ADD_SIGNAL(MethodInfo("error", PropertyInfo(Variant::STRING, "message")));
}

}  // namespace godot_sen

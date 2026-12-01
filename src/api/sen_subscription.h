#pragma once

#include "api/sen_object.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/array.hpp>

namespace godot_sen
{

/// A live set of Sen objects matching a query ("SELECT * FROM session.bus [WHERE ...]").
class SenSubscription: public godot::RefCounted
{
  GDCLASS(SenSubscription, godot::RefCounted)

public:
  int64_t get_id() const { return id_; }
  godot::String get_query() const { return query_; }
  godot::Array get_objects() const;
  godot::Ref<SenObject> find_by_name(const godot::String& name) const;
  godot::Array find_by_class(const godot::String& qualifiedClassName) const;
  int64_t size() const { return static_cast<int64_t>(objects_.size()); }
  bool is_open() const { return open_; }
  void close();

  // internal
  void setup(godot::ObjectID client, int64_t id, const godot::String& query);
  void added(const godot::Ref<SenObject>& obj);
  godot::Ref<SenObject> removed(uint32_t objectId);
  void failed(const godot::String& error);
  void markClosed() { open_ = false; }
  [[nodiscard]] bool contains(uint32_t objectId) const { return objects_.has(objectId); }

protected:
  static void _bind_methods();

private:
  godot::ObjectID client_;
  int64_t id_ = 0;
  godot::String query_;
  bool open_ = true;
  godot::HashMap<uint32_t, godot::Ref<SenObject>> objects_;
  godot::Vector<uint32_t> order_;
};

}  // namespace godot_sen

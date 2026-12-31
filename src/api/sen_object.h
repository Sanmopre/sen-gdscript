#pragma once

#include "runtime/messages.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace godot_sen
{

class SenClient;
class SenCall;

/// A Sen object (local or remote) as seen from Godot. Values are a snapshot updated every frame.
class SenObject: public godot::RefCounted
{
  GDCLASS(SenObject, godot::RefCounted)

public:
  // --- GDScript API
  int64_t get_id() const { return id_; }
  godot::String get_name() const { return name_; }
  godot::String get_local_name() const { return localName_; }
  godot::String get_sen_class() const { return className_; }
  bool is_valid() const { return valid_; }
  bool is_a(const godot::String& qualifiedClassName) const;
  godot::PackedStringArray get_class_lineage() const;
  int64_t get_class_hash(const godot::String& qualifiedClassName = godot::String()) const;

  godot::Variant get_property(const godot::StringName& name) const;
  godot::Dictionary get_properties() const;
  bool has_property(const godot::StringName& name) const { return props_.has(name); }
  godot::PackedStringArray get_property_names() const;
  godot::PackedStringArray get_method_names() const;
  godot::PackedStringArray get_event_names() const;

  godot::Ref<SenCall> set_property(const godot::StringName& name, const godot::Variant& value);
  godot::Ref<SenCall> call_method(const godot::StringName& name, const godot::Array& args);
  godot::Dictionary describe() const;
  /// A property that changes often and is read seldom: its changes are kept as Sen sent them, turned into a Godot value
  /// only when asked for, and `property_changed` is not emitted for it. For values that native code takes itself
  /// (SenEntityStates: `spatial`).
  void defer_property(const godot::StringName& name);
  /// Seconds since this process saw the last change of a property (-1: none yet), and the time its owner committed it,
  /// on the owner's clock (seconds; 0: not known).
  double get_property_age(const godot::StringName& name) const;
  double get_property_commit_time(const godot::StringName& name) const;

  godot::String _to_string() const;

  // --- internal
  void init(SenClient* client, const NtfObjectAdded& added);
  void updateSnapshot(const sen::VarMap& props);
  void applyPropertyChange(const NtfPropertyChanged& change);
  void applyEvent(const NtfEvent& ev);
  void invalidate();
  [[nodiscard]] const sen::ConstTypeHandle<sen::ClassType>& getClassHandle() const { return *cls_; }

protected:
  static void _bind_methods();
  bool _get(const godot::StringName& name, godot::Variant& ret) const;
  bool _set(const godot::StringName& name, const godot::Variant& value);
  void _get_property_list(godot::List<godot::PropertyInfo>* list) const;

private:
  int64_t id_ = 0;
  godot::String name_;
  godot::String localName_;
  godot::String className_;
  bool valid_ = false;
  mutable godot::Dictionary props_;
  struct Deferred
  {
    sen::Var value;
    bool fresh = false;
  };
  mutable godot::HashMap<godot::StringName, Deferred> deferred_;
  struct Times
  {
    int64_t commitNs = 0;
    int64_t arrivalUs = 0;
  };
  godot::HashMap<godot::StringName, Times> times_;
  void resolve(const godot::StringName& name) const;
  std::unique_ptr<sen::ConstTypeHandle<sen::ClassType>> cls_;
  godot::ObjectID client_;
};

}  // namespace godot_sen

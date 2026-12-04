// Objects implemented in GDScript and published on a Sen bus.
//
//   var calc := SenLocalObject.create("calculators.Calculator", "gdCalc")
//   calc.set_property("current", 0.0)
//   calc.implement("add", func(req: SenMethodRequest): req.reply(req.args[0] + req.args[1]))
//   Sen.publish("my.tutorial", calc, {"model": "godot"})
//   calc.emit_event("divisionByZero", [])
//
//   var probe := SenLocalObject.create("pubtest.Probe", "")
//   probe.load_yaml("res://objects/probe.yaml")   # name, bus and property values, parsed by Sen
#pragma once

#include "runtime/messages.h"

#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace godot_sen
{

class SenClient;
class SenLocalObject;

/// A call to a published object (or a write to one of its checked properties) waiting for an answer.
/// Answer with reply()/fail(). A handler that returns without answering replies with its return value, unless it
/// called defer() or is a coroutine that awaited (then it must answer later).
class SenMethodRequest: public godot::RefCounted
{
  GDCLASS(SenMethodRequest, godot::RefCounted)

public:
  ~SenMethodRequest() override;

  godot::String get_method() const { return method_; }
  godot::Array get_args() const { return args_; }
  godot::Ref<SenLocalObject> get_object() const;
  bool is_property_check() const { return isCheck_; }
  bool is_done() const { return done_; }
  bool is_deferred() const { return deferred_; }

  void reply(const godot::Variant& value = godot::Variant());
  void fail(const godot::String& message);
  void defer() { deferred_ = true; }

  // --- internal
  void setup(SenClient* client, SenLocalObject* object, const NtfMethodCall& call, godot::Array args,
             const sen::Type* returnType);

protected:
  static void _bind_methods();

private:
  void send(bool ok, sen::Var result, const std::string& error);

  godot::ObjectID client_;
  godot::Ref<godot::RefCounted> object_;  // the SenLocalObject
  int64_t callId_ = 0;
  godot::String method_;
  godot::Array args_;
  bool isCheck_ = false;
  bool done_ = false;
  bool deferred_ = false;
  const sen::Type* returnType_ = nullptr;  // kept alive by the object's class handle
};

class SenLocalObject: public godot::RefCounted
{
  GDCLASS(SenLocalObject, godot::RefCounted)

public:
  SenLocalObject();
  ~SenLocalObject() override;

  static godot::Ref<SenLocalObject> create(const godot::String& senClass, const godot::String& name);

  // --- GDScript API
  godot::String get_sen_class() const { return className_; }
  void set_sen_class(const godot::String& c);
  godot::String get_name() const { return name_; }
  void set_name(const godot::String& n);
  int64_t get_id() const { return objectId_; }
  godot::String get_bus() const { return bus_; }
  bool is_published() const { return state_ == State::published; }

  bool set_property(const godot::StringName& name, const godot::Variant& value);
  godot::Variant get_property(const godot::StringName& name) const;
  godot::Dictionary get_properties() const { return props_.duplicate(); }
  bool emit_event(const godot::StringName& name, const godot::Array& args = {}, bool now = false);
  void implement(const godot::StringName& method, const godot::Callable& handler);
  void set_validator(const godot::StringName& property, const godot::Callable& validator);
  void unpublish();
  /// Fills the object from a YAML file, parsed by Sen's YAML loader (the one kernel configs use, includes resolved).
  /// Keys are property names (static ones included), plus the optional "name" (used if the object has none yet),
  /// "class" (must be the object's class) and "bus" (see get_yaml_bus). A file with an "objects" list, as in a Sen
  /// kernel config, gives the entry whose name (or else class) matches. Values are converted to the property types
  /// with Sen's adaptVariant: enumerators by name, structs as maps, sequences as lists, ...
  godot::Error load_yaml(const godot::String& path);
  /// The "bus" the last load_yaml gave ("" if none).
  godot::String get_yaml_bus() const { return yamlBus_; }
  /// The YAML file as Sen reads it (includes resolved), as plain Godot values.
  static godot::Variant read_yaml(const godot::String& path);
  godot::Dictionary describe() const;
  godot::PackedStringArray get_class_lineage() const;
  godot::String _to_string() const;

  // --- internal (SenClient)
  [[nodiscard]] int64_t getLocalKey() const { return localKey_; }
  [[nodiscard]] godot::String prepareForPublish(SenClient* client, sen::ConstTypeHandle<sen::ClassType> cls,
                                                const godot::String& bus, const godot::Dictionary& values,
                                                sen::VarMap& out);
  void onPublished(uint32_t objectId);
  void onPublishFailed(const godot::String& error);
  void onUnpublished();
  void onMethodCall(const NtfMethodCall& call);
  void onRemoteSet(const NtfRemoteSet& set);
  void onError(const godot::String& error);
  [[nodiscard]] std::vector<std::pair<std::string, sen::Var>> takePending() { return std::move(pending_); }
  [[nodiscard]] bool hasPending() const { return !pending_.empty(); }
  [[nodiscard]] const sen::ClassType* getClassType() const { return cls_ ? cls_->type() : nullptr; }

protected:
  static void _bind_methods();
  bool _get(const godot::StringName& name, godot::Variant& ret) const;
  bool _set(const godot::StringName& name, const godot::Variant& value);
  void _get_property_list(godot::List<godot::PropertyInfo>* list) const;

private:
  enum class State
  {
    idle,
    publishing,
    published
  };

  [[nodiscard]] SenClient* client() const;
  [[nodiscard]] const sen::Property* findProperty(const godot::StringName& name) const;
  void resolveClass();  // looks the class up in the running kernel (before publishing)

  int64_t localKey_;
  godot::String className_;
  godot::String name_;
  godot::String bus_;
  godot::String yamlBus_;
  State state_ = State::idle;
  uint32_t objectId_ = 0;
  godot::Dictionary props_;       // last value set from GDScript or remotely
  godot::Dictionary handlers_;    // method -> Callable(SenMethodRequest)
  godot::Dictionary validators_;  // checked property -> Callable(value) -> bool | String
  std::unique_ptr<sen::ConstTypeHandle<sen::ClassType>> cls_;
  godot::ObjectID client_;
  std::vector<std::pair<std::string, sen::Var>> pending_;  // set since the last flush
};

}  // namespace godot_sen

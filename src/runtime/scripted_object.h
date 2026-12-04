// A Sen object whose class is only known at runtime (a ClassType loaded from STL/FOM or imported) and whose
// behaviour lives in GDScript. It plays the role of the generated `<Class>Base` C++ code: it keeps the property
// buffers, commits them, writes them to the network, emits events and receives method calls. Method calls (and
// writes to checked properties) are parked and handed to the bridge, which asks GDScript and answers later.
//
// Every access happens on the bridge component's thread, which is also the thread the object is registered on.
#pragma once

#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/var.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/obj/detail/gen.h"
#include "sen/core/obj/detail/native_object_proxy.h"
#include "sen/core/obj/detail/property_flags.h"
#include "sen/core/obj/native_object.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace godot_sen
{

/// A call (or a checked property write) waiting for GDScript to answer.
struct ParkedCall
{
  enum class Kind
  {
    method,
    checkedSet
  };
  Kind kind = Kind::method;
  const sen::Method* method = nullptr;      // kind == method
  const sen::Property* property = nullptr;  // kind == checkedSet
  sen::VarList args;                        // method arguments, or the proposed value
  std::variant<sen::StreamCallForwarder, sen::VariantCallForwarder> forwarder;
};

class ScriptedObject final: public sen::NativeObject
{
public:
  SEN_NOCOPY_NOMOVE(ScriptedObject)
  SEN_IMPL_GEN_NATIVE_MEMBERS

public:
  struct Hooks
  {
    std::function<void(ScriptedObject&, ParkedCall&&)> onCall;                        // method / checked write
    std::function<void(ScriptedObject&, const sen::Property*, const sen::Var&)> onRemoteSet;  // accepted write
  };

  /// Throws std::exception with a readable message if the class cannot be instantiated or a value is invalid.
  ScriptedObject(const std::string& name, sen::ConstTypeHandle<sen::ClassType> cls, const sen::VarMap& values,
                 Hooks hooks);
  ~ScriptedObject() override;

  /// The class to publish with: `cls` itself if it was loaded at runtime, otherwise a copy with our proxy makers.
  [[nodiscard]] static sen::ConstTypeHandle<sen::ClassType> publishableClass(
    const sen::ConstTypeHandle<sen::ClassType>& cls);

public:  // implements Object
  [[nodiscard]] sen::ConstTypeHandle<sen::ClassType> getClass() const noexcept override;

public:
  /// Stages a new value (becomes current on the next commit). Throws on an unknown/static property or a bad value.
  void setNext(const std::string& property, sen::Var value);

  /// Emits an event. `now`: local listeners only, immediately (Sen's Emit::now); otherwise on the next commit,
  /// to local listeners and the network (Emit::onCommit).
  void emitEvent(const std::string& event, sen::VarList args, bool now);

  /// Applies a write accepted after a checked-property validation.
  void applyAcceptedSet(const sen::Property* property, const sen::Var& value);

  [[nodiscard]] const sen::PropertyList& getAllProps() const noexcept { return allProps_; }

  /// Commit counter of a property (for the local proxy's change detection).
  [[nodiscard]] uint64_t getPropertyVersion(sen::MemberHash id) const;

  [[nodiscard]] std::shared_lock<std::shared_mutex> readLock() const { return createReaderLock(); }

  /// Adapts `value` to `type` (numbers, enums by name, ...). Throws std::runtime_error.
  static void adapt(const sen::Type& type, sen::Var& value);

private:
  struct PropState
  {
    const sen::Property* prop = nullptr;
    bool isStatic = false;
    std::array<sen::Var, 2> buffer;  // static properties use buffer[0]
    sen::impl::PropertyFlags flags;
    uint64_t version = 0;
  };

  struct PendingEvent
  {
    const sen::Event* event;
    sen::VarList args;
    sen::TimeStamp time;
  };

  PropState* findState(sen::MemberHash id);
  const PropState* findState(sen::MemberHash id) const;
  const sen::Var& current(const PropState& s) const;
  void dispatchEvent(const PendingEvent& ev);
  void writeProp(sen::OutputStream& out, const PropState& s) const;
  void streamOrVariantCall(sen::MemberHash methodId,
                           sen::VarList args,
                           std::variant<sen::StreamCallForwarder, sen::VariantCallForwarder> fwd,
                           sen::InputStream* in);

private:
  sen::ConstTypeHandle<sen::ClassType> cls_;
  sen::PropertyList allProps_;
  std::vector<PropState> props_;
  std::unordered_map<sen::MemberHash, std::size_t> propIndex_;
  bool dirty_ = false;
  std::vector<PendingEvent> pendingEvents_;
  Hooks hooks_;
};

/// The local proxy other components of the same kernel (including the bridge's own subscriptions) see.
class ScriptedObjectProxy final: public sen::impl::NativeObjectProxy
{
public:
  SEN_NOCOPY_NOMOVE(ScriptedObjectProxy)

  ScriptedObjectProxy(ScriptedObject* owner, std::string_view localPrefix);
  ~ScriptedObjectProxy() override;

protected:
  void drainInputsImpl(sen::TimeStamp lastCommitTime) override;
  [[nodiscard]] sen::Var senImplGetPropertyImpl(sen::MemberHash propertyId) const override;
  void senImplWriteAllPropertiesToStream(sen::OutputStream& out) const override;
  void senImplWriteStaticPropertiesToStream(sen::OutputStream& out) const override;
  void senImplWriteDynamicPropertiesToStream(sen::OutputStream& out) const override;
  void senImplRemoveTypedConnection(sen::ConnId id) override;

private:
  ScriptedObject* owner_;
  std::unordered_map<sen::MemberHash, uint64_t> versions_;
};

/// A default value for a Sen type (0, "", empty list, first enumerator, first variant alternative, ...).
[[nodiscard]] sen::Var defaultValue(const sen::Type& type);

}  // namespace godot_sen

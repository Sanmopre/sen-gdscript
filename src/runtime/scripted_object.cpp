// The field getter (FieldGetterVisitor) is adapted from Sen's replayer component (replayed_object.cpp):
//   Sen Infrastructure, released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
#include "runtime/scripted_object.h"

#include "runtime/class_builder.h"

#include "sen/core/base/duration.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/variant_type.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/native_object_impl.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <stdexcept>

namespace godot_sen
{

namespace
{

[[noreturn]] void fail(std::string msg) { throw std::runtime_error(std::move(msg)); }

std::string str(std::string_view s) { return std::string(s); }

// -------------------------------------------------------------------------------------------------
// Default values
// -------------------------------------------------------------------------------------------------

class DefaultValueVisitor: public sen::TypeVisitor
{
public:
  sen::Var result;

  void apply(const sen::Type& t) override { fail("no default value for type " + str(t.getName())); }
  void apply(const sen::NativeType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::VoidType& /*t*/) override { result = {}; }
  void apply(const sen::BoolType& /*t*/) override { result = false; }
  void apply(const sen::NumericType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::IntegralType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::RealType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::UInt8Type& /*t*/) override { result = uint8_t {0}; }
  void apply(const sen::Int16Type& /*t*/) override { result = int16_t {0}; }
  void apply(const sen::UInt16Type& /*t*/) override { result = uint16_t {0}; }
  void apply(const sen::Int32Type& /*t*/) override { result = int32_t {0}; }
  void apply(const sen::UInt32Type& /*t*/) override { result = uint32_t {0}; }
  void apply(const sen::Int64Type& /*t*/) override { result = int64_t {0}; }
  void apply(const sen::UInt64Type& /*t*/) override { result = uint64_t {0}; }
  void apply(const sen::Float32Type& /*t*/) override { result = float32_t {0}; }
  void apply(const sen::Float64Type& /*t*/) override { result = float64_t {0}; }
  void apply(const sen::DurationType& /*t*/) override { result = sen::Duration {}; }
  void apply(const sen::TimestampType& /*t*/) override { result = sen::TimeStamp {}; }
  void apply(const sen::StringType& /*t*/) override { result = std::string {}; }
  void apply(const sen::CustomType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::ClassType& t) override { apply(static_cast<const sen::Type&>(t)); }

  void apply(const sen::EnumType& t) override
  {
    const auto enums = t.getEnums();
    result = enums.empty() ? uint32_t {0} : enums[0].key;
  }

  void apply(const sen::StructType& t) override
  {
    sen::VarMap map;
    addFields(t, map);
    result = std::move(map);
  }

  void apply(const sen::VariantType& t) override
  {
    const auto fields = t.getFields();
    if (fields.empty())
    {
      result = {};
      return;
    }
    result = sen::KeyedVar {fields[0].key, std::make_shared<sen::Var>(defaultValue(*fields[0].type))};
  }

  void apply(const sen::SequenceType& t) override
  {
    sen::VarList list;
    if (t.hasFixedSize() && t.getMaxSize().has_value())
    {
      const auto elem = defaultValue(*t.getElementType());
      list.assign(t.getMaxSize().value(), elem);
    }
    result = std::move(list);
  }

  void apply(const sen::QuantityType& t) override
  {
    t.getElementType()->accept(*this);
    // keep the value inside the declared range
    if (const auto min = t.getMinValue(); min.has_value() && min.value() > 0.0)
    {
      result = min.value();
      std::ignore = sen::impl::adaptVariant(t, result);
    }
  }

  void apply(const sen::AliasType& t) override { t.getAliasedType()->accept(*this); }
  void apply(const sen::OptionalType& /*t*/) override { result = {}; }

private:
  void addFields(const sen::StructType& t, sen::VarMap& map)
  {
    if (auto parent = t.getParent())
    {
      addFields(*parent.value(), map);
    }
    for (const auto& f: t.getFields())
    {
      map[f.name] = defaultValue(*f.type);
    }
  }
};

// -------------------------------------------------------------------------------------------------
// Field getter (Sen queries: SELECT ... WHERE prop.field ...); adapted from the replayer
// -------------------------------------------------------------------------------------------------

class FieldGetterVisitor: public sen::TypeVisitor
{
public:
  FieldGetterVisitor(sen::Var value, sen::Span<uint16_t> fields): value_(std::move(value)), fields_(fields) {}

  [[nodiscard]] sen::impl::FieldValueGetter&& takeResult() { return std::move(result_); }

  void apply(const sen::Type& type) override { fail("cannot extract fields from type " + str(type.getName())); }
  void apply(const sen::NativeType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::VoidType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::NumericType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::IntegralType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::RealType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::CustomType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::ClassType& t) override { apply(static_cast<const sen::Type&>(t)); }
  void apply(const sen::SequenceType& t) override { apply(static_cast<const sen::Type&>(t)); }

  void apply(const sen::EnumType& type) override
  {
    uint32_t key = value_.holds<std::string>() ? type.getEnumFromName(value_.get<std::string>())->key
                                               : value_.getCopyAs<uint32_t>();
    result_.getterFunc = [key]() { return key; };
  }
  void apply(const sen::BoolType& /*t*/) override { result_.getterFunc = [v = value_.get<bool>()]() { return v; }; }
  void apply(const sen::UInt8Type& /*t*/) override { set<uint8_t>(); }
  void apply(const sen::Int16Type& /*t*/) override { set<int16_t>(); }
  void apply(const sen::UInt16Type& /*t*/) override { set<uint16_t>(); }
  void apply(const sen::Int32Type& /*t*/) override { set<int32_t>(); }
  void apply(const sen::UInt32Type& /*t*/) override { set<uint32_t>(); }
  void apply(const sen::Int64Type& /*t*/) override { set<int64_t>(); }
  void apply(const sen::UInt64Type& /*t*/) override { set<uint64_t>(); }
  void apply(const sen::Float32Type& /*t*/) override { set<float32_t>(); }
  void apply(const sen::Float64Type& /*t*/) override { set<float64_t>(); }
  void apply(const sen::StringType& /*t*/) override { set<std::string>(); }
  void apply(const sen::DurationType& /*t*/) override
  {
    result_.getterFunc = [v = value_.getCopyAs<sen::Duration>()]() { return v.getNanoseconds(); };
  }
  void apply(const sen::TimestampType& /*t*/) override
  {
    result_.getterFunc = [v = value_.getCopyAs<sen::TimeStamp>()]() { return v.sinceEpoch().getNanoseconds(); };
  }

  void apply(const sen::StructType& type) override
  {
    // fields are indexed over the whole struct, parents first (as the generated code does)
    std::vector<const sen::StructField*> all;
    collect(type, all);
    if (fields_.empty() || fields_[0] >= all.size())
    {
      fail("invalid field index for struct " + str(type.getQualifiedName()));
    }
    const auto* field = all[fields_[0]];
    sen::Var sub;
    if (value_.holds<sen::VarMap>())
    {
      const auto& map = value_.get<sen::VarMap>();
      if (auto itr = map.find(field->name); itr != map.end())
      {
        sub = itr->second;
      }
    }
    FieldGetterVisitor visitor(std::move(sub), fields_.subspan(1U));
    field->type->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const sen::VariantType& type) override
  {
    const auto fields = type.getFields();
    if (fields_.empty() || fields_[0] >= fields.size())
    {
      fail("invalid field index for variant " + str(type.getQualifiedName()));
    }
    sen::Var sub;
    if (value_.holds<sen::KeyedVar>())
    {
      sub = *std::get<1>(value_.get<sen::KeyedVar>());
    }
    FieldGetterVisitor visitor(std::move(sub), fields_.subspan(1U));
    fields[fields_[0]].type->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const sen::QuantityType& type) override
  {
    FieldGetterVisitor visitor(std::move(value_), fields_);
    type.getElementType()->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const sen::AliasType& type) override
  {
    FieldGetterVisitor visitor(std::move(value_), fields_);
    type.getAliasedType()->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const sen::OptionalType& type) override
  {
    FieldGetterVisitor visitor(std::move(value_), fields_);
    type.getType()->accept(visitor);
    result_ = visitor.takeResult();
  }

private:
  template <typename T>
  void set()
  {
    result_.getterFunc = [v = value_.getCopyAs<T>()]() { return v; };
  }

  static void collect(const sen::StructType& t, std::vector<const sen::StructField*>& out)
  {
    if (auto parent = t.getParent())
    {
      collect(*parent.value(), out);
    }
    for (const auto& f: t.getFields())
    {
      out.push_back(&f);
    }
  }

  sen::Var value_;
  sen::impl::FieldValueGetter result_ {};
  sen::Span<uint16_t> fields_;
};

bool isStaticCategory(sen::PropertyCategory c)
{
  return c == sen::PropertyCategory::staticRO || c == sen::PropertyCategory::staticRW;
}

}  // namespace

sen::Var defaultValue(const sen::Type& type)
{
  DefaultValueVisitor v;
  type.accept(v);
  return std::move(v.result);
}

// -------------------------------------------------------------------------------------------------
// ScriptedObject
// -------------------------------------------------------------------------------------------------

void ScriptedObject::adapt(const sen::Type& type, sen::Var& value)
{
  auto result = sen::impl::adaptVariant(type, value, std::nullopt, false);
  if (result.isError())
  {
    fail(result.getError());
  }
}

sen::ConstTypeHandle<sen::ClassType> ScriptedObject::publishableClass(const sen::ConstTypeHandle<sen::ClassType>& cls)
{
  if (hasScriptedProxyMakers(*cls))
  {
    return cls;  // loaded at runtime: already has our proxy makers
  }

  // A class from a compiled package: its local proxy maker expects the generated C++ class. Publish with a copy
  // (same name, members and hash) that has our makers; peers and queries see the same class.
  static std::mutex mutex;
  static std::map<const sen::ClassType*, sen::ConstTypeHandle<sen::ClassType>> cache;
  std::lock_guard lock(mutex);
  if (auto itr = cache.find(cls.type()); itr != cache.end())
  {
    return itr->second;
  }
  auto copy = withProxyMakers(*cls);
  cache.emplace(cls.type(), copy);
  return copy;
}

ScriptedObject::ScriptedObject(const std::string& name,
                               sen::ConstTypeHandle<sen::ClassType> cls,
                               const sen::VarMap& values,
                               Hooks hooks)
  : sen::NativeObject(name)
  , cls_(std::move(cls))
  , allProps_(cls_->getProperties(sen::ClassType::SearchMode::includeParents))
  , hooks_(std::move(hooks))
{
  if (cls_->isInterface() || cls_->isAbstract())
  {
    fail("class " + str(cls_->getQualifiedName()) + " is abstract or an interface and cannot be instantiated");
  }

  for (const auto& [key, value]: values)
  {
    if (cls_->searchPropertyByName(key) == nullptr)
    {
      fail("class " + str(cls_->getQualifiedName()) + " has no property '" + key + "'");
    }
  }

  props_.reserve(allProps_.size());
  std::string missing;
  for (const auto& p: allProps_)
  {
    PropState s;
    s.prop = p.get();
    s.isStatic = isStaticCategory(p->getCategory());
    const std::string pname(p->getName());
    sen::Var v;
    if (auto itr = values.find(pname); itr != values.end())
    {
      v = itr->second;
      try
      {
        adapt(*p->getType(), v);
      }
      catch (const std::exception& e)
      {
        fail("invalid value for property '" + pname + "': " + e.what());
      }
    }
    else if (s.isStatic)
    {
      missing += (missing.empty() ? "" : ", ") + pname;
    }
    else
    {
      v = defaultValue(*p->getType());
    }
    s.buffer[0] = v;
    s.buffer[1] = std::move(v);
    propIndex_.emplace(p->getId(), props_.size());
    props_.push_back(std::move(s));
  }
  if (!missing.empty())
  {
    fail("missing values for static properties: " + missing + " (pass them when publishing)");
  }
}

ScriptedObject::~ScriptedObject() = default;

sen::ConstTypeHandle<sen::ClassType> ScriptedObject::getClass() const noexcept { return cls_; }

ScriptedObject::PropState* ScriptedObject::findState(sen::MemberHash id)
{
  auto itr = propIndex_.find(id);
  return itr == propIndex_.end() ? nullptr : &props_[itr->second];
}

const ScriptedObject::PropState* ScriptedObject::findState(sen::MemberHash id) const
{
  auto itr = propIndex_.find(id);
  return itr == propIndex_.end() ? nullptr : &props_[itr->second];
}

const sen::Var& ScriptedObject::current(const PropState& s) const
{
  return s.isStatic ? s.buffer[0] : s.buffer[s.flags.currentIndex()];
}

uint64_t ScriptedObject::getPropertyVersion(sen::MemberHash id) const
{
  const auto* s = findState(id);
  return s == nullptr ? 0U : s->version;
}

void ScriptedObject::setNext(const std::string& property, sen::Var value)
{
  const auto* prop = cls_->searchPropertyByName(property);
  if (prop == nullptr)
  {
    fail("class " + str(cls_->getQualifiedName()) + " has no property '" + property + "'");
  }
  auto* s = findState(prop->getId());
  if (s == nullptr || s->isStatic)
  {
    fail("property '" + property + "' is static and cannot change after publishing");
  }
  adapt(*prop->getType(), value);
  senImplSetNextPropertyUntyped(prop->getId(), value);
}

void ScriptedObject::applyAcceptedSet(const sen::Property* property, const sen::Var& value)
{
  senImplSetNextPropertyUntyped(property->getId(), value);
  if (hooks_.onRemoteSet)
  {
    hooks_.onRemoteSet(*this, property, value);
  }
}

// --- property access (NativeObject hooks)

sen::Var ScriptedObject::senImplGetPropertyImpl(sen::MemberHash propertyId) const
{
  const auto* s = findState(propertyId);
  return s == nullptr ? sen::Var {} : current(*s);
}

sen::Var ScriptedObject::senImplGetNextPropertyUntyped(sen::MemberHash propertyId) const
{
  const auto* s = findState(propertyId);
  if (s == nullptr)
  {
    return {};
  }
  return s->isStatic ? s->buffer[0] : s->buffer[s->flags.nextIndex()];
}

void ScriptedObject::senImplSetNextPropertyUntyped(sen::MemberHash propertyId, const sen::Var& value)
{
  auto* s = findState(propertyId);
  if (s == nullptr || s->isStatic)
  {
    return;
  }
  auto writeLock = createWriterLock();
  s->flags.setValue(s->buffer, value);
  dirty_ = true;
}

uint32_t ScriptedObject::senImplComputeMaxReliableSerializedPropertySizeImpl() const
{
  uint32_t maxSize = 0U;
  for (const auto& s: props_)
  {
    if (!s.isStatic)
    {
      maxSize = std::max(maxSize, sen::impl::getSerializedSize(current(s), s.prop->getType().type()));
    }
  }
  return maxSize;
}

void ScriptedObject::senImplCommitImpl(sen::TimeStamp time)
{
  if (dirty_)
  {
    for (auto& s: props_)
    {
      if (s.isStatic)
      {
        continue;
      }
      s.flags.advanceCurrent();
      if (s.flags.changedInLastCycle())
      {
        ++s.version;
        senImplEventEmitted(s.prop->getId(), []() { return sen::VarList {}; }, sen::EventInfo {time});
      }
    }
  }

  // events emitted with Emit::onCommit go out after the property changes of this commit
  if (!pendingEvents_.empty())
  {
    auto events = std::move(pendingEvents_);
    pendingEvents_.clear();
    for (const auto& ev: events)
    {
      dispatchEvent(ev);
    }
  }
}

void ScriptedObject::writeProp(sen::OutputStream& out, const PropState& s) const
{
  const auto& value = current(s);
  const auto* type = s.prop->getType().type();
  out.writeUInt32(s.prop->getId().get());
  out.writeUInt32(sen::impl::getSerializedSize(value, type));
  sen::impl::writeToStream(value, out, *type);
}

void ScriptedObject::senImplWriteChangedPropertiesToStream(sen::OutputStream& confirmed,
                                                           sen::impl::BufferProvider uni,
                                                           sen::impl::BufferProvider multi)
{
  if (!dirty_)
  {
    return;
  }
  for (const auto& s: props_)
  {
    if (s.isStatic || !s.flags.changedInLastCycle())
    {
      continue;
    }
    switch (s.prop->getTransportMode())
    {
      case sen::TransportMode::confirmed:
        writeProp(confirmed, s);
        break;
      case sen::TransportMode::unicast:
      case sen::TransportMode::multicast:
      {
        const auto& value = current(s);
        const auto id = s.prop->getId().get();
        const auto valueSize = sen::impl::getSerializedSize(value, s.prop->getType().type());
        auto& provider = s.prop->getTransportMode() == sen::TransportMode::unicast ? uni : multi;
        auto writer = provider(sen::impl::getSerializedSize(id) + sen::impl::getSerializedSize(valueSize) + valueSize);
        sen::OutputStream out(writer);
        writeProp(out, s);
        break;
      }
    }
  }
  dirty_ = false;
}

void ScriptedObject::senImplWriteAllPropertiesToStream(sen::OutputStream& out) const
{
  for (const auto& s: props_)
  {
    writeProp(out, s);
  }
}

void ScriptedObject::senImplWriteStaticPropertiesToStream(sen::OutputStream& out) const
{
  for (const auto& s: props_)
  {
    if (s.isStatic)
    {
      writeProp(out, s);
    }
  }
}

void ScriptedObject::senImplWriteDynamicPropertiesToStream(sen::OutputStream& out) const
{
  for (const auto& s: props_)
  {
    if (!s.isStatic)
    {
      writeProp(out, s);
    }
  }
}

void ScriptedObject::senImplRemoveTypedConnection(sen::ConnId /*id*/)
{
  // no typed (generated C++) connections exist for scripted objects
}

sen::impl::FieldValueGetter ScriptedObject::senImplGetFieldValueGetter(sen::MemberHash propertyId,
                                                                       sen::Span<uint16_t> fields) const
{
  const auto* s = findState(propertyId);
  if (s == nullptr)
  {
    fail("property with id " + std::to_string(propertyId.get()) + " not found in object " + getName());
  }
  // a snapshot of the current value: the getter is re-created when the property changes (flags are given)
  FieldGetterVisitor visitor(current(*s), fields);
  s->prop->getType()->accept(visitor);
  auto result = visitor.takeResult();
  result.flags = s->isStatic ? nullptr : &s->flags;
  return result;
}

void ScriptedObject::invokeAllPropertyCallbacks()
{
  const auto time = getLastCommitTime();
  for (const auto& s: props_)
  {
    if (!s.isStatic)
    {
      senImplEventEmitted(s.prop->getId(), []() { return sen::VarList {}; }, sen::EventInfo {time});
    }
  }
}

// --- events

void ScriptedObject::emitEvent(const std::string& event, sen::VarList args, bool now)
{
  const auto* ev = cls_->searchEventByName(event);
  if (ev == nullptr)
  {
    fail("class " + str(cls_->getQualifiedName()) + " has no event '" + event + "'");
  }
  const auto evArgs = ev->getArgs();
  if (args.size() != evArgs.size())
  {
    fail("event '" + event + "' takes " + std::to_string(evArgs.size()) + " arguments, " +
         std::to_string(args.size()) + " given");
  }
  for (std::size_t i = 0; i < args.size(); ++i)
  {
    try
    {
      adapt(*evArgs[i].type, args[i]);
    }
    catch (const std::exception& e)
    {
      fail("event '" + event + "', argument '" + evArgs[i].name + "': " + e.what());
    }
  }

  if (now)
  {
    // Emit::now: local listeners only, right away (as the generated code's immediateDispatch)
    senImplEventEmitted(
      ev->getId(), [a = std::move(args)]() { return a; }, sen::EventInfo {getLastCommitTime()});
    return;
  }
  pendingEvents_.push_back({ev, std::move(args), getLastCommitTime()});
}

void ScriptedObject::dispatchEvent(const PendingEvent& pending)
{
  const auto* ev = pending.event;
  const auto evArgs = ev->getArgs();

  if (auto* queue = getOutputEventQueue(); queue != nullptr)
  {
    uint32_t size = 0U;
    for (std::size_t i = 0; i < evArgs.size(); ++i)
    {
      size += sen::impl::getSerializedSize(pending.args[i], evArgs[i].type.type());
    }
    queue->push({ev->getId(),
                 pending.time,
                 [args = pending.args, ev](sen::OutputStream& out)
                 {
                   const auto types = ev->getArgs();
                   for (std::size_t i = 0; i < types.size(); ++i)
                   {
                     sen::impl::writeToStream(args[i], out, *types[i].type);
                   }
                 },
                 getId(),
                 ev->getTransportMode(),
                 size});
  }

  senImplEventEmitted(
    ev->getId(), [args = pending.args]() { return args; }, sen::EventInfo {pending.time});
}

// --- calls

void ScriptedObject::senImplStreamCall(sen::MemberHash methodId, sen::InputStream& in, sen::StreamCallForwarder&& fwd)
{
  streamOrVariantCall(methodId, {}, std::move(fwd), &in);
}

void ScriptedObject::senImplVariantCall(sen::MemberHash methodId,
                                        const sen::VarList& args,
                                        sen::VariantCallForwarder&& fwd)
{
  streamOrVariantCall(methodId, args, std::move(fwd), nullptr);
}

void ScriptedObject::streamOrVariantCall(sen::MemberHash methodId,
                                         sen::VarList args,
                                         std::variant<sen::StreamCallForwarder, sen::VariantCallForwarder> fwd,
                                         sen::InputStream* in)
{
  // reads one argument either from the stream or from the given list
  auto argAt = [&](std::size_t i, const sen::Type& type) -> sen::Var
  {
    if (in != nullptr)
    {
      sen::Var v;
      sen::impl::readFromStream(v, *in, type);
      return v;
    }
    if (i >= args.size())
    {
      fail("missing argument " + std::to_string(i));
    }
    sen::Var v = args[i];
    adapt(type, v);
    return v;
  };

  auto answer = [&fwd](auto&& streamWrite, auto&& varWrite)
  {
    if (auto* s = std::get_if<sen::StreamCallForwarder>(&fwd))
    {
      (*s)(std::forward<decltype(streamWrite)>(streamWrite));
    }
    else
    {
      std::get<sen::VariantCallForwarder>(fwd)(std::forward<decltype(varWrite)>(varWrite));
    }
  };

  for (const auto& s: props_)
  {
    const auto* prop = s.prop;
    if (prop->getGetterMethod().getId() == methodId)
    {
      answer([this, &s](sen::OutputStream& out)
             { sen::impl::writeToStream(current(s), out, *s.prop->getType()); },
             [this, &s](sen::Var& ret) { ret = current(s); });
      return;
    }
    if (prop->getCategory() == sen::PropertyCategory::dynamicRW && prop->getSetterMethod().getId() == methodId)
    {
      auto value = argAt(0, *prop->getType());
      if (prop->getCheckedSet() && hooks_.onCall)
      {
        ParkedCall call;
        call.kind = ParkedCall::Kind::checkedSet;
        call.property = prop;
        call.args.push_back(std::move(value));
        call.forwarder = std::move(fwd);
        hooks_.onCall(*this, std::move(call));
        return;
      }
      answer([this, prop, &value](sen::OutputStream& /*out*/) { applyAcceptedSet(prop, value); },
             [this, prop, &value](sen::Var& /*ret*/) { applyAcceptedSet(prop, value); });
      return;
    }
  }

  const auto* method = cls_->searchMethodById(methodId);
  if (method == nullptr || method->getLocalOnly())
  {
    fail("object " + getName() + " has no method with id " + std::to_string(methodId.get()));
  }
  ParkedCall call;
  call.kind = ParkedCall::Kind::method;
  call.method = method;
  const auto mArgs = method->getArgs();
  for (std::size_t i = 0; i < mArgs.size(); ++i)
  {
    call.args.push_back(argAt(i, *mArgs[i].type));
  }
  call.forwarder = std::move(fwd);
  if (!hooks_.onCall)
  {
    fail("method " + str(method->getName()) + " is not implemented");
  }
  hooks_.onCall(*this, std::move(call));
}

// -------------------------------------------------------------------------------------------------
// ScriptedObjectProxy
// -------------------------------------------------------------------------------------------------

ScriptedObjectProxy::ScriptedObjectProxy(ScriptedObject* owner, std::string_view localPrefix)
  : sen::impl::NativeObjectProxy(owner, localPrefix), owner_(owner)
{
  for (const auto& p: owner_->getAllProps())
  {
    versions_.emplace(p->getId(), owner_->getPropertyVersion(p->getId()));
  }
}

ScriptedObjectProxy::~ScriptedObjectProxy() = default;

void ScriptedObjectProxy::drainInputsImpl(sen::TimeStamp lastCommitTime)
{
  auto lock = owner_->readLock();  // versions change inside the owner's commit (under its writer lock)
  for (auto& [id, version]: versions_)
  {
    const auto ownerVersion = owner_->getPropertyVersion(id);
    if (ownerVersion != version)
    {
      version = ownerVersion;
      senImplEventEmitted(id, []() { return sen::VarList {}; }, sen::EventInfo {lastCommitTime});
    }
  }
}

sen::Var ScriptedObjectProxy::senImplGetPropertyImpl(sen::MemberHash propertyId) const
{
  auto lock = owner_->readLock();
  return owner_->getPropertyUntyped(owner_->getClass()->searchPropertyById(propertyId));
}

void ScriptedObjectProxy::senImplWriteAllPropertiesToStream(sen::OutputStream& /*out*/) const
{
  throw std::logic_error("senImplWriteAllPropertiesToStream on a local proxy");
}

void ScriptedObjectProxy::senImplWriteStaticPropertiesToStream(sen::OutputStream& /*out*/) const
{
  throw std::logic_error("senImplWriteStaticPropertiesToStream on a local proxy");
}

void ScriptedObjectProxy::senImplWriteDynamicPropertiesToStream(sen::OutputStream& /*out*/) const
{
  throw std::logic_error("senImplWriteDynamicPropertiesToStream on a local proxy");
}

void ScriptedObjectProxy::senImplRemoveTypedConnection(sen::ConnId /*id*/) {}

}  // namespace godot_sen

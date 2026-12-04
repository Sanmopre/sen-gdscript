// Copied from Sen (libs/kernel/src/bus/generic_remote_object.h), which does not export it, so that classes
// loaded at runtime can carry a remote proxy maker. Sen Infrastructure, Apache License v2.0
// (SPDX-License-Identifier Apache-2.0). © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
#ifndef GODOT_SEN_GENERIC_REMOTE_OBJECT_H
#define GODOT_SEN_GENERIC_REMOTE_OBJECT_H

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/detail/property_flags.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/object.h"

// std
#include <array>
#include <unordered_map>

namespace godot_sen::remote
{
using namespace ::sen;  // the copied code was written inside namespace sen
}
namespace godot_sen::remote
{

class GenericRemoteObject final: public ::sen::impl::RemoteObject
{
public:
  SEN_NOCOPY_NOMOVE(GenericRemoteObject)

public:  // special members
  explicit GenericRemoteObject(::sen::impl::RemoteObjectInfo&& info);
  ~GenericRemoteObject() override;

protected:
  void copyStateFrom(const RemoteObject& other) override;
  void drainInputs() override;
  void eventReceived(MemberHash eventId, TimeStamp creationTime, const Span<const uint8_t>& args) override;
  [[nodiscard]] bool readPropertyFromStream(MemberHash id, InputStream& in, bool advanceCurrent) override;
  [[nodiscard]] Var senImplGetPropertyImpl(MemberHash propertyId) const override;
  void serializeMethodArgumentsFromVariants(MemberHash methodId, const VarList& args, OutputStream& out) const override;
  [[nodiscard]] Var deserializeMethodReturnValueAsVariant(MemberHash methodId, InputStream& in) const override;
  void senImplRemoveTypedConnection(ConnId id) override;
  void senImplWriteAllPropertiesToStream(OutputStream& out) const override;
  void senImplWriteStaticPropertiesToStream(OutputStream& out) const override;
  void senImplWriteDynamicPropertiesToStream(OutputStream& out) const override;
  void invokeAllPropertyCallbacks() override;

private:
  struct PropertyData
  {
    ::sen::impl::PropertyFlags flags;
    std::array<Var, 2> value;
  };

private:
  [[nodiscard]] const Method* searchMethodById(MemberHash methodId) const;

private:
  std::unordered_map<MemberHash, PropertyData> properties_;
  PropertyList metaProperties_;
};

}  // namespace godot_sen::remote

#endif  // GODOT_SEN_GENERIC_REMOTE_OBJECT_H

// Classes known only at runtime need proxy makers to be usable in the kernel: a class in the kernel registry
// without them is refused when a peer publishes an object of it ("does not have the expected proxy makers").
// These helpers rebuild a ClassType with makers: remote proxies are generic (Var-based), local proxies are
// ScriptedObjectProxy (for objects implemented in GDScript). The hash is unchanged (makers are not hashed).
#pragma once

#include "sen/core/meta/class_type.h"

namespace godot_sen
{

/// A copy of `cls` (same name, members, parents and hash) with proxy makers.
[[nodiscard]] sen::ConstTypeHandle<sen::ClassType> withProxyMakers(const sen::ClassType& cls);

/// True if the class was made by withProxyMakers (its local proxies are ScriptedObjectProxy).
[[nodiscard]] bool hasScriptedProxyMakers(const sen::ClassType& cls);

}  // namespace godot_sen

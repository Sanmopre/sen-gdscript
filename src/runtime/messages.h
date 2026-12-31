// Messages exchanged between the Godot main thread and the Sen kernel thread.
// Only plain data crosses the boundary: sen::Var values and immutable type handles.
#pragma once

#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace godot_sen
{

using ObjectKey = uint32_t;  // sen::ObjectId::get()

/// Microseconds on a clock that only runs forward, the same on every thread of this process.
[[nodiscard]] inline int64_t steadyMicros() noexcept
{
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------------------------------------
// Godot -> Sen
// ---------------------------------------------------------------------------------------------

struct CmdOpen
{
  int64_t subId;
  std::string query;
};

struct CmdClose
{
  int64_t subId;
};

struct CmdInvoke
{
  int64_t callId;
  ObjectKey objectId;
  std::string method;  // method name (or setter of a property when isSetter)
  bool isSetter = false;
  sen::VarList args;
};

// --- publishing (objects implemented in GDScript). localKey is assigned by Godot.

struct CmdPublish
{
  int64_t localKey;
  std::string bus;  // session.bus
  sen::ConstTypeHandle<sen::ClassType> cls;
  std::string name;
  sen::VarMap values;  // initial values (static properties are mandatory)
};

struct CmdUnpublish
{
  int64_t localKey;
};

struct CmdSetNext
{
  int64_t localKey;
  std::vector<std::pair<std::string, sen::Var>> values;  // in the order they were set
};

struct CmdEmitEvent
{
  int64_t localKey;
  std::string event;
  sen::VarList args;
  bool now = false;
};

struct CmdMethodReply
{
  int64_t callId;
  bool ok = true;
  sen::Var result;  // the return value (methods), or the accepted value (checked properties)
  std::string error;
};

using Command =
  std::variant<CmdOpen, CmdClose, CmdInvoke, CmdPublish, CmdUnpublish, CmdSetNext, CmdEmitEvent, CmdMethodReply>;

// ---------------------------------------------------------------------------------------------
// Sen -> Godot
// ---------------------------------------------------------------------------------------------

struct NtfObjectAdded
{
  int64_t subId;
  ObjectKey objectId;
  std::string name;
  std::string localName;
  sen::ConstTypeHandle<sen::ClassType> cls;
  sen::VarMap properties;  // initial snapshot
};

struct NtfObjectRemoved
{
  int64_t subId;
  ObjectKey objectId;
};

struct NtfPropertyChanged
{
  ObjectKey objectId;
  std::string property;
  sen::Var value;
  int64_t commitNs = 0;   // when its owner committed it, on the owner's clock (sen::TimeStamp, ns); 0: not known
  int64_t arrivalUs = 0;  // when this process saw it (steadyMicros())
};

struct NtfEvent
{
  ObjectKey objectId;
  std::string event;
  sen::VarList args;
};

struct NtfCallDone
{
  int64_t callId;
  bool ok;
  sen::Var result;
  std::string error;
};

struct NtfSubscriptionError
{
  int64_t subId;
  std::string error;
};

struct NtfPublished
{
  int64_t localKey;
  ObjectKey objectId;
};

struct NtfPublishFailed
{
  int64_t localKey;
  std::string error;
};

/// A call to a published object (or a write to one of its checked properties) that GDScript must answer
/// with CmdMethodReply{callId}.
struct NtfMethodCall
{
  int64_t localKey;
  int64_t callId;
  std::string member;   // method name, or property name when isCheckedSet
  bool isCheckedSet = false;
  sen::VarList args;    // arguments, or {proposed value}
};

/// A writable property of a published object was set from outside (and accepted).
struct NtfRemoteSet
{
  int64_t localKey;
  std::string property;
  sen::Var value;
};

/// A command for a published object failed (bad value, unknown member, ...).
struct NtfLocalError
{
  int64_t localKey;
  std::string error;
};

struct NtfLog
{
  int level;  // 0 info, 1 warning, 2 error
  std::string message;
};

using Notification = std::variant<NtfObjectAdded,
                                  NtfObjectRemoved,
                                  NtfPropertyChanged,
                                  NtfEvent,
                                  NtfCallDone,
                                  NtfSubscriptionError,
                                  NtfPublished,
                                  NtfPublishFailed,
                                  NtfMethodCall,
                                  NtfRemoteSet,
                                  NtfLocalError,
                                  NtfLog>;

// ---------------------------------------------------------------------------------------------
// Simple thread-safe swap queue
// ---------------------------------------------------------------------------------------------

template <typename T>
class SwapQueue
{
public:
  void push(T&& item)
  {
    std::lock_guard lock(mutex_);
    items_.push_back(std::move(item));
  }

  /// Takes everything pushed so far (keeps order).
  [[nodiscard]] std::vector<T> take()
  {
    std::vector<T> out;
    {
      std::lock_guard lock(mutex_);
      out.swap(items_);
    }
    return out;
  }

  void clear()
  {
    std::lock_guard lock(mutex_);
    items_.clear();
  }

private:
  std::mutex mutex_;
  std::vector<T> items_;
};

}  // namespace godot_sen

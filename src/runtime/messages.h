// Messages exchanged between the Godot main thread and the Sen kernel thread.
// Only plain data crosses the boundary: sen::Var values and immutable type handles.
#pragma once

#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <variant>
#include <vector>

namespace godot_sen
{

using ObjectKey = uint32_t;  // sen::ObjectId::get()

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

using Command = std::variant<CmdOpen, CmdClose, CmdInvoke>;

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

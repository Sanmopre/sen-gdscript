#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/variant.hpp>

namespace godot_sen
{

/// The pending result of an asynchronous Sen method call.
/// Usage: var r = await obj.call_method("add", [3, 4]).completed  # r = [ok, result, error]
class SenCall: public godot::RefCounted
{
  GDCLASS(SenCall, godot::RefCounted)

public:
  void finish(bool ok, const godot::Variant& result, const godot::String& error);

  bool is_done() const { return done_; }
  bool is_ok() const { return ok_; }
  godot::Variant get_result() const { return result_; }
  godot::String get_error() const { return error_; }
  int64_t get_id() const { return id_; }
  void set_id(int64_t id) { id_ = id; }
  godot::String get_method_name() const { return method_; }
  void set_method_name(const godot::String& m) { method_ = m; }
  void set_result_converter(const godot::Callable& c) { converter_ = c; }

protected:
  static void _bind_methods();

private:
  int64_t id_ = 0;
  bool done_ = false;
  bool ok_ = false;
  godot::Variant result_;
  godot::String error_;
  godot::String method_;
  godot::Callable converter_;
};

}  // namespace godot_sen

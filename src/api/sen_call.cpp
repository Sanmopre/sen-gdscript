#include "api/sen_call.h"

#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace godot_sen
{

void SenCall::finish(bool ok, const Variant& result, const String& error)
{
  done_ = true;
  ok_ = ok;
  result_ = (ok && converter_.is_valid()) ? converter_.call(result) : result;
  error_ = error;
  emit_signal("completed", ok, result_, error);
}

void SenCall::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("_finish", "ok", "result", "error"), &SenCall::finish);
  ClassDB::bind_method(D_METHOD("set_result_converter", "converter"), &SenCall::set_result_converter);
  ClassDB::bind_method(D_METHOD("is_done"), &SenCall::is_done);
  ClassDB::bind_method(D_METHOD("is_ok"), &SenCall::is_ok);
  ClassDB::bind_method(D_METHOD("get_result"), &SenCall::get_result);
  ClassDB::bind_method(D_METHOD("get_error"), &SenCall::get_error);
  ClassDB::bind_method(D_METHOD("get_id"), &SenCall::get_id);
  ClassDB::bind_method(D_METHOD("get_method_name"), &SenCall::get_method_name);

  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "done"), "", "is_done");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "ok"), "", "is_ok");
  ADD_PROPERTY(PropertyInfo(Variant::NIL, "result", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NIL_IS_VARIANT), "",
               "get_result");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "error"), "", "get_error");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "method_name"), "", "get_method_name");

  ADD_SIGNAL(MethodInfo("completed",
                        PropertyInfo(Variant::BOOL, "ok"),
                        PropertyInfo(Variant::NIL, "result", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NIL_IS_VARIANT),
                        PropertyInfo(Variant::STRING, "error")));
}

}  // namespace godot_sen

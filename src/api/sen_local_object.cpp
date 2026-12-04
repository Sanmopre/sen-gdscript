#include "api/sen_local_object.h"

#include "api/sen_client.h"
#include "convert/var_convert.h"
#include "runtime/scripted_object.h"

#include "sen/core/io/util.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/kernel/bootloader.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <atomic>
#include <filesystem>
#include <tuple>

using namespace godot;

namespace godot_sen
{

namespace
{
String gd(std::string_view s) { return String::utf8(s.data(), static_cast<int>(s.size())); }
std::string sd(const String& s)
{
  auto cs = s.utf8();
  return std::string(cs.get_data(), static_cast<size_t>(cs.length()));
}
std::atomic<int64_t> nextLocalKey {1};

bool isStatic(const sen::Property* p)
{
  return p->getCategory() == sen::PropertyCategory::staticRO || p->getCategory() == sen::PropertyCategory::staticRW;
}

/// Parses a YAML file with Sen's loader. res:// and user:// paths are read through FileAccess (so they also work
/// from a .pck); includes are resolved relative to the file's folder on disk, when it has one.
bool readYaml(const String& path, sen::VarMap& out, String& error)
{
  Ref<FileAccess> f = FileAccess::open(path, FileAccess::READ);
  if (f.is_null())
  {
    error = "cannot open " + path;
    return false;
  }
  const String text = f->get_as_text();
  const String disk = ProjectSettings::get_singleton()->globalize_path(path);
  try
  {
    out = sen::kernel::getConfigAsVarFromYaml(sd(text), std::filesystem::path(disk.utf8().get_data()));
    return true;
  }
  catch (const std::exception& e)
  {
    error = "invalid YAML in " + path + ": " + String(e.what());
    return false;
  }
}

const sen::Var* findKey(const sen::VarMap& map, const char* key)
{
  auto it = map.find(key);
  return it == map.end() ? nullptr : &it->second;
}

std::string stringOf(const sen::Var& v) { return v.holds<std::string>() ? v.get<std::string>() : std::string(); }
}  // namespace

// -------------------------------------------------------------------------------------------------
// SenMethodRequest
// -------------------------------------------------------------------------------------------------

SenMethodRequest::~SenMethodRequest()
{
  if (!done_ && callId_ != 0)
  {
    // nobody kept the request: the caller must not wait forever
    send(false, {}, "the GDScript handler of '" + sd(method_) + "' did not reply");
  }
}

void SenMethodRequest::setup(SenClient* client, SenLocalObject* object, const NtfMethodCall& call, Array args,
                             const sen::Type* returnType)
{
  client_ = ObjectID(client->get_instance_id());
  object_ = Ref<RefCounted>(object);
  callId_ = call.callId;
  method_ = gd(call.member);
  isCheck_ = call.isCheckedSet;
  args_ = std::move(args);
  returnType_ = returnType;
}

Ref<SenLocalObject> SenMethodRequest::get_object() const
{
  return Ref<SenLocalObject>(Object::cast_to<SenLocalObject>(object_.ptr()));
}

void SenMethodRequest::send(bool ok, sen::Var result, const std::string& error)
{
  done_ = true;
  if (auto* c = Object::cast_to<SenClient>(ObjectDB::get_instance(client_)))
  {
    c->postCommand(CmdMethodReply {callId_, ok, std::move(result), error});
  }
}

void SenMethodRequest::reply(const Variant& value)
{
  if (done_)
  {
    UtilityFunctions::push_warning("Sen: '", method_, "' was already answered");
    return;
  }
  if (isCheck_ || returnType_ == nullptr || returnType_->isVoidType())
  {
    send(true, {}, {});
    return;
  }
  try
  {
    send(true, fromVariant(value, *returnType_), {});
  }
  catch (const std::exception& e)
  {
    const auto err = "invalid return value for '" + sd(method_) + "': " + e.what();
    UtilityFunctions::push_error("Sen: ", gd(err));
    send(false, {}, err);
  }
}

void SenMethodRequest::fail(const String& message)
{
  if (done_)
  {
    UtilityFunctions::push_warning("Sen: '", method_, "' was already answered");
    return;
  }
  send(false, {}, sd(message));
}

void SenMethodRequest::_bind_methods()
{
  ClassDB::bind_method(D_METHOD("get_method"), &SenMethodRequest::get_method);
  ClassDB::bind_method(D_METHOD("get_args"), &SenMethodRequest::get_args);
  ClassDB::bind_method(D_METHOD("get_object"), &SenMethodRequest::get_object);
  ClassDB::bind_method(D_METHOD("is_property_check"), &SenMethodRequest::is_property_check);
  ClassDB::bind_method(D_METHOD("is_done"), &SenMethodRequest::is_done);
  ClassDB::bind_method(D_METHOD("is_deferred"), &SenMethodRequest::is_deferred);
  ClassDB::bind_method(D_METHOD("reply", "value"), &SenMethodRequest::reply, DEFVAL(Variant()));
  ClassDB::bind_method(D_METHOD("fail", "message"), &SenMethodRequest::fail);
  ClassDB::bind_method(D_METHOD("defer"), &SenMethodRequest::defer);

  ADD_PROPERTY(PropertyInfo(Variant::STRING, "method"), "", "get_method");
  ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "args"), "", "get_args");
  ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "object", PROPERTY_HINT_RESOURCE_TYPE, "SenLocalObject"), "",
               "get_object");
  ADD_PROPERTY(PropertyInfo(Variant::BOOL, "done"), "", "is_done");
}

// -------------------------------------------------------------------------------------------------
// SenLocalObject
// -------------------------------------------------------------------------------------------------

SenLocalObject::SenLocalObject(): localKey_(nextLocalKey.fetch_add(1)) {}

SenLocalObject::~SenLocalObject() = default;

Ref<SenLocalObject> SenLocalObject::create(const String& senClass, const String& name)
{
  Ref<SenLocalObject> obj;
  obj.instantiate();
  obj->className_ = senClass;
  obj->name_ = name;
  obj->resolveClass();
  if (!obj->cls_)
  {
    UtilityFunctions::push_warning("Sen: class ", senClass,
                                   " is not known yet (is the kernel running with its types?); it is checked when "
                                   "publishing");
  }
  return obj;
}

void SenLocalObject::resolveClass()
{
  if (auto* c = SenClient::getActive())
  {
    if (auto cls = c->findClass(sd(className_)))
    {
      cls_ = std::make_unique<sen::ConstTypeHandle<sen::ClassType>>(cls.value());
      return;
    }
  }
  cls_.reset();
}

void SenLocalObject::set_sen_class(const String& c)
{
  if (state_ != State::idle)
  {
    UtilityFunctions::push_error("Sen: cannot change the class of a published object");
    return;
  }
  className_ = c;
  resolveClass();
}

void SenLocalObject::set_name(const String& n)
{
  if (state_ != State::idle)
  {
    UtilityFunctions::push_error("Sen: cannot rename a published object");
    return;
  }
  name_ = n;
}

SenClient* SenLocalObject::client() const { return Object::cast_to<SenClient>(ObjectDB::get_instance(client_)); }

const sen::Property* SenLocalObject::findProperty(const StringName& name) const
{
  if (!cls_)
  {
    return nullptr;
  }
  return (*cls_)->searchPropertyByName(sd(name));
}

bool SenLocalObject::set_property(const StringName& name, const Variant& value)
{
  if (state_ == State::idle && !cls_)
  {
    props_[name] = value;  // checked against the class when publishing
    return true;
  }
  const auto* prop = findProperty(name);
  if (prop == nullptr)
  {
    UtilityFunctions::push_error("Sen: class ", className_, " has no property '", name, "'");
    return false;
  }
  if (isStatic(prop) && state_ != State::idle)
  {
    UtilityFunctions::push_error("Sen: property '", name, "' is static and cannot change after publishing");
    return false;
  }
  try
  {
    auto var = fromVariant(value, *prop->getType());
    props_[name] = value;
    if (state_ != State::idle)
    {
      pending_.emplace_back(sd(name), std::move(var));
    }
    return true;
  }
  catch (const std::exception& e)
  {
    UtilityFunctions::push_error("Sen: invalid value for property '", name, "': ", e.what());
    return false;
  }
}

Variant SenLocalObject::get_property(const StringName& name) const
{
  if (props_.has(name))
  {
    return props_[name];
  }
  if (const auto* prop = findProperty(name))
  {
    try
    {
      return toVariant(defaultValue(*prop->getType()), prop->getType().type());
    }
    catch (const std::exception&)
    {
    }
  }
  return {};
}

bool SenLocalObject::emit_event(const StringName& name, const Array& args, bool now)
{
  if (state_ == State::idle || !cls_)
  {
    UtilityFunctions::push_error("Sen: event '", name, "' emitted before publishing ", name_);
    return false;
  }
  const auto* ev = (*cls_)->searchEventByName(sd(name));
  if (ev == nullptr)
  {
    UtilityFunctions::push_error("Sen: class ", className_, " has no event '", name, "'");
    return false;
  }
  const auto evArgs = ev->getArgs();
  if (static_cast<size_t>(args.size()) != evArgs.size())
  {
    UtilityFunctions::push_error("Sen: event '", name, "' takes ", static_cast<int64_t>(evArgs.size()),
                                 " arguments, ", args.size(), " given");
    return false;
  }
  sen::VarList list;
  try
  {
    for (int64_t i = 0; i < args.size(); ++i)
    {
      list.push_back(fromVariant(args[i], *evArgs[i].type));
    }
  }
  catch (const std::exception& e)
  {
    UtilityFunctions::push_error("Sen: invalid argument for event '", name, "': ", e.what());
    return false;
  }
  if (auto* c = client())
  {
    // property values set before this call go out first (same commit or an earlier one)
    c->flushLocalObject(this);
    c->postCommand(CmdEmitEvent {localKey_, sd(name), std::move(list), now});
    return true;
  }
  return false;
}

void SenLocalObject::implement(const StringName& method, const Callable& handler) { handlers_[method] = handler; }

void SenLocalObject::set_validator(const StringName& property, const Callable& validator)
{
  validators_[property] = validator;
}

void SenLocalObject::unpublish()
{
  if (auto* c = client())
  {
    c->unpublish(this);
  }
}

String SenLocalObject::prepareForPublish(SenClient* c, sen::ConstTypeHandle<sen::ClassType> cls, const String& bus,
                                         const Dictionary& values, sen::VarMap& out)
{
  if (state_ != State::idle)
  {
    return "the object is already published";
  }
  if (name_.is_empty())
  {
    return "the object has no name";
  }
  Dictionary all = props_.duplicate();
  all.merge(values, true);
  const Array keys = all.keys();
  for (int64_t i = 0; i < keys.size(); ++i)
  {
    const String key = keys[i];
    const auto* prop = cls->searchPropertyByName(sd(key));
    if (prop == nullptr)
    {
      return "class " + className_ + " has no property '" + key + "'";
    }
    try
    {
      out[sd(key)] = fromVariant(all[key], *prop->getType());
    }
    catch (const std::exception& e)
    {
      return "invalid value for property '" + key + "': " + String(e.what());
    }
  }
  props_ = all;
  cls_ = std::make_unique<sen::ConstTypeHandle<sen::ClassType>>(std::move(cls));
  client_ = ObjectID(c->get_instance_id());
  bus_ = bus;
  state_ = State::publishing;
  pending_.clear();
  return {};
}

Variant SenLocalObject::read_yaml(const String& path)
{
  sen::VarMap map;
  String error;
  if (!readYaml(path, map, error))
  {
    UtilityFunctions::push_error("Sen: ", error);
    return {};
  }
  return toVariant(sen::Var(map), nullptr);
}

Error SenLocalObject::load_yaml(const String& path)
{
  if (state_ != State::idle)
  {
    UtilityFunctions::push_error("Sen: load_yaml(", path, "): the object is already published");
    return ERR_ALREADY_IN_USE;
  }
  sen::VarMap file;
  String error;
  if (!readYaml(path, file, error))
  {
    UtilityFunctions::push_error("Sen: ", error);
    return ERR_PARSE_ERROR;
  }

  // A kernel-config style file: pick our entry from "objects"
  const sen::VarMap* entry = &file;
  if (const auto* objects = findKey(file, "objects"); objects != nullptr && objects->holds<sen::VarList>())
  {
    const sen::VarMap* byClass = nullptr;
    entry = nullptr;
    for (const auto& item: objects->get<sen::VarList>())
    {
      if (!item.holds<sen::VarMap>())
      {
        continue;
      }
      const auto& m = item.get<sen::VarMap>();
      const auto* n = findKey(m, "name");
      const auto* c = findKey(m, "class");
      if (!name_.is_empty() && n != nullptr && gd(stringOf(*n)) == name_)
      {
        entry = &m;
        break;
      }
      if (byClass == nullptr && c != nullptr && gd(stringOf(*c)) == className_ && (name_.is_empty() || n == nullptr))
      {
        byClass = &m;
      }
    }
    entry = entry != nullptr ? entry : byClass;
    if (entry == nullptr)
    {
      UtilityFunctions::push_error("Sen: ", path, " has no object named '", name_, "' or of class ", className_);
      return ERR_DOES_NOT_EXIST;
    }
  }

  if (!cls_)
  {
    resolveClass();
  }
  if (!cls_)
  {
    UtilityFunctions::push_error("Sen: load_yaml(", path, "): class ", className_,
                                 " is not known (is the kernel running with its types?)");
    return ERR_UNCONFIGURED;
  }

  // Check everything first: the object is only changed if the whole file is valid
  std::vector<std::pair<String, Variant>> values;
  String newName = name_;
  String bus;
  for (const auto& [key, value]: *entry)
  {
    const auto* prop = (*cls_)->searchPropertyByName(key);
    if (prop == nullptr)
    {
      if (key == "name")
      {
        if (name_.is_empty())
        {
          newName = gd(stringOf(value));
        }
        continue;
      }
      if (key == "class")
      {
        if (gd(stringOf(value)) != className_)
        {
          UtilityFunctions::push_error("Sen: ", path, " is for class ", gd(stringOf(value)), ", not ", className_);
          return ERR_INVALID_DATA;
        }
        continue;
      }
      if (key == "bus")
      {
        bus = gd(stringOf(value));
        continue;
      }
      UtilityFunctions::push_error("Sen: ", path, ": class ", className_, " has no property '", gd(key), "'");
      return ERR_INVALID_DATA;
    }
    sen::Var v = value;
    if (auto adapted = sen::impl::adaptVariant(*prop->getType(), v); adapted.isError())
    {
      UtilityFunctions::push_error("Sen: ", path, ": invalid value for property '", gd(key), "': ",
                                   gd(adapted.getError()));
      return ERR_INVALID_DATA;
    }
    Variant gv = toVariant(v, prop->getType().type());
    try
    {
      std::ignore = fromVariant(gv, *prop->getType());  // what set_property checks
    }
    catch (const std::exception& e)
    {
      UtilityFunctions::push_error("Sen: ", path, ": invalid value for property '", gd(key), "': ", e.what());
      return ERR_INVALID_DATA;
    }
    values.emplace_back(gd(key), gv);
  }
  name_ = newName;
  yamlBus_ = bus;
  for (const auto& [key, value]: values)
  {
    props_[StringName(key)] = value;
  }
  return OK;
}

void SenLocalObject::onPublished(uint32_t objectId)
{
  objectId_ = objectId;
  state_ = State::published;
  emit_signal("published");
}

void SenLocalObject::onPublishFailed(const String& error)
{
  state_ = State::idle;
  pending_.clear();
  UtilityFunctions::push_error("Sen: could not publish ", name_, " (", className_, "): ", error);
  emit_signal("publish_failed", error);
}

void SenLocalObject::onUnpublished()
{
  if (state_ == State::idle)
  {
    return;
  }
  state_ = State::idle;
  objectId_ = 0;
  pending_.clear();
  emit_signal("unpublished");
}

void SenLocalObject::onError(const String& error)
{
  UtilityFunctions::push_error("Sen: ", name_, ": ", error);
  emit_signal("error", error);
}

void SenLocalObject::onRemoteSet(const NtfRemoteSet& set)
{
  const auto* prop = findProperty(gd(set.property));
  const Variant value = toVariant(set.value, prop ? prop->getType().type() : nullptr);
  props_[gd(set.property)] = value;
  emit_signal("property_set_remotely", StringName(gd(set.property)), value);
}

void SenLocalObject::onMethodCall(const NtfMethodCall& call)
{
  auto* c = client();
  if (c == nullptr || !cls_)
  {
    return;
  }
  const String member = gd(call.member);

  Ref<SenMethodRequest> req;
  req.instantiate();

  if (call.isCheckedSet)
  {
    const auto* prop = findProperty(member);
    const Variant value = toVariant(call.args.at(0), prop ? prop->getType().type() : nullptr);
    req->setup(c, this, call, Array::make(value), nullptr);
    if (!validators_.has(member))
    {
      req->reply();
      return;
    }
    const Callable validator = validators_[member];
    const Variant verdict = validator.call(value);
    if (verdict.get_type() == Variant::STRING && !String(verdict).is_empty())
    {
      req->fail(verdict);
    }
    else if (verdict.get_type() == Variant::BOOL && !bool(verdict))
    {
      req->fail("value rejected for property '" + member + "'");
    }
    else
    {
      req->reply();
    }
    return;
  }

  const auto* method = (*cls_)->searchMethodByName(call.member);
  Array args;
  if (method != nullptr)
  {
    const auto mArgs = method->getArgs();
    for (size_t i = 0; i < call.args.size() && i < mArgs.size(); ++i)
    {
      args.push_back(toVariant(call.args[i], mArgs[i].type.type()));
    }
  }
  req->setup(c, this, call, args, method ? method->getReturnType().type() : nullptr);

  if (!handlers_.has(member))
  {
    req->fail("method '" + member + "' is not implemented in GDScript");
    return;
  }
  const Callable handler = handlers_[member];
  const Variant result = handler.call(req);
  if (req->is_done() || req->is_deferred())
  {
    return;
  }
  // a coroutine that awaited returns its state: it answers later through the request
  if (result.get_type() == Variant::OBJECT)
  {
    if (auto* o = Object::cast_to<Object>(result); o != nullptr && o->get_class() == "GDScriptFunctionState")
    {
      req->defer();
      return;
    }
  }
  req->reply(result);
}

Dictionary SenLocalObject::describe() const
{
  Dictionary d;
  d["name"] = name_;
  d["class"] = className_;
  d["bus"] = bus_;
  d["published"] = is_published();
  d["id"] = static_cast<int64_t>(objectId_);
  d["properties"] = props_.duplicate();
  d["implemented"] = handlers_.keys();
  return d;
}

PackedStringArray SenLocalObject::get_class_lineage() const
{
  PackedStringArray out;
  if (!cls_)
  {
    return out;
  }
  std::vector<const sen::ClassType*> todo {cls_->type()};
  while (!todo.empty())
  {
    const auto* c = todo.front();
    todo.erase(todo.begin());
    out.push_back(gd(c->getQualifiedName()));
    for (const auto& p: c->getParents())
    {
      todo.push_back(p.type());
    }
  }
  return out;
}

String SenLocalObject::_to_string() const { return "<SenLocalObject " + className_ + " '" + name_ + "'>"; }

bool SenLocalObject::_get(const StringName& name, Variant& ret) const
{
  if (props_.has(name) || findProperty(name) != nullptr)
  {
    ret = get_property(name);
    return true;
  }
  return false;
}

bool SenLocalObject::_set(const StringName& name, const Variant& value)
{
  if (props_.has(name) || findProperty(name) != nullptr)
  {
    set_property(name, value);
    return true;
  }
  return false;
}

void SenLocalObject::_get_property_list(List<PropertyInfo>* list) const
{
  Array keys = props_.keys();
  for (int64_t i = 0; i < keys.size(); ++i)
  {
    list->push_back(PropertyInfo(props_[keys[i]].get_type(), keys[i], PROPERTY_HINT_NONE, "", PROPERTY_USAGE_EDITOR));
  }
}

void SenLocalObject::_bind_methods()
{
  ClassDB::bind_static_method("SenLocalObject", D_METHOD("create", "sen_class", "name"), &SenLocalObject::create);
  ClassDB::bind_method(D_METHOD("get_sen_class"), &SenLocalObject::get_sen_class);
  ClassDB::bind_method(D_METHOD("set_sen_class", "sen_class"), &SenLocalObject::set_sen_class);
  ClassDB::bind_method(D_METHOD("get_name"), &SenLocalObject::get_name);
  ClassDB::bind_method(D_METHOD("set_name", "name"), &SenLocalObject::set_name);
  ClassDB::bind_method(D_METHOD("get_id"), &SenLocalObject::get_id);
  ClassDB::bind_method(D_METHOD("get_bus"), &SenLocalObject::get_bus);
  ClassDB::bind_method(D_METHOD("is_published"), &SenLocalObject::is_published);
  ClassDB::bind_method(D_METHOD("set_property", "name", "value"), &SenLocalObject::set_property);
  ClassDB::bind_method(D_METHOD("get_property", "name"), &SenLocalObject::get_property);
  ClassDB::bind_method(D_METHOD("get_properties"), &SenLocalObject::get_properties);
  ClassDB::bind_method(D_METHOD("emit_event", "name", "args", "now"), &SenLocalObject::emit_event, DEFVAL(Array()),
                       DEFVAL(false));
  ClassDB::bind_method(D_METHOD("implement", "method", "handler"), &SenLocalObject::implement);
  ClassDB::bind_method(D_METHOD("set_validator", "property", "validator"), &SenLocalObject::set_validator);
  ClassDB::bind_method(D_METHOD("unpublish"), &SenLocalObject::unpublish);
  ClassDB::bind_method(D_METHOD("load_yaml", "path"), &SenLocalObject::load_yaml);
  ClassDB::bind_method(D_METHOD("get_yaml_bus"), &SenLocalObject::get_yaml_bus);
  ClassDB::bind_static_method("SenLocalObject", D_METHOD("read_yaml", "path"), &SenLocalObject::read_yaml);
  ClassDB::bind_method(D_METHOD("describe"), &SenLocalObject::describe);
  ClassDB::bind_method(D_METHOD("get_class_lineage"), &SenLocalObject::get_class_lineage);

  ADD_PROPERTY(PropertyInfo(Variant::STRING, "sen_class"), "set_sen_class", "get_sen_class");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "name"), "set_name", "get_name");
  ADD_PROPERTY(PropertyInfo(Variant::INT, "id"), "", "get_id");
  ADD_PROPERTY(PropertyInfo(Variant::STRING, "bus"), "", "get_bus");

  ADD_SIGNAL(MethodInfo("published"));
  ADD_SIGNAL(MethodInfo("publish_failed", PropertyInfo(Variant::STRING, "error")));
  ADD_SIGNAL(MethodInfo("unpublished"));
  ADD_SIGNAL(MethodInfo("error", PropertyInfo(Variant::STRING, "message")));
  ADD_SIGNAL(MethodInfo("property_set_remotely",
                        PropertyInfo(Variant::STRING_NAME, "name"),
                        PropertyInfo(Variant::NIL, "value", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NIL_IS_VARIANT)));
}

}  // namespace godot_sen

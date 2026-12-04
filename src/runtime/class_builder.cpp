#include "runtime/class_builder.h"

#include "runtime/generic_remote_object.h"
#include "runtime/scripted_object.h"

#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"

#include <mutex>
#include <set>
#include <stdexcept>

namespace godot_sen
{

namespace
{
std::mutex& registryMutex()
{
  static std::mutex m;
  return m;
}
std::set<const sen::ClassType*>& ours()
{
  static std::set<const sen::ClassType*> s;
  return s;
}

sen::CallableSpec callableSpec(const sen::Callable& c)
{
  sen::CallableSpec spec;
  spec.name = std::string(c.getName());
  spec.description = std::string(c.getDescription());
  const auto args = c.getArgs();
  spec.args.assign(args.begin(), args.end());
  spec.transportMode = c.getTransportMode();
  return spec;
}

sen::MethodSpec methodSpec(const sen::Method& m)
{
  return {callableSpec(m), m.getReturnType(), m.getConstness(), m.getPropertyRelation(), m.getDeferred(),
          m.getLocalOnly()};
}
}  // namespace

sen::ConstTypeHandle<sen::ClassType> withProxyMakers(const sen::ClassType& cls)
{
  constexpr auto own = sen::ClassType::SearchMode::doNotIncludeParents;

  sen::ClassSpec spec;
  spec.name = std::string(cls.getName());
  spec.qualifiedName = std::string(cls.getQualifiedName());
  spec.description = std::string(cls.getDescription());
  spec.isInterface = cls.isInterface();
  spec.isAbstract = cls.isAbstract();
  spec.parents = cls.getParents();
  for (const auto& p: cls.getProperties(own))
  {
    spec.properties.emplace_back(std::string(p->getName()), std::string(p->getDescription()), p->getType(),
                                 p->getCategory(), p->getTransportMode(), p->getCheckedSet(), p->getTags());
  }
  for (const auto& m: cls.getMethods(own))
  {
    spec.methods.push_back(methodSpec(*m));
  }
  for (const auto& e: cls.getEvents(own))
  {
    sen::EventSpec es {};
    es.callableSpec = callableSpec(*e);
    spec.events.push_back(std::move(es));
  }
  if (const auto* ctor = cls.getConstructor())
  {
    spec.constructor = methodSpec(*ctor);
  }
  spec.remoteProxyMaker = [](sen::impl::RemoteObjectInfo&& info) -> std::shared_ptr<sen::impl::RemoteObject>
  { return std::make_shared<remote::GenericRemoteObject>(std::move(info)); };
  spec.localProxyMaker = [](sen::NativeObject* instance,
                            const std::string& prefix) -> std::shared_ptr<sen::impl::NativeObjectProxy>
  {
    auto* owner = dynamic_cast<ScriptedObject*>(instance);
    if (owner == nullptr)
    {
      throw std::logic_error("class built at runtime instantiated by a non-scripted object");
    }
    return std::make_shared<ScriptedObjectProxy>(owner, prefix);
  };

  auto result = sen::ClassType::make(spec);
  if (result->getHash() != cls.getHash())
  {
    throw std::runtime_error("rebuilding class " + spec.qualifiedName + " changed its hash (" +
                             std::to_string(cls.getHash().get()) + " -> " + std::to_string(result->getHash().get()) +
                             ")");
  }
  std::lock_guard lock(registryMutex());
  ours().insert(result.type());
  return result;
}

bool hasScriptedProxyMakers(const sen::ClassType& cls)
{
  std::lock_guard lock(registryMutex());
  return ours().count(&cls) != 0;
}

}  // namespace godot_sen

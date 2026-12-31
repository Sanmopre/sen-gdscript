#include "api/sen_call.h"
#include "api/sen_client.h"
#include "api/sen_local_object.h"
#include "api/sen_object.h"
#include "api/sen_subscription.h"
#include "codegen/sen_codegen.h"
#include "entities/sen_entity_states.h"

#include <gdextension_interface.h>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

namespace
{

void initializeModule(ModuleInitializationLevel level)
{
  if (level != MODULE_INITIALIZATION_LEVEL_SCENE)
  {
    return;
  }
  GDREGISTER_CLASS(godot_sen::SenCall);
  GDREGISTER_CLASS(godot_sen::SenObject);
  GDREGISTER_CLASS(godot_sen::SenMethodRequest);
  GDREGISTER_CLASS(godot_sen::SenLocalObject);
  GDREGISTER_CLASS(godot_sen::SenSubscription);
  GDREGISTER_CLASS(godot_sen::SenClient);
  GDREGISTER_CLASS(godot_sen::SenCodegen);
  GDREGISTER_CLASS(godot_sen::SenEntityStates);
}

void uninitializeModule(ModuleInitializationLevel level)
{
  if (level != MODULE_INITIALIZATION_LEVEL_SCENE)
  {
    return;
  }
}

}  // namespace

extern "C"
{
  GDExtensionBool GDE_EXPORT godot_sen_library_init(GDExtensionInterfaceGetProcAddress getProcAddress,
                                                    GDExtensionClassLibraryPtr library,
                                                    GDExtensionInitialization* initialization)
  {
    GDExtensionBinding::InitObject init(getProcAddress, library, initialization);
    init.register_initializer(initializeModule);
    init.register_terminator(uninitializeModule);
    init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
  }
}

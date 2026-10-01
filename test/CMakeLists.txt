find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(NAME gdgen_stl_every_kind
         COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_generated.py $<TARGET_FILE:sen-gdgen>
                 ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/every_kind.stl ${CMAKE_CURRENT_BINARY_DIR}/every_kind
)

# Parse-checks the generated scripts in a real Godot. GODOT_EXECUTABLE overrides the lookup.
find_program(GODOT_EXECUTABLE NAMES godot godot4)
if(GODOT_EXECUTABLE)
  add_test(NAME gdgen_godot_loads
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/check_in_godot.sh ${GODOT_EXECUTABLE} $<TARGET_FILE:sen-gdgen>
                   ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/every_kind.stl ${CMAKE_CURRENT_BINARY_DIR}/godot_check
  )
  add_test(NAME addon_menu_generates
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/check_plugin.sh ${GODOT_EXECUTABLE} ${PROJECT_BINARY_DIR}
                   ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/every_kind.stl ${CMAKE_CURRENT_BINARY_DIR}/plugin_check
  )
  # Against a real Sen: needs a `sen` built with the jsonrpc component and the animals example,
  # whose package Sen must be able to load (SEN_LIVE_ENV can put it on the library path).
  set(SEN_LIVE_EXECUTABLE "" CACHE FILEPATH "sen binary with jsonrpc and the animals example, for the live test")
  set(SEN_LIVE_ANIMALS_STL "" CACHE PATH "Directory of the animals example's STL files, for the live test")
  set(SEN_LIVE_ENV "" CACHE STRING "Environment for the Sen process in the live test, as VAR=value;VAR=value")
  if(SEN_LIVE_EXECUTABLE AND SEN_LIVE_ANIMALS_STL)
    add_test(NAME client_live_animals
             COMMAND ${CMAKE_COMMAND} -E env ${SEN_LIVE_ENV} ${CMAKE_CURRENT_SOURCE_DIR}/live/check_live.sh
                     ${GODOT_EXECUTABLE} $<TARGET_FILE:sen-gdgen> ${SEN_LIVE_EXECUTABLE} ${SEN_LIVE_ANIMALS_STL}
                     ${CMAKE_CURRENT_BINARY_DIR}/live_check
    )
  endif()
else()
  message(STATUS "Godot not found; skipping the in-Godot test. Set GODOT_EXECUTABLE to enable it.")
endif()

# FOM input goes through Sen's own parser; this only checks the generator accepts what it returns.
# Needs the standard FOM data, so it runs only where STD_FOM_PATH points at it.
if(DEFINED ENV{STD_FOM_PATH} AND EXISTS "$ENV{STD_FOM_PATH}/rpr")
  add_test(NAME gdgen_fom_rpr
           COMMAND sen-gdgen fom -d $ENV{STD_FOM_PATH}/rpr $ENV{STD_FOM_PATH}/mapping -m
                   $ENV{STD_FOM_PATH}/mapping/mapping.xml -o ${CMAKE_CURRENT_BINARY_DIR}/fom_rpr
  )
endif()

# Sen's CMake config does not put its shared libraries on the loader path for us.
get_target_property(_sen_core_location sen::core IMPORTED_LOCATION_RELEASE)
if(_sen_core_location)
  get_filename_component(_sen_lib_dir ${_sen_core_location} DIRECTORY)
  set_property(TEST gdgen_stl_every_kind PROPERTY ENVIRONMENT "LD_LIBRARY_PATH=${_sen_lib_dir}")
  foreach(_test gdgen_fom_rpr gdgen_godot_loads)
    if(TEST ${_test})
      set_property(TEST ${_test} PROPERTY ENVIRONMENT "LD_LIBRARY_PATH=${_sen_lib_dir}")
    endif()
  endforeach()
endif()

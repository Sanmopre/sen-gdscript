set(_templates
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/header.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/identity.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/class_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/struct_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/enum_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/variant_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/sequence_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/optional_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/quantity_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/alias_type.gd.j2
    ${CMAKE_CURRENT_SOURCE_DIR}/templates/registry.gd.j2
)
set(_embedded_header ${CMAKE_CURRENT_BINARY_DIR}/include/embedded_templates.h)

add_custom_command(
  OUTPUT ${_embedded_header}
  COMMAND ${CMAKE_COMMAND} "-DOUTPUT=${_embedded_header}" "-DTEMPLATES=${_templates}" -P
          ${PROJECT_SOURCE_DIR}/cmake/embed_templates.cmake
  DEPENDS ${_templates} ${PROJECT_SOURCE_DIR}/cmake/embed_templates.cmake
  COMMENT "Embedding GDScript templates"
  VERBATIM
)

# The generator logic is a library so tests can drive it without going through the CLI.
add_library(sen_gdgen_lib STATIC src/gd_generator.cpp src/gd_generator.h src/naming.cpp src/naming.h
                                 ${_embedded_header}
)
target_include_directories(sen_gdgen_lib PUBLIC src PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/include)
target_link_libraries(sen_gdgen_lib PUBLIC sen::core PRIVATE pantor::inja nlohmann_json::nlohmann_json)

add_executable(sen-gdgen src/main.cpp src/cli_input.cpp src/cli_input.h)
target_link_libraries(sen-gdgen PRIVATE sen_gdgen_lib CLI11::CLI11 nlohmann_json::nlohmann_json)

# Installed next to Sen's libcore inside the addon, so it runs with no Sen install on the machine.
set_target_properties(sen-gdgen PROPERTIES INSTALL_RPATH "$ORIGIN")
install(TARGETS sen-gdgen RUNTIME DESTINATION ${SEN_GODOT_ADDON_BIN_DIR})
install(FILES $<TARGET_FILE:sen::core> DESTINATION ${SEN_GODOT_ADDON_BIN_DIR})
# libcore is Sen's (Apache-2.0) and statically carries its third-party dependencies.
install(FILES ${SEN_INSTALL_DIR}/LICENSE.txt DESTINATION ${SEN_GODOT_ADDON_BIN_DIR} RENAME SEN_LICENSE.txt)
install(DIRECTORY ${SEN_INSTALL_DIR}/foss_licenses/ DESTINATION ${SEN_GODOT_ADDON_BIN_DIR}/foss_licenses)

cmake_minimum_required(VERSION 3.24)
project(godot_sen LANGUAGES CXX)

# Prebuilt Sen release (headers, libs, runtime), from https://github.com/airbus/sen/releases.
# Windows: must be built with the same MSVC toolset as this project (14.44 for Sen 0.7.2).
# Linux: must be built with a compatible GCC (12.x for Sen 0.7.2).
set(SEN_RELEASE_DIR "$ENV{SEN_RELEASE_DIR}" CACHE PATH "Root of the prebuilt Sen release")
find_path(SEN_CONFIG_DIR sen-config.cmake
  PATHS "${SEN_RELEASE_DIR}/cmake/sen" "${SEN_RELEASE_DIR}/lib/cmake/sen"
  NO_DEFAULT_PATH)
if(NOT SEN_CONFIG_DIR)
  message(FATAL_ERROR "Set SEN_RELEASE_DIR to the Sen release root (got '${SEN_RELEASE_DIR}')")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# One library serves the editor and both export templates.
set(GODOTCPP_TARGET "editor" CACHE STRING "" FORCE)
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "" FORCE)
set(GODOTCPP_DISABLE_EXCEPTIONS OFF CACHE BOOL "" FORCE)
if(MSVC)
  # Sen links the release dynamic CRT (/MD); everything here must match it.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" CACHE STRING "" FORCE)
  set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "" FORCE)
  set(GODOTCPP_DEBUG_CRT OFF CACHE BOOL "" FORCE)
else()
  # Sen passes STL objects across libraries: share libstdc++ with it.
  set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "" FORCE)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

list(APPEND CMAKE_PREFIX_PATH "${SEN_CONFIG_DIR}")
find_package(sen REQUIRED CONFIG)
add_subdirectory(extern/godot-cpp EXCLUDE_FROM_ALL)

file(GLOB_RECURSE GODOT_SEN_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_library(godot_sen SHARED ${GODOT_SEN_SOURCES})
target_include_directories(godot_sen PRIVATE src)
target_link_libraries(godot_sen PRIVATE godot::cpp sen::core sen::kernel sen::util)
if(WIN32)
  target_compile_definitions(godot_sen PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
  target_compile_options(godot_sen PRIVATE /W1 /EHsc /utf-8 /bigobj /permissive- /Zc:__cplusplus)
  target_link_options(godot_sen PRIVATE /DEBUG /OPT:REF /OPT:ICF)
else()
  # Find the Sen libraries next to libgodot_sen.so, in the addon and in an export.
  set_target_properties(godot_sen PROPERTIES
    BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN" BUILD_WITH_INSTALL_RPATH ON)
  # No -fvisibility=hidden: Sen's headers carry no visibility attributes, so hiding would give Sen's classes
  # (e.g. sen::kernel::Component) private type_info copies in libgodot_sen.so, and dynamic_cast across the
  # library boundary fails (std::bad_cast when the kernel starts).
  target_link_options(godot_sen PRIVATE -Wl,--no-undefined)
endif()

# Install the extension and the Sen runtime it needs into the addon.
set(ADDON_BIN "${CMAKE_CURRENT_SOURCE_DIR}/project/addons/godot_sen/bin" CACHE PATH "Where the extension and the Sen runtime are copied")
add_custom_command(TARGET godot_sen POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "${ADDON_BIN}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:godot_sen>" "${ADDON_BIN}/")
if(WIN32)
  add_custom_command(TARGET godot_sen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_PDB_FILE:godot_sen>" "${ADDON_BIN}/")
  set(SEN_RUNTIME_FILES core.dll kernel.dll util.dll spdlog.dll ether.dll)
  set(SEN_RUNTIME_DIR "${SEN_RELEASE_DIR}/bin")
else()
  # Copied under their SONAMEs (what the dynamic loader looks for), not the unversioned symlinks.
  set(SEN_RUNTIME_FILES libcore.so.0.7.2 libkernel.so.0.7.2 libutil.so.0.7.2 libspdlog.so.1.17 libether.so)
  set(SEN_RUNTIME_DIR "${SEN_RELEASE_DIR}/lib")
endif()
foreach(lib ${SEN_RUNTIME_FILES})
  # copy (not copy_if_different) follows symlinks, so libspdlog.so.1.17 becomes a real file.
  add_custom_command(TARGET godot_sen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy "${SEN_RUNTIME_DIR}/${lib}" "${ADDON_BIN}/${lib}")
endforeach()

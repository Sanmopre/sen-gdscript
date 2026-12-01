cmake_minimum_required(VERSION 3.24)
project(godot_sen LANGUAGES CXX)

# Prebuilt Sen release (headers, libs, dlls). Must be built with the same MSVC toolset as this project.
set(SEN_RELEASE_DIR "$ENV{SEN_RELEASE_DIR}" CACHE PATH "Root of the prebuilt Sen release")
if(NOT EXISTS "${SEN_RELEASE_DIR}/cmake/sen/sen-config.cmake")
  message(FATAL_ERROR "Set SEN_RELEASE_DIR to the Sen release root (got '${SEN_RELEASE_DIR}')")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Sen links the release dynamic CRT (/MD); everything here must match it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" CACHE STRING "" FORCE)
set(GODOTCPP_USE_STATIC_CPP OFF CACHE BOOL "" FORCE)
set(GODOTCPP_DEBUG_CRT OFF CACHE BOOL "" FORCE)
set(GODOTCPP_DISABLE_EXCEPTIONS OFF CACHE BOOL "" FORCE)
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "" FORCE)
set(GODOTCPP_TARGET "editor" CACHE STRING "" FORCE)

list(APPEND CMAKE_PREFIX_PATH "${SEN_RELEASE_DIR}/cmake/sen")
find_package(sen REQUIRED CONFIG)
add_subdirectory(extern/godot-cpp EXCLUDE_FROM_ALL)

file(GLOB_RECURSE GODOT_SEN_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_library(godot_sen SHARED ${GODOT_SEN_SOURCES})
target_include_directories(godot_sen PRIVATE src)
target_link_libraries(godot_sen PRIVATE godot::cpp sen::core sen::kernel)
target_compile_definitions(godot_sen PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if(MSVC)
  target_compile_options(godot_sen PRIVATE /W1 /EHsc /utf-8 /bigobj /permissive- /Zc:__cplusplus)
  target_link_options(godot_sen PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# Install the extension and the Sen runtime it needs into the addon.
set(ADDON_BIN "${CMAKE_CURRENT_SOURCE_DIR}/project/addons/godot_sen/bin")
add_custom_command(TARGET godot_sen POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "${ADDON_BIN}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:godot_sen>" "$<TARGET_PDB_FILE:godot_sen>" "${ADDON_BIN}/")
foreach(dll core kernel util spdlog ether)
  add_custom_command(TARGET godot_sen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SEN_RELEASE_DIR}/bin/${dll}.dll" "${ADDON_BIN}/")
endforeach()

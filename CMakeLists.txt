cmake_minimum_required(VERSION 3.25)
project(sen-godot CXX)

set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SEN_GODOT_BUILD_TESTS "Build the sen-godot tests" ON)

find_package(sen REQUIRED CONFIG)
find_package(CLI11 REQUIRED CONFIG)
find_package(inja REQUIRED CONFIG)
find_package(nlohmann_json REQUIRED CONFIG)

# `cmake --install` lays out a ready-to-copy Godot addon: addons/sen with the generator inside.
# Only Linux x86_64 is packaged so far.
set(SEN_GODOT_ADDON_BIN_DIR addons/sen/bin/linux.x86_64)

add_subdirectory(generator)

install(DIRECTORY addons/sen/ DESTINATION addons/sen PATTERN "bin" EXCLUDE)
# Keeps Godot from scanning (and exporting) the native binaries.
install(FILES addons/sen/bin/.gdignore DESTINATION addons/sen/bin)

if(SEN_GODOT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

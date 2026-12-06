#!/usr/bin/env bash
# Builds the extension into project/addons/godot_sen/bin (Linux).
# Requires: SEN_RELEASE_DIR (Sen Linux release, e.g. sen-0.7.2-x86_64-linux-gnu-12.3.0-release),
# GCC 12 (the compiler Sen 0.7.2 was built with; override with CC/CXX), CMake 3.24+ and Ninja.
set -euo pipefail
cd "$(dirname "$0")"
export CC="${CC:-gcc-12}" CXX="${CXX:-g++-12}"
if [ ! -f build/build.ninja ]; then
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
fi
cmake --build build "$@"

#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
cmake --preset conan-clang-release
cmake --build --preset conan-clang-release

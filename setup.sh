#!/usr/bin/env bash
# Installs the Conan dependencies into build/. Matches the Sen binary already in the local
# cache (clang profile, basic mode); change both together when bumping Sen.
set -euo pipefail
cd "$(dirname "$0")"
conan install . --profile=sen_clang --build=missing -o 'sen/*:mode=basic' --output-folder=build

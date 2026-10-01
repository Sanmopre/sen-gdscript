#!/usr/bin/env bash
# Builds sen-gdgen and packs the addon into dist/sen-godot-<version>-linux.x86_64.zip.
# The zip holds one top-level folder, as the Godot Asset Library installer expects;
# users who install by hand copy its addons/ folder into their project.
set -euo pipefail
cd "$(dirname "$0")/.."

cmake --build --preset conan-clang-release

version=$(sed -n 's/^version="\(.*\)"/\1/p' addons/sen/plugin.cfg)
name="sen-godot-${version}-linux.x86_64"
stage="dist/stage/${name}"

rm -rf dist/stage "dist/${name}.zip"
cmake --install build --prefix "${stage}"
strip "${stage}/addons/sen/bin/linux.x86_64/sen-gdgen" "${stage}/addons/sen/bin/linux.x86_64/libcore.so.0.0.0"
cp README.md LICENSE "${stage}/"
# The Asset Library installs only addons/sen, so the licence travels inside it too.
cp LICENSE "${stage}/addons/sen/"

(cd dist/stage && zip -qr "../${name}.zip" "${name}")
rm -rf dist/stage
echo "dist/${name}.zip"

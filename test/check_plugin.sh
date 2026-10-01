#!/usr/bin/env bash
# Installs the addon as it ships (cmake --install) into a fresh project, then has the editor run
# Sen > Generate bindings on the fixture. Runs without Sen on the loader path, so it also proves
# the bundled generator is self-contained.
# Usage: check_plugin.sh <godot> <build-dir> <fixture.stl> <work-dir>
set -euo pipefail
godot=$1 build=$2 fixture=$3 work=$4
here=$(cd "$(dirname "$0")" && pwd)

rm -rf "$work"
mkdir -p "$work"
cmake --install "$build" --prefix "$work" > /dev/null
# What the Asset Library's zip extraction does to the binary.
chmod -x "$work/addons/sen/bin/linux.x86_64/sen-gdgen"
cp -r "$here/plugin/menu_test" "$work/addons/"
cat > "$work/project.godot" <<CFG
config_version=5

[application]

config/name="sen plugin check"

[editor_plugins]

enabled=PackedStringArray("res://addons/sen/plugin.cfg", "res://addons/menu_test/plugin.cfg")

[sen]

generator/stl_files=PackedStringArray("$fixture")
CFG

output=$(env -u LD_LIBRARY_PATH timeout 120 "$godot" --headless --editor --path "$work" 2>&1 || true)
grep -E 'MENU_TEST|SCRIPT ERROR' <<< "$output" || true
grep -q '^MENU_TEST: OK' <<< "$output"

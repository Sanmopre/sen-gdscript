#!/bin/sh
# Generates res://sen_types/examples from the test-env STL files and compile-checks it.
. "$(dirname "$0")/common.sh"
PK="$ROOT/test-env/packages"
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
"$GODOT" --headless --path "$PROJECT" -s res://addons/godot_sen/tools/generate.gd -- \
  --stl "$PK/shapes/stl/shapes.stl" --stl "$PK/shapes/stl/shape_listener.stl" --stl "$PK/calculators/stl/calculator.stl" \
  --include "$PK/shapes" --out res://sen_types/examples 2>&1 | tail -n +2
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
"$GODOT" --headless --path "$PROJECT" -s res://addons/godot_sen/tools/check_scripts.gd -- res://sen_types 2>&1 | grep -E "Parse Error|FAILED|checked"

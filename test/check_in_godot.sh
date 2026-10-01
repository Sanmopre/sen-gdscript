#!/usr/bin/env bash
# Loads every script sen-gdgen generates for the fixture in a real Godot, so a parse error in the
# templates fails here rather than in a user's project, then round-trips wire values through them.
# Usage: check_in_godot.sh <godot> <sen-gdgen> <fixture.stl> <work-dir>
set -euo pipefail
godot=$1 gdgen=$2 fixture=$3 work=$4

rm -rf "$work"
mkdir -p "$work"
# The warnings a user is most likely to have turned on fail the check, so generated code stays
# clean under them.
cat > "$work/project.godot" <<'CFG'
config_version=5

[application]

config/name="sen-gdgen check"

[debug]

gdscript/warnings/unused_variable=2
gdscript/warnings/unused_local_constant=2
gdscript/warnings/unused_private_class_variable=2
gdscript/warnings/unused_parameter=2
gdscript/warnings/unused_signal=2
gdscript/warnings/shadowed_variable=2
gdscript/warnings/shadowed_variable_base_class=2
gdscript/warnings/shadowed_global_identifier=2
gdscript/warnings/unreachable_code=2
gdscript/warnings/int_as_enum_without_cast=2
gdscript/warnings/int_as_enum_without_match=2
gdscript/warnings/narrowing_conversion=2
gdscript/warnings/confusable_local_declaration=2
gdscript/warnings/inference_on_variant=2
gdscript/warnings/enum_variable_without_default=2
CFG
cp "$(dirname "$0")/godot_check.gd" "$work/"
# Generated classes build on the addon's runtime scripts.
mkdir -p "$work/addons/sen"
cp -r "$(dirname "$0")/../addons/sen/runtime" "$work/addons/sen/"
"$gdgen" stl "$fixture" -o "$work/gen" > /dev/null

# The editor pass registers the generated class_names; the script then loads every one.
timeout 120 "$godot" --headless --editor --quit --path "$work" > /dev/null 2>&1
output=$(timeout 60 "$godot" --headless --path "$work" -s res://godot_check.gd 2>&1)
echo "$output"
if grep -q -E 'SCRIPT ERROR|Parse Error' <<< "$output"; then
  exit 1
fi
grep -q '^OK:' <<< "$output"

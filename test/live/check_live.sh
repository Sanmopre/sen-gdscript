#!/usr/bin/env bash
# Runs the Godot client against a real Sen: generates bindings for Sen's animals example, starts a
# Sen process serving it over jsonrpc, and has a headless Godot connect, read, call and listen.
# Usage: check_live.sh <godot> <sen-gdgen> <sen> <animals-stl-dir> <work-dir> [port]
set -euo pipefail
godot=$1 gdgen=$2 sen=$3 stl=$4 work=$5 port=${6:-18080}
here=$(cd "$(dirname "$0")" && pwd)

rm -rf "$work"
mkdir -p "$work/addons/sen"
cp -r "$here/../../addons/sen/runtime" "$work/addons/sen/"
cp "$here/live_check.gd" "$work/"
sed "s/@PORT@/$port/" "$here/animals.yaml" > "$work/animals.yaml"
printf 'config_version=5\n\n[application]\n\nconfig/name="sen live check"\n' > "$work/project.godot"
"$gdgen" stl "$stl"/*.stl -i "$stl" -o "$work/gen" > /dev/null

"$sen" run "$work/animals.yaml" > "$work/sen.log" 2>&1 &
sen_pid=$!
trap 'kill $sen_pid 2> /dev/null || true; wait $sen_pid 2> /dev/null || true' EXIT

timeout 120 "$godot" --headless --editor --quit --path "$work" > /dev/null 2>&1
output=$(SEN_URL="ws://127.0.0.1:$port" timeout 60 "$godot" --headless --path "$work" -s res://live_check.gd 2>&1 || true)
echo "$output"
if grep -q -E 'SCRIPT ERROR|Parse Error' <<< "$output"; then
  exit 1
fi
grep -q '^OK:' <<< "$output"

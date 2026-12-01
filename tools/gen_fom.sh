#!/bin/sh
# Generates res://sen_types/fom from HLA FOM directories and compile-checks it.
# Usage: gen_fom.sh <fom dir>... [--mapping <xml>]...
. "$(dirname "$0")/common.sh"
ARGS=""
while [ $# -gt 0 ]; do
  case "$1" in
    --mapping) ARGS="$ARGS --mapping $2"; shift 2 ;;
    *) ARGS="$ARGS --fom-dir $1"; shift ;;
  esac
done
[ -n "$ARGS" ] || { echo "usage: gen_fom.sh <fom dir>... [--mapping <xml>]..."; exit 2; }
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
"$GODOT" --headless --path "$PROJECT" -s res://addons/godot_sen/tools/generate.gd -- $ARGS --out res://sen_types/fom 2>&1 | grep -v deprecated | tail -n +2
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
"$GODOT" --headless --path "$PROJECT" -s res://addons/godot_sen/tools/check_scripts.gd -- res://sen_types 2>&1 | grep -E "Parse Error|FAILED|checked" | sort | uniq -c

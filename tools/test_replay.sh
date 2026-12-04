#!/bin/sh
# Replays a recording and runs project/tests/test_a400.gd (expects an rpr.Aircraft "A400M_GAF_1" and
# rpr.Expendables on bus ig.result). Needs tools/gen_fom.sh run with the RPR FOM.
# Usage: test_replay.sh <recording dir> [--fom=<FOM dir>]  (the latter also loads the FOM at runtime)
. "$(dirname "$0")/common.sh"
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1   # refresh the global class cache
"$ROOT/test-env/run_replay.sh" "${1:?usage: test_replay.sh <recording dir>}" > "${TMP:-/tmp}/sen_replay.log" 2>&1 &
PID=$!
sleep 3
timeout 200 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_a400.gd -- $2 2>&1
RC=$?
stop_tree $PID
exit $RC

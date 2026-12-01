#!/bin/sh
# Runs project/tests/test_bridge.gd against the test-env producer (shapes + calculators).
# Needs: test-env built, tools/gen_examples.sh run once.
. "$(dirname "$0")/common.sh"
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1   # refresh the global class cache
"$ROOT/test-env/run_producer.sh" > "${TMP:-/tmp}/sen_producer.log" 2>&1 &
PID=$!
sleep 3
timeout 120 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_bridge.gd 2>&1
RC=$?
stop_tree $PID
exit $RC

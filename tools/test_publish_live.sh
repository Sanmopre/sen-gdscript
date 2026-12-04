#!/bin/sh
# Publishing from GDScript, three ways:
#   1. in one process (publish + consume through the local proxy, network off)
#   2. across processes: a Godot producer publishes pubtest.Probe and calculators.Calculator (both types parsed at
#      runtime from STL); a Godot consumer that imports the *compiled* calculators package calls them over ether.
#   3. (with FOM_DIR set) typed implementations from the generated bases, see test_publish_typed.gd
# Needs: test-env built (for the compiled calculators package).
. "$(dirname "$0")/common.sh"
PK="$ROOT/test-env/packages"
BIN="$ROOT/test-env/build/bin"
T="${TMP:-/tmp}/sen_publish"
mkdir -p "$T"
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
export PATH="$SEN_RELEASE_DIR/bin:$PATH"
RC=0
echo "== 1. in-process"
timeout 90 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_publish.gd -- --mode=local > "$T/local.log" 2>&1 || RC=1
grep -E "PASS|FAIL|done" "$T/local.log"
echo "== 2. across processes (consumer uses the compiled calculators package)"
timeout 120 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_publish.gd -- --mode=producer --seconds=45 \
  --packages="$PK" > "$T/producer.log" 2>&1 &
PID=$!
sleep 6
PATH="$BIN:$PATH" timeout 90 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_publish.gd -- --mode=consumer \
  --bin="$BIN" > "$T/consumer.log" 2>&1
CRC=$?
grep -E "PASS|FAIL|remote class|class hash|done" "$T/consumer.log"
stop_tree $PID
echo "-- producer:"
grep -E "PASS|FAIL|ERROR|remote set" "$T/producer.log"
[ $CRC -eq 0 ] || RC=1
# 3. typed: generated <Class>Base subclasses (calculators + RPR Aircraft), consumed with the generated proxies.
#    Needs FOM_DIR (RPR FOM with base/ rpr/ netn/ link16/ mapping/) and gen_examples.sh + gen_fom.sh run.
if [ -n "$FOM_DIR" ]; then
  echo "== 3. typed (generated bases)"
  timeout 120 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_publish_typed.gd -- --packages="$PK"     --fom="$FOM_DIR" > "$T/typed.log" 2>&1 || RC=1
  grep -E "PASS|FAIL|done" "$T/typed.log"
fi
exit $RC

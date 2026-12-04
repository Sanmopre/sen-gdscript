#!/bin/sh
# Compares the hashes of the test-env types: compiled packages vs. parsed at runtime from STL vs. the classes of
# the objects a compiled producer publishes. Needs: test-env built.
. "$(dirname "$0")/common.sh"
PK="$ROOT/test-env/packages"
BIN="$ROOT/test-env/build/bin"
T="${TMP:-/tmp}/sen_hash"
mkdir -p "$T"
"$GODOT" --headless --path "$PROJECT" --import >/dev/null 2>&1
run_mode() {
  PATH="$BIN:$SEN_RELEASE_DIR/bin:$PATH" timeout 60 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_type_hash.gd \
    -- --mode="$1" --packages="$PK" --bin="$BIN" > "$T/$1.log" 2>&1
  grep '^HASH' "$T/$1.log" | sort > "$T/$1.txt"
}
run_mode compiled
run_mode runtime
run_mode both
run_mode bundled
"$ROOT/test-env/run_producer.sh" > "$T/producer.log" 2>&1 &
PID=$!
sleep 3
run_mode remote
stop_tree $PID
# FOM: the RPR FOM parsed at runtime vs. the classes in a recording (optional: FOM_DIR and RECORDING set)
if [ -n "$FOM_DIR" ] && [ -n "$RECORDING" ]; then
  PATH="$SEN_RELEASE_DIR/bin:$PATH" timeout 120 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_type_hash.gd     -- --mode=fom-runtime --fom="$FOM_DIR" > "$T/fom-runtime.log" 2>&1
  grep '^HASH' "$T/fom-runtime.log" | sort > "$T/fom-runtime.txt"
  "$ROOT/test-env/run_replay.sh" "$RECORDING" > "$T/replay.log" 2>&1 &
  PID=$!
  sleep 4
  timeout 90 "$GODOT" --headless --path "$PROJECT" -s res://tests/test_type_hash.gd -- --mode=fom-remote > "$T/fom-remote.log" 2>&1
  grep '^HASH' "$T/fom-remote.log" | sort > "$T/fom-remote.txt"
  stop_tree $PID
fi
compare() {
  echo "== $1"
  join -j 2 -o 1.2,1.3,2.3 "$T/$2.txt" "$T/$3.txt" | while read -r name a b; do
    if [ "$a" = "$b" ] && [ "$a" != 0 ]; then s=same; else s=DIFFERENT; fi
    printf '%-24s %-12s %-12s %s\n' "$name" "$a" "$b" "$s"
  done | tee -a "$T/table.txt"
}
: > "$T/table.txt"
compare "type: compiled vs runtime" compiled runtime
compare "type: compiled vs bundled sources (export)" compiled bundled
compare "class: compiled vs remote (producer)" compiled remote
compare "class: runtime vs remote (producer)" runtime remote
[ -s "$T/fom-remote.txt" ] && compare "FOM class: runtime vs recording" fom-runtime fom-remote
echo "== runtime types loaded on top of the compiled packages (conflicts are logged):"
grep -E "log\[|ERROR" "$T/both.log" | grep -v "bridge component running"
grep -q DIFFERENT "$T/table.txt" && exit 1
exit 0

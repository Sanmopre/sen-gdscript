#!/bin/sh
# Replays a Sen recording over ether. Usage: run_replay.sh <recording dir>
: "${SEN_RELEASE_DIR:?set SEN_RELEASE_DIR}"
REC="$(cd "${1:?usage: run_replay.sh <recording dir>}" && pwd -W 2>/dev/null || pwd)"
CFG="${TMP:-/tmp}/sen_replay_$$.yaml"
printf 'load:\n  - name: ether\n    group: 2\n  - name: replayer\n    autoOpen: %s\n    autoPlay: true\n    group: 3\n' "$REC" > "$CFG"
export PATH="$SEN_RELEASE_DIR/bin:$PATH"
exec "$SEN_RELEASE_DIR/bin/cli_run.exe" "$CFG"

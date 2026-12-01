# Shared settings for the tool scripts.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PROJECT="$ROOT/project"
: "${GODOT:?set GODOT to the Godot 4.7 executable}"
: "${SEN_RELEASE_DIR:?set SEN_RELEASE_DIR to the Sen release root}"
. "$ROOT/tools/proc_utils.sh"

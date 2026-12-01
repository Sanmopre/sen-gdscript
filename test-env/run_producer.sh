#!/bin/sh
# Publishes 2 shapes + 2 calculators on bus my.tutorial over ether.
HERE="$(cd "$(dirname "$0")" && pwd)"
: "${SEN_RELEASE_DIR:?set SEN_RELEASE_DIR}"
export PATH="$HERE/build/bin:$SEN_RELEASE_DIR/bin:$PATH"
exec "$SEN_RELEASE_DIR/bin/cli_run.exe" "$HERE/config/producer.yaml" "$@"

#!/bin/sh
# Run the host-side tests. Nothing here needs the cross toolchain or a device, so any
# CI can call this script instead of repeating the command.
#
#   tools/ci-test.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT="${TMPDIR:-/tmp}/freedom-radio-store-test"

cc -std=c11 -O2 -Wall -I"$ROOT/src" -o "$OUT" \
    "$ROOT/src/data/store.c" "$ROOT/src/data/json.c" "$ROOT/tools/test-store.c"

"$OUT"

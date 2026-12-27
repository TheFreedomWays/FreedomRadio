#!/bin/sh
# Freedom Radio cross build (Linux side; zig comes from the pip package "ziglang")
#
#   tools/fetch-deps.sh      once, for the freetype headers
#   build/build.sh [glibc]   default 2.41
#
# Output: build/out/freedom-radio (aarch64). Links only libc, libdl and libm;
# libfreetype and libmpv are dlopen()ed on the device, so nothing of theirs is linked.
set -eu

GLIBC="${1:-2.41}"
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
INC="$ROOT/tools/deps/freetype-include"

[ -f "$INC/ft2build.h" ] || {
    echo "missing freetype headers: $INC" >&2
    echo "run tools/fetch-deps.sh first" >&2
    exit 1
}

if [ -z "${ZIG:-}" ]; then
    ZIG=$(python3 -c 'import ziglang,os;print(os.path.join(os.path.dirname(ziglang.__file__),"zig"))') || true
fi
[ -x "${ZIG:-}" ] || {
    echo "zig not found: pip install ziglang, or set ZIG=/path/to/zig" >&2
    exit 1
}

mkdir -p "$ROOT/build/out"
set -- $(find "$ROOT/src" -name '*.c' | sort)
echo "build: aarch64-linux-gnu.$GLIBC, $# files"

# -g0 on purpose: debug sections carry the build machine's own directory into
# the release binary, which nobody needs on the device and everybody can read.
"$ZIG" cc -target "aarch64-linux-gnu.$GLIBC" -O2 -g0 -std=c11 -Wall -Wextra \
    -I"$ROOT/src" -I"$INC" -o "$ROOT/build/out/freedom-radio" "$@" -ldl -lm

ls -l "$ROOT/build/out/freedom-radio"

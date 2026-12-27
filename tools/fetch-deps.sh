#!/bin/sh
# Fetch the one build-time dependency: the freetype headers.
#
#   tools/fetch-deps.sh
#
# Freetype 2.14.3 is the series the device ships (libfreetype.so.6.20.6). Nothing is
# compiled and no aarch64 library is produced: the app dlopen()s the device's own copy
# at run time and only needs the headers to declare the few calls it uses.
#
# Output: tools/deps/freetype-include/ (not tracked)
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VER=VER-2-14-3
DST="$ROOT/tools/deps/freetype-include"

if [ -f "$DST/ft2build.h" ]; then
    echo "already there: $DST"
    exit 0
fi

mkdir -p "$ROOT/tools/deps"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

url="https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/$VER"
echo "fetching $url"
if command -v curl >/dev/null 2>&1; then
    curl -sL --max-time 180 -o "$TMP/ft.tar.gz" "$url"
else
    wget -q -T 180 -O "$TMP/ft.tar.gz" "$url"
fi

tar -xzf "$TMP/ft.tar.gz" -C "$TMP"
mkdir -p "$DST"
cp -R "$TMP"/freetype-*/include/. "$DST"/

echo "freetype headers -> $DST ($(find "$DST" -type f | wc -l) files)"

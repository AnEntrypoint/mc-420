#!/bin/sh
set -eu
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SMK="${1:?usage: web/signs/build.sh <checkout of AnEntrypoint/SMK-420> [clang]}"
CLANG="${2:-clang}"
SHEET="$(mktemp -d)"
trap 'rm -rf "$SHEET"' EXIT
FILES="instrument/screen/signs.h instrument/sound/curves.h"
git -C "$SMK" archive HEAD $FILES | tar -x -C "$SHEET"
"$CLANG" --target=wasm32 -Oz -nostdlib -ffreestanding -I "$SHEET/instrument/screen" -Wl,--no-entry -Wl,--strip-all -Wl,-z,stack-size=8192 -o "$HERE/signs.wasm" "$HERE/signs.c"
git -C "$SMK" log -1 --format=%H -- $FILES > "$HERE/signs.from"

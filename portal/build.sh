#!/bin/sh
set -eu
[ $# -ge 1 ] || { echo "usage: portal/build.sh <out> [extra compiler flags]" >&2; exit 2; }
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
OUT=$1
shift
${PORTAL_CXX:-g++} -std=c++20 -Os -Wall -Wextra -Wno-missing-field-initializers -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -I "$HERE" -I "$HERE/../src" "$@" -o "$OUT" "$HERE/main.cpp" -pthread

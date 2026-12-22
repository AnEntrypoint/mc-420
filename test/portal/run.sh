#!/bin/sh
set -eu
REPO="$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)"
OUT="${1:-$REPO/build/portal}"
mkdir -p "$OUT"
sh "$REPO/portal/build.sh" "$OUT/aloop-portal" -Werror
g++ -std=c++17 -O1 -Wall -Wextra -I "$REPO/src" -o "$OUT/simulator" "$REPO/test/portal/simulator.cpp" -pthread
node "$REPO/test/portal/protocol.mjs" "$OUT/aloop-portal" "$OUT/simulator" "$OUT/runs"

#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/link-bridge
mkdir -p "$OUT"
FLAGS="-std=c++17 -Wall -Wextra -Werror -pthread -Isrc -Itest/link-bridge/fake"
BRIDGE=src/link/link_bridge.cpp

without_aslr() {
    if command -v setarch >/dev/null 2>&1; then setarch "$(uname -m)" -R "$@"; else "$@"; fi
}

g++ -O2 $FLAGS -o "$OUT/snapshot-cell" test/link-bridge/snapshot-cell.cpp
"$OUT/snapshot-cell" --reference-double-buffer

g++ -O1 -g -Wno-tsan -fsanitize=thread $FLAGS -o "$OUT/snapshot-cell-tsan" test/link-bridge/snapshot-cell.cpp
without_aslr "$OUT/snapshot-cell-tsan"

for name in single-writer wake membership; do
    g++ -O1 -g -Wno-tsan -fsanitize=thread $FLAGS -o "$OUT/$name-tsan" "test/link-bridge/$name.cpp" $BRIDGE
    without_aslr "$OUT/$name-tsan"
done

g++ -O2 $FLAGS -o "$OUT/wake" test/link-bridge/wake.cpp $BRIDGE
"$OUT/wake" --measure-delay

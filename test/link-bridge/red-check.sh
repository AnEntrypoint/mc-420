#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BEFORE="$1"
OUT=build/link-bridge-before
mkdir -p "$OUT/link"
for f in link_bridge.h link_bridge.cpp loop_steering.h; do
    git show "$BEFORE:src/link/$f" > "$OUT/link/$f"
done

without_aslr() {
    if command -v setarch >/dev/null 2>&1; then setarch "$(uname -m)" -R "$@"; else "$@"; fi
}

g++ -O1 -g -std=c++17 -Wall -Wextra -Wno-tsan -fsanitize=thread -pthread -I"$OUT" -Itest/link-bridge/fake \
    -o "$OUT/single-writer-tsan" test/link-bridge/single-writer.cpp "$OUT/link/link_bridge.cpp"
if without_aslr "$OUT/single-writer-tsan"; then
    echo "red check broken: single-writer passes on the bridge from $BEFORE, which commits from the MIDI thread and double-buffers the snapshot"
    exit 1
fi
echo "red check: single-writer fails on the bridge from $BEFORE, as it must"

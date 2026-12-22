#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BEFORE="$1"
OUT=build/link-bridge-count
mkdir -p "$OUT/before/link"
for f in link_bridge.h link_bridge.cpp loop_steering.h; do
    git show "$BEFORE:src/link/$f" > "$OUT/before/link/$f"
done

instructions_per_call() {
    valgrind --tool=callgrind --callgrind-out-file="$1.callgrind" --toggle-collect='aloop::LinkBridge::audioRead() const' "$1" >/dev/null 2>&1
    total=$(callgrind_annotate "$1.callgrind" | awk '/PROGRAM TOTALS/ { gsub(",", "", $1); print $1 }')
    awk -v total="$total" 'BEGIN { printf "%.1f", total / 100000 }'
}

for cpu in cortex-a76 cortex-a72; do
    FLAGS="-std=c++17 -O3 -fno-math-errno -fno-trapping-math -mno-outline-atomics -mcpu=$cpu -pthread"
    g++ $FLAGS -Isrc -o "$OUT/after-$cpu" test/link-bridge/audio-read-bench.cpp src/link/link_bridge.cpp
    g++ $FLAGS -I"$OUT/before" -o "$OUT/before-$cpu" test/link-bridge/audio-read-bench.cpp "$OUT/before/link/link_bridge.cpp"
    before=$(instructions_per_call "$OUT/before-$cpu")
    after=$(instructions_per_call "$OUT/after-$cpu")
    echo "audioRead -mcpu=$cpu: $before instructions per call before ($BEFORE), $after after; one call per audio block"
done

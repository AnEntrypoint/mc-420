#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
MOUNT=${1:?usage: one-save-syncs.sh <mounted drive>}
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -pthread -I src -o "$OUT/one-save" test/performance-save/harness.cpp src/storage/performance_store.cpp src/storage/daw_projects.cpp \
  src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp src/control/apc_leds.cpp -lz || exit 1
strace -f -qq -e trace=syncfs,fsync,fdatasync,sync,sync_file_range,msync,rename,renameat,renameat2 -o "$OUT/trace" "$OUT/one-save" "$MOUNT" one-save > "$OUT/run.log" 2>&1
saved=$?
count() { grep -cE "^[0-9]+ +($1)\(" "$OUT/trace"; }
fail=0
check() { if [ "$2" = "$3" ]; then echo "one-save: $1: $2"; else echo "one-save: $1: $2, wanted $3"; fail=1; fi; }
check "the save" "$saved" 0
check "syncfs calls" "$(count syncfs)" 1
check "fsync calls" "$(count fsync)" 2
check "renames" "$(count 'rename|renameat|renameat2')" 1
check "other syncs" "$(count 'fdatasync|sync|sync_file_range|msync')" 0
[ "$fail" -eq 0 ] || { cat "$OUT/run.log"; cat "$OUT/trace"; }
rm -rf "$MOUNT/aloop-performances"
[ "$fail" -eq 0 ] && echo "one-save: PASS" || echo "one-save: FAIL"
exit "$fail"

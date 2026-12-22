#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BASE=${1:?usage: groove-ab.sh <base commit>}
OUT=build/groove-gate-ab
VALGRIND=${VALGRIND:-valgrind}
rm -rf "$OUT"
mkdir -p "$OUT/base"
git archive "$BASE" src/dsp test/groove-gate | tar -x -C "$OUT/base"
g++ -std=c++17 -O3 -mcpu=cortex-a53 -o "$OUT/base-groove" "$OUT/base/test/groove-gate/test.cpp"
g++ -std=c++17 -O3 -mcpu=cortex-a53 -o "$OUT/head-groove" test/groove-gate/test.cpp
perBlock() { refs=$("$VALGRIND" --tool=callgrind --callgrind-out-file=/dev/null "$1" block "$2" "$3" 20000 2>&1 | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g'); echo $(( refs / 20000 )); }
for setting in "0 1" "0 2" "0 3" "0 4" "2 3"; do
  set -- $setting
  echo "shuffle $1 gate $2: $(perBlock "$OUT/base-groove" "$1" "$2") instructions per 128-frame block before, $(perBlock "$OUT/head-groove" "$1" "$2") after"
done

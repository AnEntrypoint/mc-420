#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BASE=${1:?usage: loops-bench-ab.sh <base commit>}
OUT=build/loops-bench-ab
VALGRIND=${VALGRIND:-valgrind}
case "$(uname -m)" in
  x86_64) ARCH=${LOOPS_BENCH_ARCH:--march=x86-64-v2} ;;
  *) ARCH=${LOOPS_BENCH_ARCH:--mcpu=cortex-a53} ;;
esac
rm -rf "$OUT"
mkdir -p "$OUT/base"
git archive "$BASE" src/dsp tools/efficiency | tar -x -C "$OUT/base"
build() { g++ -O3 -fno-math-errno -fno-trapping-math $ARCH -std=c++17 -o "$2" "$1/tools/efficiency/loops-bench.cpp" "$1/src/dsp/loop_engine.cpp" "$1/src/dsp/sample_pool.cpp"; }
build "$OUT/base" "$OUT/base-bench"
build . "$OUT/head-bench"
perBlock() { few=$("$VALGRIND" --tool=callgrind --callgrind-out-file=/dev/null "$1" "$2" 1000 2>&1 | awk '/Collected/ { print $NF }'); many=$("$VALGRIND" --tool=callgrind --callgrind-out-file=/dev/null "$1" "$2" 3000 2>&1 | awk '/Collected/ { print $NF }'); echo $(( (many - few) / 2000 )); }
hashOf() { awk '{ gsub(",", "", $4); print $4 }'; }
differ=0
for scene in steady shuffle busy; do
  baseHash=$("$OUT/base-bench" "$scene" 12000 hash | hashOf)
  sameInputHash=$(LOOPS_BENCH_FLOAT_PHASE=1 "$OUT/head-bench" "$scene" 12000 hash | hashOf)
  doubleLine=$("$OUT/head-bench" "$scene" 12000 hash)
  baseCount=$(perBlock "$OUT/base-bench" "$scene")
  headCount=$(perBlock "$OUT/head-bench" "$scene")
  verdict=identical
  [ "$baseHash" = "$sameInputHash" ] || { verdict=DIFFERENT; differ=1; }
  echo "$scene: $baseCount instructions per block before, $headCount after; output with the float-rounded phase $verdict ($baseHash / $sameInputHash); with the double phase: $doubleLine"
done
[ "$differ" = 0 ] && echo "loops-bench-ab: PASS" || { echo "loops-bench-ab: FAIL"; exit 1; }

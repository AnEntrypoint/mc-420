#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/efficiency
VALGRIND=${VALGRIND:-valgrind}
case "$(uname -m)" in
  x86_64) ARCH=${LOOPS_BENCH_ARCH:--march=x86-64-v2} ;;
  *) ARCH=${LOOPS_BENCH_ARCH:--mcpu=cortex-a53} ;;
esac
mkdir -p "$OUT"
g++ -O3 -fno-math-errno -fno-trapping-math $ARCH -std=c++17 -Wall -Wextra -Werror -o "$OUT/loops-bench" tools/efficiency/loops-bench.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
count() { "$VALGRIND" --tool=callgrind --callgrind-out-file="$OUT/loops.$1.$2" "$OUT/loops-bench" "$1" "$2" 2>&1 | awk '/Collected/ { print $NF }'; }
for scene in steady shuffle busy; do
  few=$(count "$scene" 1000)
  many=$(count "$scene" 3000)
  echo "$scene: $(( (many - few) / 2000 )) instructions per block, $("$OUT/loops-bench" "$scene" 12000 hash)"
done

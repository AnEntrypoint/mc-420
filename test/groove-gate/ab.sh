#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
base=${1:?usage: test/groove-gate/ab.sh <base commit> [frames] [blocks]}
frames=${2:-64}
blocks=${3:-12000}
out=build/groove-gate-ab
valgrind=${VALGRIND:-valgrind}
rm -rf "$out"
mkdir -p "$out/base/test/groove-gate"
git archive "$base" src/dsp | tar -x -C "$out/base"
cp test/groove-gate/test.cpp "$out/base/test/groove-gate/head-harness.cpp"
instructions() {
  "$valgrind" --tool=callgrind --callgrind-out-file=/dev/null "$@" 2>&1 > /dev/null | sed -n 's/.*refs: *//p' | tr -d , | tail -n 1
}
perBlock() {
  full=$(instructions "$1" bench "$2" "$3" "$4" "$frames" "$blocks")
  echo $(( (full - $5) / blocks ))
}
short=$(git rev-parse --short "$base")
for flags in "-O2 -march=armv8-a -mtune=cortex-a76" "-O2 -march=armv8-a -mtune=cortex-a53" "-O3 -fno-math-errno -fno-trapping-math -mtune=cortex-a53"; do
  if ! g++ -std=c++17 $flags -x c++ -fsyntax-only /dev/null 2> /dev/null; then
    echo "g++ $flags: not accepted by this compiler, skipped"
    continue
  fi
  g++ -std=c++17 $flags -o "$out/head" test/groove-gate/test.cpp
  baseBuilt=yes
  g++ -std=c++17 $flags -o "$out/base-build" "$out/base/test/groove-gate/head-harness.cpp" 2> "$out/base-build.log" || baseBuilt=no
  echo "g++ $flags, instructions per $frames-frame block at 120 bpm over $blocks blocks (callgrind, process start subtracted):"
  headIdle=$(instructions "$out/head" bench reference 0 0 "$frames" 0)
  [ "$baseBuilt" = no ] || baseIdle=$(instructions "$out/base-build" bench block 0 0 "$frames" 0)
  for setting in "0 0" "2 0" "0 1" "0 2" "0 3" "0 4" "2 3"; do
    set -- $setting
    reference=$(perBlock "$out/head" reference "$1" "$2" "$headIdle")
    after=$(perBlock "$out/head" block "$1" "$2" "$headIdle")
    if [ "$baseBuilt" = yes ]; then
      before=$(perBlock "$out/base-build" block "$1" "$2" "$baseIdle")
      echo "  shuffle $1 gate $2: per-sample exp and cos $reference, $short $before, this tree $after"
    else
      echo "  shuffle $1 gate $2: per-sample exp and cos $reference, this tree $after ($short's fillGrooveBlock has another signature, so it is not counted)"
    fi
  done
done

#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/shared-tracker-follow}
BASE=${1:-}
if [ -z "$BASE" ]; then
  FIRST=$(git log --format=%H --diff-filter=A -- test/shared-tracker-follow/harness.cpp | tail -1)
  BASE=$(git rev-parse "$FIRST^")
fi
echo "headers before the change: $BASE"
rm -rf "$OUT"
mkdir -p "$OUT/old"
git archive "$BASE" effects/home/faust | tar -x -C "$OUT/old"
faust -lang cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -cn AloopPreDsp -I dsp -I effects/home/faust dsp/aloop_pre.dsp -o "$OUT/loop_pre.cpp"
FLAGS="-std=c++17 -O3 -fno-math-errno -fno-trapping-math"
g++ $FLAGS -DFOLLOW=0 -I src/dsp -I "$OUT/old/effects/home/faust" -I "$OUT" -o "$OUT/before" test/shared-tracker-follow/harness.cpp
g++ $FLAGS -DFOLLOW=0 -I src/dsp -I effects/home/faust -I "$OUT" -o "$OUT/own" test/shared-tracker-follow/harness.cpp
g++ $FLAGS -DFOLLOW=1 -I src/dsp -I effects/home/faust -I "$OUT" -o "$OUT/follow" test/shared-tracker-follow/harness.cpp
C=test-audio-corpus/instruments
set -- "$C/vocal_female_vibrato.wav" "$C/piano_mid_C4.wav" "$C/vocal_male_baritone_scale.wav" "$C/guitar_pluck_C4B4.wav" "$C/trumpet_low_A3.wav"
for n in 32 64 128; do
  "$OUT/before" "$n" "$OUT/before-$n.f32" "$@"
  "$OUT/own" "$n" "$OUT/own-$n.f32" "$@"
  "$OUT/follow" "$n" "$OUT/follow-$n.f32" "$@"
  python3 test/shared-tracker-follow/compare.py "block $n, own tracker against the code before" "$OUT/before-$n.f32" "$OUT/own-$n.f32"
  python3 test/shared-tracker-follow/compare.py "block $n, following the audio-thread tracker against the code before" "$OUT/before-$n.f32" "$OUT/follow-$n.f32"
done
for mode in before follow; do
  refs=$(valgrind --tool=callgrind --callgrind-out-file=/dev/null "$OUT/$mode" 64 "$OUT/cg-$mode.f32" "$@" 2>&1 >/dev/null | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g')
  blocks=$(( $(stat -c %s "$OUT/cg-$mode.f32") / 1024 ))
  echo "$mode: $refs instructions, $blocks blocks of 64, $(( refs / blocks )) per block (pre stage plus the audio-thread tracker)"
done

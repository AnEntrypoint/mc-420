#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BASE=${1:-HEAD^}
CEILING=${2:-0}
OUT=${OUT:-build/faust-stage-diff}
VARIANT=${ALOOP_FAUST_VARIANT:-shipped}
FLAGS_CXX="-std=c++17 -O3 -fno-math-errno -fno-trapping-math"
rm -rf "$OUT"
mkdir -p "$OUT/before" "$OUT/after"
git archive "$BASE" dsp effects/home/faust src/dsp/remembered_math.h | tar -x -C "$OUT/before"
git archive HEAD dsp effects/home/faust src/dsp/remembered_math.h | tar -x -C "$OUT/after"
cp test/faust-stage-diff/harness.cpp "$OUT/harness.cpp"
for side in before after; do
  T="$OUT/$side"
  cmake -DALOOP_FAUST_ROOT="$T" -DALOOP_FAUST_OUT="$T" -DALOOP_FAUST_VARIANT="$VARIANT" -P src/faust_stages.cmake
  g++ $FLAGS_CXX -I "$T/src/dsp" -I "$T/effects/home/faust" -I "$T" -o "$T/render" "$OUT/harness.cpp"
done
C=test-audio-corpus/instruments
set -- "$C/vocal_female_vibrato.wav" "$C/piano_mid_C4.wav" "$C/vocal_male_baritone_scale.wav" "$C/guitar_pluck_C4B4.wav" "$C/trumpet_low_A3.wav"
echo "before: $(git rev-parse "$BASE")  after: $(git rev-parse HEAD)"
status=0
for n in 64 128; do
  "$OUT/before/render" "$n" "$OUT/before-$n.f32" "$@" > /dev/null
  "$OUT/after/render" "$n" "$OUT/after-$n.f32" "$@" > /dev/null
  python3 test/faust-stage-diff/compare.py "block $n" "$OUT/before-$n.f32" "$OUT/after-$n.f32" "$CEILING" || status=1
done
if command -v valgrind > /dev/null; then
  for side in before after; do
    refs=$(valgrind --tool=callgrind --callgrind-out-file=/dev/null "$OUT/$side/render" 64 "$OUT/cg-$side.f32" "$1" 2>&1 >/dev/null | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g')
    frames=$(( $(stat -c %s "$OUT/cg-$side.f32") / 32 ))
    echo "$side: $(( refs * 64 / frames )) instructions per 64-frame block (pre and post stages, first file)"
  done
fi
exit $status

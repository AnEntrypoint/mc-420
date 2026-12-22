#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
BASE=${1:-}
case "$BASE" in
  ''|0000000000000000000000000000000000000000) BASE=HEAD^ ;;
esac
OUT=${OUT:-build/lofi-math}
FAUST_FLAGS=$(cmake -DALOOP_FAUST_PRINT_FLAGS=VECTOR -P src/faust_stages.cmake)
rm -rf "$OUT"
mkdir -p "$OUT"
echo "before $(git rev-parse "$BASE") after $(git rev-parse HEAD)" | tee "$OUT/sides.txt"
for side in before after; do
  rev=$BASE
  [ "$side" = after ] && rev=HEAD
  mkdir -p "$OUT/$side"
  git archive "$rev" effects/home/faust | tar -x -C "$OUT/$side"
  S="$OUT/$side/effects/home/faust"
  if [ "$side" = after ] && [ -d test/lofi-math/candidate ]; then
    cp test/lofi-math/candidate/* "$S/"
    echo "after side overlays test/lofi-math/candidate: $(ls test/lofi-math/candidate | tr '\n' ' ')" | tee -a "$OUT/sides.txt"
  fi
  faust -lang cpp $FAUST_FLAGS -cn "GuitarLofiFx_$side" -I "$S" "$S/guitar_lofi_fx.dsp" -o "$OUT/$side/gen_lfx.cpp"
  for stage in flanger:StageFlanger phaser:StagePhaser distortion:StageDistortion bitcrush:StageBitcrush; do
    faust -lang cpp $FAUST_FLAGS -cn "${stage#*:}_$side" -I "$S" "$S/${stage%%:*}.dsp" -o "$OUT/$side/gen_${stage%%:*}.cpp"
  done
  faust -lang cpp $FAUST_FLAGS -cn "MicrorepeatControls_$side" -I "$S" test/lofi-math/microrepeat_controls.dsp -o "$OUT/$side/gen_microrepeat.cpp"
done
wc -l "$OUT"/before/gen_*.cpp "$OUT"/after/gen_*.cpp

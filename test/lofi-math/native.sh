#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/lofi-math/native}
BLOCKS=${BLOCKS:-1500}
FAUST_FLAGS=$(cmake -DALOOP_FAUST_PRINT_FLAGS=VECTOR -P src/faust_stages.cmake) || exit 1
mkdir -p "$OUT"
faust --version | head -1 | tee "$OUT/faust-version.txt"
faust -lang cpp $FAUST_FLAGS -cn GuitarLofiFxRef -I effects/home/faust effects/home/faust/guitar_lofi_fx.dsp -o "$OUT/gen_lfx.cpp" || exit 1
faust -lang cpp $FAUST_FLAGS -cn AloopPostRef -I dsp -I effects/home/faust dsp/aloop_post.dsp -o "$OUT/gen_post.cpp" || exit 1
g++ -std=c++17 -O3 -fno-math-errno -fno-trapping-math -g -I . -I "$OUT" -o "$OUT/native" test/lofi-math/native.cpp || exit 1
CORPUS=$(ls test-audio-corpus/instruments/*.wav 2> /dev/null)
FAIL=0
"$OUT/native" lofi-parity $CORPUS > "$OUT/lofi-parity.tsv" || FAIL=1
"$OUT/native" post-parity $CORPUS > "$OUT/post-parity.tsv" || FAIL=1
cat "$OUT/lofi-parity.tsv" "$OUT/post-parity.tsv"

count() {
  valgrind --tool=callgrind --callgrind-out-file="$OUT/callgrind.$1.$2.$3" --toggle-collect=native_measured_blocks "$OUT/native" bench "$1" "$2" "$3" "$BLOCKS" $CORPUS 2>&1 | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g'
}
printf 'suite\tscene\tfaust_instructions_per_block\tcpp_instructions_per_block\n' > "$OUT/instructions.tsv"
for scene in idle flanger tremolo phaser distortion bitcrush vinyl flutter gate allon; do
  f=$(count lofi faust "$scene")
  n=$(count lofi native "$scene")
  printf 'lofi\t%s\t%s\t%s\n' "$scene" "$((${f:-0} / BLOCKS))" "$((${n:-0} / BLOCKS))" >> "$OUT/instructions.tsv"
done
for scene in idle gate lfo_vol lfo_wobble; do
  f=$(count post faust "$scene")
  n=$(count post native "$scene")
  printf 'post\t%s\t%s\t%s\n' "$scene" "$((${f:-0} / BLOCKS))" "$((${n:-0} / BLOCKS))" >> "$OUT/instructions.tsv"
done
cat "$OUT/instructions.tsv"
echo "native post and lofi: $([ $FAIL = 0 ] && echo PASS || echo FAIL)"
exit $FAIL

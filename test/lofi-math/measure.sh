#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/lofi-math}
PART=${1:-all}
BLOCKS=${BLOCKS:-1500}
if command -v apk > /dev/null; then
  command -v valgrind > /dev/null || apk add --no-cache build-base valgrind perl > /dev/null || exit 1
  LIBC=musl
else
  LIBC=glibc
fi
RUN="$OUT/$LIBC"
mkdir -p "$RUN"
g++ -std=c++11 -O3 -fno-math-errno -fno-trapping-math -g -I "$OUT" -o "$RUN/harness" test/lofi-math/harness.cpp || exit 1
FAIL=0
CORPUS=$(ls test-audio-corpus/instruments/*.wav)

if [ "$PART" = all ]; then
  for side in before after; do
    for scene in engaged idle; do
      ( "$RUN/harness" microrepeat-long "$side" "$scene"; echo "exit $?" ) > "$RUN/long-$side-$scene.txt" 2>&1 &
    done
  done
  "$RUN/harness" errors -100 -60 $CORPUS > "$RUN/errors.tsv" || FAIL=1
  cat "$RUN/errors.tsv"
  "$RUN/harness" microrepeat-sequences $CORPUS | tee "$RUN/microrepeat-sequences.txt"
  grep -q IDENTICAL "$RUN/microrepeat-sequences.txt" || FAIL=1
  wait
  for side in before after; do
    for scene in engaged idle; do
      cat "$RUN/long-$side-$scene.txt"
    done
  done
  for scene in engaged idle; do
    grep -q FINITE_AND_AS_EXPECTED "$RUN/long-after-$scene.txt" || FAIL=1
  done
fi

count() {
  valgrind --tool=callgrind --callgrind-out-file="$RUN/callgrind.$1.$2.$3" --toggle-collect=lofi_measured_blocks "$RUN/harness" bench "$1" "$2" "$3" "$BLOCKS" 2>&1 | grep 'refs:' | tail -1 | sed 's/.*refs: *//; s/,//g'
}
for target in lfx flanger phaser distortion bitcrush microrepeat; do
  scenes="idle noise allon"
  [ "$target" = microrepeat ] && scenes="idle engaged"
  for scene in $scenes; do
    b=$(count "$target" before "$scene")
    a=$(count "$target" after "$scene")
    printf 'instructions\t%s\t%s\t%s\tbefore_per_block\t%s\tafter_per_block\t%s\n' "$LIBC" "$target" "$scene" "$((b / BLOCKS))" "$((a / BLOCKS))" | tee -a "$RUN/instructions.tsv"
  done
done
for side in before after; do
  callgrind_annotate --inclusive=no "$RUN/callgrind.lfx.$side.noise" 2> /dev/null | head -40 > "$RUN/annotate.lfx.$side.noise.txt" || true
done

if [ "$PART" = all ]; then
  for target in lfx flanger phaser distortion bitcrush; do
    for scene in idle noise allon; do
      "$RUN/harness" time "$target" "$scene" 3000 9 | tee -a "$RUN/time.tsv"
    done
  done
fi
echo "lofi-math $LIBC $PART: $([ $FAIL = 0 ] && echo PASS || echo FAIL)"
exit $FAIL

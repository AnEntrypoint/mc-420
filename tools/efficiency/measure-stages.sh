#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$ROOT"
OUT=${OUT:-build/efficiency}
VG=${VALGRIND:-valgrind}
FAUST=${FAUST:-faust}
CORPUS=${CORPUS:-test-audio-corpus/instruments}
WAV=${WAV:-piano_mid_C4}
mkdir -p "$OUT/traces"

instr() {
  name=$1
  shift
  "$VG" --tool=callgrind --callgrind-out-file=/dev/null "$@" >/dev/null 2>"$OUT/$name.vg" || { echo "stage $name failed" >&2; cat "$OUT/$name.vg" >&2; exit 1; }
  grep 'refs:' "$OUT/$name.vg" | tail -1 | sed 's/.*refs: *//; s/,//g'
}

g++ -O3 -std=c++17 -Wall -I effects/home/faust -I tools/pitch-tracker-bench -o "$OUT/bench" tools/pitch-tracker-bench/bench.cpp
node tools/corpus-level/normalise-corpus.mjs --src "$CORPUS" --out "$OUT/normalised" --rms 0.1 >/dev/null
WAVFILE="$OUT/normalised/$WAV.wav"
SECS=$(stat -c %s "$WAVFILE" | awk '{ printf "%.6f", ($1 - 44) / 96000 }')
PT=$(instr pitch-tracker "$OUT/bench" "$OUT/traces" "$WAVFILE")
printf 'pitch-tracker\t%s\t%s\n' "$PT" "$SECS"

g++ -O3 -std=c++17 -Wall -I effects/home/faust -I tools/pitch-tracker-bench -o "$OUT/shift" tools/pitch-tracker-bench/shift.cpp
SH=$(instr shifter "$OUT/shift")
printf 'shifter-solad\t%s\t-\n' "$SH"

mkdir -p "$OUT/loop"
sed 's/^NLOOPERS = 20;/NLOOPERS = 2;/' dsp/loop.dsp > "$OUT/loop/loop_ref.dsp"
"$FAUST" -lang cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -cn LoopRef "$OUT/loop/loop_ref.dsp" -o "$OUT/loop/gen_loop.cpp"
g++ -O2 -std=c++17 -I "$OUT/loop" -o "$OUT/loop/parity" tools/loop-engine-parity/parity.cpp src/dsp/loop_engine.cpp src/dsp/sample_pool.cpp
LE=$(instr loop-engine-pool "$OUT/loop/parity")
printf 'loop-engine-pool\t%s\t-\n' "$LE"

g++ -O2 -std=c++17 -Wall -Wextra -I src/dsp/sampler -o "$OUT/render_playability" tools/granulator-playability/render_playability.cpp src/dsp/sample_pool.cpp
GR=$(instr granulator "$OUT/render_playability" "$OUT/granulator-playability.tsv")
printf 'granulator\t%s\t-\n' "$GR"

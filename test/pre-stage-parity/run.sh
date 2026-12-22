#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=${OUT:-build/pre-stage-parity}
BLOCKS=${BLOCKS:-1500}
rm -rf "$OUT"
mkdir -p "$OUT"
faust --version | head -1
faust -lang cpp -scal -mcd 0 -nvi -ct 0 -cn AloopPreDsp -I dsp -I effects/home/faust dsp/aloop_pre.dsp -o "$OUT/loop_pre.cpp"
sh tools/faust-sites/remember-per-site.sh "$OUT/loop_pre.cpp"
FLAGS="-std=c++17 -O3 -g -Wall -Wextra -fno-math-errno -fno-trapping-math"
g++ $FLAGS -I src/dsp -I effects/home/faust -I "$OUT" -o "$OUT/harness" test/pre-stage-parity/harness.cpp
g++ -std=c++17 -fsyntax-only -Wall -Wextra -Werror -x c++ -I src/dsp -I effects/home/faust src/dsp/pre_stage.h
C=test-audio-corpus/instruments
set -- "$C/vocal_female_vibrato.wav" "$C/piano_mid_C4.wav" "$C/vocal_male_baritone_scale.wav" "$C/guitar_pluck_C4B4.wav" "$C/trumpet_low_A3.wav" "$C/cello_low_sulC_A2.wav" "$C/oboe_mid_C5B5.wav"
echo "output difference, Faust pre stage against PreStage, per scenario"
for scenario in idle noise voices mono micro filters fold controls; do
  "$OUT/harness" compare "$scenario" "$@" | tee -a "$OUT/parity.tsv"
done
test -f /usr/include/valgrind/callgrind.h || { echo "valgrind/callgrind.h is missing: the cost run would collect nothing" >&2; exit 1; }
CACHE="--cache-sim=yes --D1=32768,4,64 --I1=32768,2,64 --LL=524288,16,64"
printf 'scenario\timplementation\tinstructions_per_block\td1_misses_per_block\tll_misses_per_block\n' > "$OUT/cost.tsv"
for scenario in idle noise voices controls; do
  for impl in faust prestage prestage-always-analysing; do
    valgrind --tool=callgrind --callgrind-out-file="$OUT/cg-$scenario-$impl.out" --collect-atstart=no $CACHE \
      "$OUT/harness" cost "$scenario" "$impl" "$BLOCKS" "$@" > "$OUT/cost-$scenario-$impl.txt" 2> "$OUT/vg-$scenario-$impl.txt"
    awk -v blocks="$BLOCKS" -v scenario="$scenario" -v impl="$impl" '
      /^events:/ { sub(/^events: */, ""); n = split($0, names, " ") }
      /^(summary|totals):/ { sub(/^[a-z]+: */, ""); split($0, values, " ") }
      END {
        for (i = 1; i <= n; i++) v[names[i]] = values[i]
        printf "%s\t%s\t%.1f\t%.1f\t%.1f\n", scenario, impl, v["Ir"] / blocks, (v["D1mr"] + v["D1mw"]) / blocks, (v["DLmr"] + v["DLmw"]) / blocks
      }' "$OUT/cg-$scenario-$impl.out" >> "$OUT/cost.tsv"
    if [ "$scenario" = voices ]; then
      awk -f test/faust-speed/self-cost.awk "$OUT/cg-$scenario-$impl.out" | sort -rn | head -n 15 |
        awk -F '\t' -v blocks="$BLOCKS" -v impl="$impl" '{ printf "%s\t%.1f\t%s\n", impl, $1 / blocks, $2 }' >> "$OUT/self-cost-voices.tsv"
    fi
    rm -f "$OUT/cg-$scenario-$impl.out"
  done
done
echo "callgrind per 64-frame block, Faust pre stage plus the audio-thread lead tracker and guard against PreStage"
column -t -s "$(printf '\t')" "$OUT/cost.tsv"
echo "heaviest functions per block, six voices"
cat "$OUT/self-cost-voices.tsv"
awk -F '\t' 'NR > 1 { ir[$1 "/" $2] = $3; d1[$1 "/" $2] = $4 }
  END {
    split("idle noise voices controls", s, " ")
    for (k = 1; k <= 4; k++) {
      f = ir[s[k] "/faust"]; p = ir[s[k] "/prestage"]
      if (f > 0) printf "%s: PreStage %.0f instructions per block against Faust %.0f (%.1f%%), D1 misses %.1f against %.1f\n", s[k], p, f, 100 * (p - f) / f, d1[s[k] "/prestage"], d1[s[k] "/faust"]
    }
  }' "$OUT/cost.tsv" | tee "$OUT/summary.txt"
if grep -q "$(printf 'steady-verdict\tFAIL')" "$OUT/parity.tsv"; then
  echo "pre-stage level: FAIL, a scenario's RMS differs by more than 0.25 dB, its steady 1024-sample frames by more than 0.75 dB at the median, or a steady frame sounds in one path only:"
  grep "$(printf '\tsteady-')" "$OUT/parity.tsv"
  exit 1
fi
echo "pre-stage level: PASS, every scenario within 0.25 dB RMS and 0.75 dB at the steady median, no steady frame in one path only; the steady p99 and max lines are stated, not bounded: the Pi listening check judges them"

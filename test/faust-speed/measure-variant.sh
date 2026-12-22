#!/bin/sh
set -eu
[ $# -ge 4 ] || { echo "usage: measure-variant.sh <variant> <generated dir> <remembered_math.h dir> <out dir> [blocks of 64 frames]" >&2; exit 2; }
VARIANT=$1
GEN=$2
HEADER=$3
OUT=$4
BLOCKS64=${5:-750}
mkdir -p "$OUT"
CXXFLAGS="-O3 -std=c++17 -fno-math-errno -fno-trapping-math"
g++ $CXXFLAGS -I "$HEADER" -I "$GEN" -I effects/home/faust -o "$OUT/stage" test/faust-speed/stage.cpp
g++ $CXXFLAGS -I "$HEADER" -I "$GEN" -I effects/home/faust -S -o "$OUT/stage.s" test/faust-speed/stage.cpp
TLS_GUARDS=$(grep -c '_ZGVZ' "$OUT/stage.s" || true)
CACHE="--cache-sim=yes --D1=32768,4,64 --I1=32768,2,64 --LL=524288,16,64"
printf 'variant\tframes\tscenario\tstage\thash\tchannels\tinstructions_per_block\td1_misses_per_block\ti1_misses_per_block\ttls_guards\n' > "$OUT/results.tsv"
for frames in 64 128; do
  blocks=$((BLOCKS64 * 64 / frames))
  for scenario in idle sound voices controls; do
    set -- $("$OUT/stage" "$scenario" "$frames" "$blocks" "$OUT/$scenario-$frames.raw")
    PRE_HASH=$5
    PRE_CH=$6
    POST_HASH=$8
    POST_CH=$9
    for stage in pre post; do
      valgrind --tool=callgrind --callgrind-out-file="$OUT/callgrind-$stage.out" --collect-atstart=no --toggle-collect="measure_$stage" $CACHE \
        "$OUT/stage" "$scenario" "$frames" "$blocks" > /dev/null 2> "$OUT/vg-$stage.txt"
      COUNTS=$(awk -v blocks="$blocks" '
        /^events:/ { sub(/^events: */, ""); n = split($0, names, " ") }
        /^(summary|totals):/ { sub(/^[a-z]+: */, ""); split($0, values, " ") }
        END {
          for (i = 1; i <= n; i++) v[names[i]] = values[i]
          printf "%.1f\t%.1f\t%.1f", v["Ir"] / blocks, (v["D1mr"] + v["D1mw"]) / blocks, v["I1mr"] / blocks
        }' "$OUT/callgrind-$stage.out")
      if [ "$scenario" = controls ] && [ "$frames" = 64 ]; then
        awk -f test/faust-speed/self-cost.awk "$OUT/callgrind-$stage.out" | sort -rn | head -n 25 |
          awk -F '\t' -v blocks="$blocks" '{ printf "%.1f\t%s\n", $1 / blocks, $2 }' > "$OUT/self-cost-$stage.tsv"
        echo "self cost per block, $stage stage, controls at 64 frames:"
        cat "$OUT/self-cost-$stage.tsv"
      fi
      rm -f "$OUT/callgrind-$stage.out"
      if [ "$stage" = pre ]; then HASH=$PRE_HASH; CH=$PRE_CH; else HASH=$POST_HASH; CH=$POST_CH; fi
      printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$VARIANT" "$frames" "$scenario" "$stage" "$HASH" "$CH" "$COUNTS" "$TLS_GUARDS" >> "$OUT/results.tsv"
    done
  done
done
cat "$OUT/results.tsv"

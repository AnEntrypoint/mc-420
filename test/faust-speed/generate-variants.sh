#!/bin/sh
set -eu
[ $# -ge 3 ] || { echo "usage: generate-variants.sh <variants.tsv> <baseline commit> <out dir>" >&2; exit 2; }
VARIANTS=$1
BASELINE=$2
OUT=$3
TAB=$(printf '\t')
mkdir -p "$OUT/headers/baseline" "$OUT/headers/current"
git show "$BASELINE:src/dsp/remembered_math.h" > "$OUT/headers/baseline/remembered_math.h"
cp src/dsp/remembered_math.h "$OUT/headers/current/remembered_math.h"
header_of() {
  case $1 in
    baseline|current) echo "$OUT/headers/$1/remembered_math.h" ;;
    *) echo "$1" ;;
  esac
}
stage_flags() {
  flag_set=$(sed -n "s/^set(ALOOP_FAUST_$1_FLAGS \(.*\))$/\1/p" src/faust_stages.cmake)
  sed -n "s/^set(ALOOP_FAUST_FLAGS_$flag_set \(.*\))$/\1/p" src/faust_stages.cmake
}
SHIPPED_FLAGS=$(stage_flags loop_pre)
SHIPPED_POST_FLAGS=$(stage_flags loop_post)
SHIPPED_REWRITE=no
if grep -q remember-per-site.sh src/faust_stages.cmake; then SHIPPED_REWRITE=yes; fi
printf 'variant\theader\trewrite\tflags\tcodegen_seconds\n' > "$OUT/variants.tsv"
tail -n +2 "$VARIANTS" | while IFS="$TAB" read -r name header rewrite flags postFlags; do
  [ -n "$name" ] || continue
  if [ "$flags" = shipped ]; then flags=$SHIPPED_FLAGS; fi
  if [ "$postFlags" = shipped ]; then postFlags=$SHIPPED_POST_FLAGS; fi
  if [ -z "$postFlags" ]; then postFlags=$flags; fi
  if [ "$rewrite" = shipped ]; then rewrite=$SHIPPED_REWRITE; fi
  mkdir -p "$OUT/$name"
  cp "$(header_of "$header")" "$OUT/$name/remembered_math.h"
  start=$(date +%s.%N)
  if faust -lang cpp $flags -cn AloopPreDsp -I dsp -I effects/home/faust dsp/aloop_pre.dsp -o "$OUT/$name/loop_pre.cpp" &&
     faust -lang cpp $postFlags -cn AloopPostDsp -I dsp -I effects/home/faust dsp/aloop_post.dsp -o "$OUT/$name/loop_post.cpp"; then
    end=$(date +%s.%N)
    seconds=$(awk -v a="$start" -v b="$end" 'BEGIN { printf "%.2f", b - a }')
  else
    seconds=failed
    rm -f "$OUT/$name/loop_pre.cpp" "$OUT/$name/loop_post.cpp"
  fi
  if [ "$seconds" != failed ] && grep -q 'fastmath' "$OUT/$name/loop_pre.cpp" "$OUT/$name/loop_post.cpp"; then
    FASTMATH=$(find /usr/share/faust /usr/include/faust -name fastmath.cpp 2>/dev/null | head -n 1)
    if [ -n "$FASTMATH" ]; then
      cp "$FASTMATH" "$OUT/$name/fastmath.cpp"
      sed -i -E '/#include "[^"]*fastmath\.cpp"/d' "$OUT/$name/loop_pre.cpp" "$OUT/$name/loop_post.cpp"
    fi
  fi
  if [ "$seconds" != failed ] && [ "$rewrite" != no ]; then
    sh tools/faust-sites/remember-per-site.sh "$OUT/$name/loop_pre.cpp" "$OUT/$name/loop_post.cpp"
  fi
  if [ "$seconds" != failed ] && [ "$rewrite" = rational-tanh ]; then
    sed -i 's/::aloop::TanhOf,/::aloop::RationalTanhOf,/g' "$OUT/$name/loop_pre.cpp" "$OUT/$name/loop_post.cpp"
  fi
  shown=$flags
  if [ "$postFlags" != "$flags" ]; then shown="pre $flags, post $postFlags"; fi
  printf '%s\t%s\t%s\t%s\t%s\n' "$name" "$header" "$rewrite" "$shown" "$seconds" >> "$OUT/variants.tsv"
done
cat "$OUT/variants.tsv"

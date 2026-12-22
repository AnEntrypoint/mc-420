#!/bin/sh
set -eu
[ $# -ge 1 ] || { echo "usage: measure.sh <work dir from prepare.sh> [blocks]" >&2; exit 2; }
WORK=$1
BLOCKS=${2:-1000}
CLSNAME=$(cat "$WORK/clsname")
CPPFLAGS=$(cat "$WORK/cppflags")
set -- $(cat "$WORK/ports")
KINDS=$1
shift
DEFAULTS="$*"
HALF=$(awk -v kinds="$KINDS" 'BEGIN { for (i = 1; i <= length(kinds); i++) if (substr(kinds, i, 1) == "c") printf "%d=0.5 ", i - 1 }')
gcc -O2 -nostartfiles -o "$WORK/lv2-run" tools/efficiency/arm/lv2-run.c
printf 'bundle\tvariant\tflag\tconfig\thash\tinstructions_per_block\n' > "$WORK/results.tsv"
for variant in generic:none mcpu:-mcpu=cortex-a53 mtune:-mtune=cortex-a53; do
  name=${variant%%:*}
  flag=${variant#*:}
  [ "$flag" = none ] && flag=
  BUNDLE_DIR="$WORK/$name/$CLSNAME.lv2"
  mkdir -p "$BUNDLE_DIR"
  cp "$WORK/$CLSNAME.lv2/$CLSNAME.ttl" "$BUNDLE_DIR/"
  g++ -shared -std=c++11 -fvisibility=hidden -O3 -fno-math-errno -fno-trapping-math -fPIC $flag -DDLLEXT='".so"' $CPPFLAGS \
    -I"$WORK/include" "$WORK/$CLSNAME.cpp" -o "$BUNDLE_DIR/$CLSNAME.so"
  for config in idle sound half; do
    case $config in
      idle) mode=idle; controls=$DEFAULTS ;;
      sound) mode=sound; controls=$DEFAULTS ;;
      half) mode=sound; controls=$HALF ;;
    esac
    HASH=$("$WORK/lv2-run" "$BUNDLE_DIR/$CLSNAME.so" "$BUNDLE_DIR/" "$((BLOCKS * 3))" "$mode" "$KINDS" $controls | awk '{ print $NF }')
    one=$(valgrind --tool=callgrind --callgrind-out-file=/dev/null "$WORK/lv2-run" "$BUNDLE_DIR/$CLSNAME.so" "$BUNDLE_DIR/" "$BLOCKS" "$mode" "$KINDS" $controls 2>&1 >/dev/null | sed -n -E 's/.*I +refs: +//p' | tr -d ,)
    two=$(valgrind --tool=callgrind --callgrind-out-file=/dev/null "$WORK/lv2-run" "$BUNDLE_DIR/$CLSNAME.so" "$BUNDLE_DIR/" "$((BLOCKS * 2))" "$mode" "$KINDS" $controls 2>&1 >/dev/null | sed -n -E 's/.*I +refs: +//p' | tr -d ,)
    PER=$(awk -v a="$one" -v b="$two" -v n="$BLOCKS" 'BEGIN { printf "%.1f", (b - a) / n }')
    printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$CLSNAME" "$name" "${flag:-none}" "$config" "$HASH" "$PER" >> "$WORK/results.tsv"
  done
done
cat "$WORK/results.tsv"

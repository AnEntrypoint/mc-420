#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
[ $# -ge 2 ] || { echo "usage: tools/ko-sync/wifi.sh <aloop> <out-dir> [seconds] [seed]" >&2; exit 2; }
ALOOP=$(CDPATH='' cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
mkdir -p "$2"
OUT=$(CDPATH='' cd -- "$2" && pwd)
SECS=${3:-120}; SEED=${4:-4242}
played() {
  KO_FIRST_LOOP_AT=$FIRST KO_CLEAR_EVERY=1000,1001 KO_VIRTUAL=1 \
    sh "$HERE/jam.sh" "$ALOOP" "$OUT/$1" "$SECS" "$SEED" "KO_WLAN=$2" > "$OUT/$1.txt" 2>&1
  echo "$1: jam exit $?, $(grep -c 'joined the network' "$OUT/$1/aloop.log") joins, $(grep -c 'left the network' "$OUT/$1/aloop.log") losses"
}
VERDICT=0
for FIRST in 10 85; do
  played "first-loop-$FIRST-ready" 0-
  played "first-loop-$FIRST-never" 9999-
  played "first-loop-$FIRST-after-5" 5-
  played "first-loop-$FIRST-after-30" 30-
  played "first-loop-$FIRST-after-70" 70-
  played "first-loop-$FIRST-dropped" 0-50,65-100
  python3 "$HERE/same-clock.py" "$OUT/first-loop-$FIRST-ready" "$OUT/first-loop-$FIRST-never" "$OUT/first-loop-$FIRST-after-5" \
    "$OUT/first-loop-$FIRST-after-30" "$OUT/first-loop-$FIRST-after-70" "$OUT/first-loop-$FIRST-dropped" || VERDICT=1
done
[ "$VERDICT" = 0 ] && echo "KO_WIFI PASS" || echo "KO_WIFI FAIL"
exit "$VERDICT"

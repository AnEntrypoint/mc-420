#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
[ $# -ge 2 ] || { echo "usage: tools/ko-sync/keyboard.sh <aloop> <out-dir> [seconds] [seed]" >&2; exit 2; }
ALOOP=$(CDPATH='' cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
mkdir -p "$2"
OUT=$(CDPATH='' cd -- "$2" && pwd)
SECS=${3:-75}; SEED=${4:-4242}
played() {
  NAME=$1; shift
  KO_FIRST_LOOP_AT=15 KO_CLEAR_EVERY=1000,1001 KO_VIRTUAL=1 sh "$HERE/jam.sh" "$ALOOP" "$OUT/$NAME" "$SECS" "$SEED" "$@" > "$OUT/$NAME.txt" 2>&1
  echo "$NAME: jam exit $?"
}
played without
played with KO_KEYBOARD=1
python3 "$HERE/keyboard-clock.py" "$OUT/without" "$OUT/with"

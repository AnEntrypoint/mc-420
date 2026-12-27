#!/bin/sh
set -eu
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH='' cd -- "$HERE/../.." && pwd)
[ $# -ge 2 ] || { echo "usage: tools/sound-ledger/render.sh <aloop> <out-dir> [port offset]" >&2; exit 2; }
ALOOP=$(CDPATH='' cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
OUT=$2
OFFSET=${3:-10000}
# shellcheck disable=SC1091
. "$HERE/session.env"
rm -rf "$OUT"
mkdir -p "$OUT"
OUT=$(CDPATH='' cd -- "$OUT" && pwd)
INPUTS=
OLD_IFS=$IFS
IFS=:
for input in $LEDGER_INPUTS; do
  case $input in
    bass=*) INPUTS="${INPUTS:+$INPUTS:}$input";;
    *) INPUTS="${INPUTS:+$INPUTS:}$REPO/$input";;
  esac
done
IFS=$OLD_IFS
STARTED=$(date +%s)
KO_VIRTUAL=1 KO_PORT_OFFSET=$OFFSET KO_INPUT_WAV=$INPUTS KO_INPUT_GAIN=$KO_INPUT_GAIN KO_CLEAR_EVERY=$KO_CLEAR_EVERY \
  KO_SAVE_EVERY=$KO_SAVE_EVERY KO_PLAY=$KO_PLAY KO_ERASE_HOLD_S=$KO_ERASE_HOLD_S \
  sh "$REPO/tools/ko-sync/jam.sh" "$ALOOP" "$OUT" "$LEDGER_SECONDS" "$LEDGER_SEED" > "$OUT/jam-report.txt" 2>&1 || echo "jam.sh exited $?" >> "$OUT/jam-report.txt"
echo "real_seconds=$(( $(date +%s) - STARTED ))" >> "$OUT/jam-report.txt"
python3 "$HERE/ledger.py" manifest "$OUT"
[ -s "$OUT/out.wav" ] || { tail -20 "$OUT/jam-report.txt" >&2; exit 1; }

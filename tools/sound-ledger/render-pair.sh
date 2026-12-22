#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
[ $# -ge 2 ] || { echo "usage: tools/sound-ledger/render-pair.sh <aloop> <dir>" >&2; exit 2; }
sh "$HERE/render.sh" "$1" "$2/first" 10000 &
FIRST=$!
sh "$HERE/render.sh" "$1" "$2/second" 20000
SECOND=$?
wait "$FIRST"
FIRST=$?
[ "$FIRST" = 0 ] && [ "$SECOND" = 0 ]

#!/bin/sh
set -eu
OUT=$1
SECONDS_TOTAL=${2:-75}
arecord -D hw:CARD=USB,DEV=0 -f S32_LE -r 48000 -c 20 -d "$SECONDS_TOTAL" -t raw -q | node "$(dirname "$0")/channel.js" 20 1 > "$OUT"

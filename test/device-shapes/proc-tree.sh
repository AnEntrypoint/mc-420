#!/bin/sh
set -eu
[ $# -ge 2 ] || { echo "usage: test/device-shapes/proc-tree.sh <root> <card-id>:<p|c|pc> ..."; exit 2; }
ROOT=$1
shift
mkdir -p "$ROOT"
: > "$ROOT/cards"
for shown in "$@"; do
    id=${shown%%:*}
    directions=${shown#*:}
    index=
    for idfile in /proc/asound/card*/id; do
        [ "$(cat "$idfile")" = "$id" ] || continue
        index=${idfile#/proc/asound/card}
        index=${index%/id}
    done
    [ -n "$index" ] || { echo "no card $id in /proc/asound"; exit 1; }
    awk -v n="$index" '$1 ~ /^[0-9]+$/ { keep = $1 == n } keep' /proc/asound/cards >> "$ROOT/cards"
    mkdir -p "$ROOT/card$index"
    cat "/proc/asound/card$index/id" > "$ROOT/card$index/id"
    for direction in p c; do
        case $directions in
            *$direction*)
                mkdir -p "$ROOT/card$index/pcm0$direction"
                cat "/proc/asound/card$index/pcm0$direction/info" > "$ROOT/card$index/pcm0$direction/info"
                ;;
        esac
    done
done

#!/bin/sh
set -eu
[ $# -eq 3 ] || { echo "usage: ccache-keep.sh <ccache --print-stats file> <restored key or empty> <max age hours>" >&2; exit 2; }
STATS=$1
RESTORED=$2
MAX_AGE_H=$3
stat_of() { awk -v k="$1" '$1 == k { v = $2 } END { print v + 0 }' "$STATS"; }
HITS=$(( $(stat_of direct_cache_hit) + $(stat_of preprocessed_cache_hit) ))
CALLS=$(( HITS + $(stat_of cache_miss) ))
RATE=$(( CALLS > 0 ? HITS * 100 / CALLS : 100 ))
AGE_H=-1
[ -z "$RESTORED" ] || AGE_H=$(( ($(date +%s) - ${RESTORED##*-}) / 3600 ))
KEEP=false
if [ -z "$RESTORED" ]; then
  KEEP=true
elif [ "$RATE" -lt 90 ] || [ "$AGE_H" -ge "$MAX_AGE_H" ]; then
  KEEP=true
fi
echo "hit_rate=$RATE"
echo "age_hours=$AGE_H"
echo "save=$KEEP"

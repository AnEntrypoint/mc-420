#!/bin/sh
set -u
root="$1"
out="$2"
shift 2
ranks="${*:-6 11 12 13}"
mkdir -p "$out"
status=0
for token in $ranks; do
  rank=${token%%:*}
  extra=
  case "$token" in *:*) extra=${token#*:} ;; esac
  name=$(echo "$token" | tr ':' '-')
  python3 tools/pitch-ranks/judge_rank$rank.py "$root" $extra > "$out/rank$name.txt" 2>&1
  rc=$?
  result=$(tail -n 1 "$out/rank$name.txt")
  echo "rank $token exit $rc $result" >> "$out/summary.txt"
  case "$rc:$result" in
    0:"RESULT: ADMIT"|1:"RESULT: REJECTED "*|1:"RESULT: NOT-REPRODUCED "*) ;;
    *) status=1 ;;
  esac
done
cat "$out"/rank*.txt "$out/summary.txt"
exit $status

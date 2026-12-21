#!/bin/sh
set -u
root="$1"
out="$2"
shift 2
ranks="${*:-6 11 12 13}"
mkdir -p "$out"
status=0
for rank in $ranks; do
  python3 tools/pitch-ranks/judge_rank$rank.py "$root" > "$out/rank$rank.txt" 2>&1
  rc=$?
  result=$(tail -n 1 "$out/rank$rank.txt")
  echo "rank $rank exit $rc $result" >> "$out/summary.txt"
  case "$rc:$result" in
    0:"RESULT: ADMIT"|1:"RESULT: REJECTED "*|1:"RESULT: NOT-REPRODUCED "*) ;;
    *) status=1 ;;
  esac
done
cat "$out"/rank*.txt "$out/summary.txt"
exit $status

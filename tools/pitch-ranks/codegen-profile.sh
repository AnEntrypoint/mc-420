#!/bin/sh
set -eu
faust_bin="$1"
arm="$2"
src="$3"
out="$4"
mkdir -p "$out" work-walk
flags="-i -I /usr/share/faust -A /usr/share/faust -a tools/pitchtracker-render/pt_arch.cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -t 1500 -cn pitchtracker -time"
for memo in on off; do
  if [ "$memo" = on ]; then export ALOOP_WALK_MEMO=1; else unset ALOOP_WALK_MEMO; fi
  start=$(date +%s.%N)
  status=0
  "$faust_bin" $flags "$src" -o "work-walk/$arm-$memo.cpp" > "$out/$arm-$memo.log" 2>&1 || status=$?
  end=$(date +%s.%N)
  echo "$arm memo-$memo exit $status seconds $(awk "BEGIN { printf \"%.1f\", $end - $start }") lines $(wc -l < "work-walk/$arm-$memo.cpp") $(grep '^WALK' "$out/$arm-$memo.log" || echo 'no walk line')" >> "$out/$arm.txt"
done
if cmp -s "work-walk/$arm-on.cpp" "work-walk/$arm-off.cpp"; then
  echo "$arm output identical with and without the memo" >> "$out/$arm.txt"
else
  echo "$arm output DIFFERS with the memo" >> "$out/$arm.txt"
fi
cat "$out/$arm.txt"

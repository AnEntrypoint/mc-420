#!/bin/sh
set -eu
faust_bin="$1"
arm="$2"
src="$3"
out="$4"
mkdir -p "$out" work-profile
flags="-i -I /usr/share/faust -A /usr/share/faust -a tools/pitchtracker-render/pt_arch.cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -t 1500 -cn pitchtracker -time"
for names in full simple; do
  if [ "$names" = simple ]; then extra=-sn; else extra=; fi
  start=$(date +%s.%N)
  status=0
  "$faust_bin" $flags $extra "$src" -o "work-profile/$arm-$names.cpp" > "$out/$arm-$names.log" 2>&1 || status=$?
  end=$(date +%s.%N)
  echo "$arm names-$names exit $status seconds $(awk "BEGIN { printf \"%.1f\", $end - $start }") lines $(wc -l < "work-profile/$arm-$names.cpp") $(sed -n 's/^end \(evaluation\|propagation\) (duration : \(.*\))$/\1 \2/p' "$out/$arm-$names.log" | tr '\n' ' ') cpu $(lscpu | sed -n 's/^Model name: *//p' | head -1 | tr ' ' '_')" >> "$out/$arm.txt"
done
for names in full simple; do
  sed -e 's/ -sn//' "work-profile/$arm-$names.cpp" > "$out/$arm-$names.cpp"
done
if cmp -s "$out/$arm-full.cpp" "$out/$arm-simple.cpp"; then
  echo "$arm output identical with full and simple names" >> "$out/$arm.txt"
else
  echo "$arm output DIFFERS with simple names" >> "$out/$arm.txt"
fi
cat "$out/$arm.txt"

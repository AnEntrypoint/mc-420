#!/bin/sh
set -u
start=$(date +%s.%N)
status=0
"${TIMED_FAUST_BIN:-/usr/bin/faust}" "$@" || status=$?
end=$(date +%s.%N)
if [ $# -gt 1 ]; then
  cpu=$(lscpu | sed -n 's/^Model name: *//p' | head -1 | tr ' ' '_')
  echo "$TIMED_FAUST_LEG $(awk "BEGIN { printf \"%.1f\", $end - $start }") exit $status cpu ${cpu:-unknown}" >> "$TIMED_FAUST_LOG"
fi
exit $status

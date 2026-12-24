set -e
rc-service aloop stop >/dev/null 2>&1
FEEDER=
if [ -c /dev/watchdog ]; then
  busybox watchdog -F -T 60 -t 5 /dev/watchdog &
  FEEDER=$!
fi
trap '[ -z "$FEEDER" ] || kill -9 "$FEEDER"; rc-service aloop start >/dev/null 2>&1; sleep 5; ifconfig lo 127.0.0.1 netmask 255.0.0.0 up' EXIT
for round in 1 2; do
  for v in ${VARIANTS:-base tune-a53 lto tune-a53-lto pgo}; do
    HOME=/tmp /tmp/oncore 3 /tmp/bench-$v 4 64 48000 16 0 > /tmp/bench-$v-$round.log 2>&1 || true
    echo "== $v round $round $(/tmp/throttled)"
    awk '$1 ~ /^[0-9]+$/ {printf "engine%s=%s ", $1, $2} END {print ""}' /tmp/bench-$v-$round.log
    grep -E 'worst engine|surge-bench:' /tmp/bench-$v-$round.log
  done
done

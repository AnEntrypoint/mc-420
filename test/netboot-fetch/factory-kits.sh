#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
KIT_WAIT=${1:?usage: factory-kits.sh <kit-wait binary>}
OLD_GIVE_UP_SECONDS=60
T=$(mktemp -d)
SERVER=
BROKEN_SERVER=
WAITER=
cleanup() {
  for pid in $SERVER $BROKEN_SERVER $WAITER; do kill "$pid" 2>/dev/null; done
  rm -rf "$T"
}
trap cleanup EXIT
fail=0
check() { if eval "$2"; then echo "factory-kits: $1: yes"; else echo "factory-kits: $1: NO"; fail=1; fi; }

mkdir -p "$T/bin" "$T/served/boot" "$T/broken/boot" "$T/broken-source" "$T/present" "$T/run"
for tool in wget tar; do ln -s "$(command -v busybox)" "$T/bin/$tool"; done
fetch() { PATH="$T/bin:$PATH" busybox sh src/storage/fetch-factory-kits.sh; }

tar -C assets -cf "$T/served/boot/factory-kits.tar" factory-kits
cp -r assets/factory-kits "$T/broken-source/"
rm "$T/broken-source/factory-kits/lofi/kit.json"
tar -C "$T/broken-source" -cf "$T/broken/boot/factory-kits.tar" factory-kits
cp -r assets/factory-kits "$T/present/"

python3 test/netboot-fetch/flaky_server.py "$T/served" "$T/port" 2 &
SERVER=$!
python3 test/netboot-fetch/flaky_server.py "$T/broken" "$T/broken-port" 0 &
BROKEN_SERVER=$!
for _ in $(seq 100); do [ -s "$T/port" ] && [ -s "$T/broken-port" ] && break; sleep 0.1; done
printf 'console=ttyAMA0 apkovl=http://127.0.0.1:%s/boot/aloop.apkovl.tar.gz quiet\n' "$(cat "$T/port")" > "$T/cmdline"
printf 'console=ttyAMA0 apkovl=http://127.0.0.1:%s/boot/aloop.apkovl.tar.gz quiet\n' "$(cat "$T/broken-port")" > "$T/broken-cmdline"

FACTORY_KITS="$T/broken-run/aloop/factory-kits" KERNEL_CMDLINE="$T/broken-cmdline" FACTORY_KIT_ATTEMPTS=2 fetch > "$T/broken.log" 2>&1
broken_status=$?
check "a tar with a kit missing its kit.json never lands" '[ "$broken_status" -ne 0 ] && [ ! -e "$T/broken-run/aloop/factory-kits" ] && [ ! -e "$T/broken-run/aloop/factory-kits.part" ]'

"$KIT_WAIT" "$T/present/factory-kits" 60 present > "$T/present.log" 2>&1
present_status=$?
check "kits already there load once one second of real frames has played" '[ "$present_status" -eq 0 ]'

"$KIT_WAIT" "$T/run/aloop/factory-kits" 400 > "$T/wait.log" 2>&1 &
WAITER=$!
sleep $((OLD_GIVE_UP_SECONDS + 5))
check "the store still waits after the old one-minute give-up" 'kill -0 "$WAITER" 2>/dev/null'

FACTORY_KITS="$T/run/aloop/factory-kits" KERNEL_CMDLINE="$T/cmdline" fetch > "$T/fetch.log" 2>&1
fetch_status=$?
fetched_at=$(date +%s)
wait "$WAITER"
waiter_status=$?
ready_at=$(date +%s)
WAITER=

kits_landed() {
  for kit in edm psytrance lofi boombap percussive; do [ -s "$T/run/aloop/factory-kits/$kit/kit.json" ] || return 1; done
  [ ! -e "$T/run/aloop/factory-kits.part" ]
}
check "the fetch succeeds on the third request after two failures" '[ "$fetch_status" -eq 0 ] && [ "$(grep -c . "$T/port.requests")" -eq 3 ]'
check "it waited between the failed attempts" '[ "$(grep -c "failed, next in" "$T/fetch.log")" -eq 2 ]'
check "every kit landed with its kit.json and nothing half-done is left" 'kits_landed'
check "the waiting store read all five kits within seconds of their arrival" '[ "$waiter_status" -eq 0 ] && [ $((ready_at - fetched_at)) -le 5 ]'
FACTORY_KITS="$T/run/aloop/factory-kits" KERNEL_CMDLINE="$T/cmdline" fetch > /dev/null 2>&1
check "with the kits in place a second run asks the server nothing" '[ "$(grep -c . "$T/port.requests")" -eq 3 ]'
cat "$T/broken.log" "$T/present.log" "$T/fetch.log" "$T/wait.log"
[ "$fail" -eq 0 ] && echo "factory-kits: PASS" || echo "factory-kits: FAIL"
exit "$fail"

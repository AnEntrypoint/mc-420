#!/bin/sh
set -eu
[ $# -ge 2 ] || { echo "usage: GUEST_KERNEL=<release> test/portal/sounding.sh <x86-64 aloop> <out-dir> [none|portal|slow]" >&2; exit 2; }
REPO=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
ALOOP=$(CDPATH= cd -- "$(dirname -- "$1")" && pwd)/$(basename "$1")
FAULT=${3:-none}
SLOW_GUEST=75
GUESTS=3
[ "$FAULT" = none ] || GUESTS=1
mkdir -p "$2"
OUT=$(CDPATH= cd -- "$2" && pwd)
sh "$REPO/portal/build.sh" "$OUT/aloop-portal" -static -s
node "$REPO/web/build.mjs" "$OUT/web" > /dev/null
guest=0
result=$SLOW_GUEST
while [ "$result" -eq "$SLOW_GUEST" ] && [ "$guest" -lt "$GUESTS" ]; do
    guest=$((guest + 1))
    echo "== guest $guest of $GUESTS, fault $FAULT"
    rm -f "$OUT/exit"
    timeout 420 sudo vng --run "$GUEST_KERNEL" --disable-microvm --cpus 4 --memory 4G --verbose --rwdir "$OUT" \
        --exec "sh $REPO/test/portal/sounding-guest.sh $ALOOP $OUT/aloop-portal $(command -v node) $OUT $FAULT" > "$OUT/console.log" 2>&1 || true
    sudo chown -R "$(id -u)" "$OUT"
    cat "$OUT/guest.log" || true
    [ -s "$OUT/exit" ] || { tail -n 60 "$OUT/console.log"; echo "the guest ended before the test reported"; exit 1; }
    result=$(cat "$OUT/exit")
done
case "$FAULT:$result" in
    none:0) exit 0 ;;
    none:"$SLOW_GUEST") echo "::warning title=portal sound test not judged::$GUESTS guests dropped sound with the portal asleep"; exit 0 ;;
    portal:1) grep -q "^FAIL the portal at work costs the sound no dropouts" "$OUT/guest.log" && { echo "the planted fault was blamed on the portal, as it should be"; exit 0; } ;;
    slow:"$SLOW_GUEST") echo "the planted slowness was blamed on the guest, as it should be"; exit 0 ;;
esac
for log in aloop portal feeder sink; do echo "== $log"; tail -n 50 "$OUT/$log.log"; done
echo "fault $FAULT ended as $result"
exit 1

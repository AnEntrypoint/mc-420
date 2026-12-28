#!/bin/sh
set -u
cd "$(dirname "$0")/../.." || exit 1
REMOTE=$PWD/tools/pi-window/bench-remote.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/sys/class/sound/card7" "$T/usb/1-1/1-1:1.0"
failures=0
expect() {
  what=$1
  shift
  if "$@"; then echo "ok   $what"; else echo "FAIL $what"; failures=$((failures + 1)); fi
}
stub() {
  printf '#!/bin/sh\n%s\n' "$2" > "$T/bin/$1"
  chmod 755 "$T/bin/$1"
}
stub rc-service "echo \"\$*\" >> $T/services"
stub pidof "cat $T/pid 2> /dev/null"
stub ip "echo \"\$*\" >> $T/ip"
has() { grep -qx "$2" "$1"; }
export PATH="$T/bin:$PATH" SYS="$T/sys" ALOOP_LOG="$T/log"

sh "$REMOTE" service_stop 1 > "$T/out"
expect 'a stopped service is started again' [ "$(tr '\n' ',' < "$T/services")" = 'aloop stop,aloop start,' ]
expect 'and the part says it ended' has "$T/out" 'done=1'

: > "$T/services"
sh "$REMOTE" service_stop 60 > "$T/out" &
stopping=$!
sleep 1
kill -TERM "$stopping"
wait "$stopping"
expect 'a stop that is cut short starts the service too' has "$T/services" 'aloop start'

sh "$REMOTE" wifi_drop 1 > /dev/null
expect 'Wi-Fi is put up again' [ "$(tail -n 1 "$T/ip")" = 'link set wlan0 up' ]

CABLE_BACKUP=1 CABLE_RETRY=1 sh "$REMOTE" cable 1 > /dev/null
expect 'the cable is put up again' [ "$(grep -c 'link set eth0 up' "$T/ip")" -ge 1 ]
expect 'after it was down' grep -q 'link set eth0 down' "$T/ip"
: > "$T/ip"
CABLE_BACKUP=1 CABLE_RETRY=1 sh "$REMOTE" cable 9 > /dev/null 2>&1 &
TEST=$!
sleep 2
kill -9 "$TEST"
sleep 12
expect 'a killed cable test still leaves the cable up' grep -q 'link set eth0 up' "$T/ip"
SYSRQ="$T/sysrq" sh "$REMOTE" power_cut
expect 'a power cut is one reset without a shutdown' has "$T/sysrq" b

echo 1 > "$T/usb/1-1/authorized"
ln -s "$T/usb/1-1/1-1:1.0" "$T/sys/class/sound/card7/device"
sh "$REMOTE" replug 2 hw:7,0 > "$T/out" &
sleep 1
expect 'the sound card is switched off' has "$T/usb/1-1/authorized" 0
wait
expect 'and on again' has "$T/usb/1-1/authorized" 1

stub nft "echo \"\$*\" >> $T/nft"
printf ' 0: 8489A8C0:24B9 0189A8C0:C350 01\n' > "$T/tcp"
(sleep 1; : > "$T/tcp") &
TCP_TABLE="$T/tcp" sh "$REMOTE" sender_lost 50000 5 > "$T/out"
expect 'a lost sender is seen to be let go' [ "$(sed -n 's/^\(lostAt\|letGoAt\)=//p' "$T/out" | sed -n '1h;2{H;x;s/\n/ /p}' | awk '{ print ($2 - $1 > 0.7 && $2 - $1 < 2) }')" = 1 ]
expect 'only that sender is cut off' grep -q 'tcp sport 50000 tcp dport 9401 drop' "$T/nft"
expect 'and the rule is gone afterwards' [ "$(tail -n 1 "$T/nft")" = 'delete table inet aloop_bench' ]
: > "$T/nft"
printf ' 0: 8489A8C0:24B9 0189A8C0:C350 01\n' > "$T/tcp"
TCP_TABLE="$T/tcp" sh "$REMOTE" sender_lost 50000 30 > /dev/null &
losing=$!
sleep 1
kill -TERM "$losing"
wait "$losing"
expect 'also when it is cut short' [ "$(tail -n 1 "$T/nft")" = 'delete table inet aloop_bench' ]

sleep 30 &
old=$!
echo "$old" > "$T/pid"
echo '[boot] first audio block         16.618 s' > "$T/log"
(sleep 1; echo 4242 > "$T/pid"; echo '[boot] first audio block         99.100 s' >> "$T/log") &
sh "$REMOTE" signal_aloop KILL > "$T/out"
expect 'the kill names the new process' has "$T/out" 'pidAfter=4242'
expect 'and waits for its first sound' grep -q '^audioAt=' "$T/out"
expect 'the old process is gone' [ "$(kill -0 "$old" 2> /dev/null; echo $?)" != 0 ]

sleep 30 &
echo $! > "$T/pid"
sh "$REMOTE" wakes 1 aloop > "$T/out"
expect 'the wakeups of a sleeping process are read twice and equal' [ "$(sed -n 's/^from=//p' "$T/out")" = "$(sed -n 's/^to=//p' "$T/out")" ]
kill "$(cat "$T/pid")"

mkdir -p "$T/sys/class/thermal/thermal_zone0" "$T/sys/devices/system/cpu/cpu0/cpufreq" "$T/sys/devices/platform/soc/soc:firmware"
echo 61300 > "$T/sys/class/thermal/thermal_zone0/temp"
echo 0x50000 > "$T/sys/devices/platform/soc/soc:firmware/get_throttled"
taskset -c 1 sh -c 'while :; do :; done' &
busy=$!
echo "$busy" > "$T/pid"
touch "$T/heat"
sleep 0.2
HEAT_OUT="$T/heat" sh "$REMOTE" heat 2 > "$T/out"
kill "$busy"
expect 'heat reads temperature, no clock and the throttled word' [ "$(grep -c '^s=[0-9.]* 61300 - 0x50000 [0-9]* -$' "$T/out")" = 3 ]
expect 'and the ticks of a thread on core 1' [ "$(sed -n 's/^s=//p' "$T/out" | cut -d' ' -f5 | sort -n | sed -n '1p;$p' | tr '\n' ' ' | awk '{ print ($2 - $1 > 100) }')" = 1 ]
echo "$$" > "$T/pid"
rm "$T/heat"
expect 'heat ends when nobody wants its file any more' [ "$(HEAT_OUT="$T/heat" timeout 5 sh "$REMOTE" heat 30 | grep -c '^s=')" = 0 ]

[ "$failures" -eq 0 ] && echo PASS
exit "$failures"

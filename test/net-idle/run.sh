#!/bin/sh
set -u
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
REPO="$(CDPATH= cd -- "$HERE/../.." && pwd)"
T=$(mktemp -d)
FAILED=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILED=1; }
WATCHER=""
cleanup() { [ -z "$WATCHER" ] || kill "$WATCHER" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT

mkdir -p "$T/bin" "$T/net/wlan0/device/driver" "$T/net/eth0" "$T/rfkill/rfkill0" "$T/rfkill/rfkill1" "$T/run" "$T/modules/brcmfmac/holders/brcmfmac_wcc"
ln -s "$T/modules/brcmfmac" "$T/net/wlan0/device/driver/module"
echo wlan > "$T/rfkill/rfkill0/type"
echo 0 > "$T/rfkill/rfkill0/soft"
echo bluetooth > "$T/rfkill/rfkill1/type"
echo 0 > "$T/rfkill/rfkill1/soft"
echo 0 > "$T/net/eth0/carrier"
printf 'console=serial0,115200\n' > "$T/cmdline"
printf '[wifi]\nradio_idle_seconds = 3\nwired_carrier_seconds = 2\n' > "$T/aloop.conf"
printf '{"link":{"peers":0}}' > "$T/run/status.json"
: > "$T/calls"
for tool in ip rc-service pkill; do
  printf '#!/bin/sh\necho "%s $*" >> "%s/calls"\n' "$tool" "$T" > "$T/bin/$tool"
done
printf '#!/bin/sh\necho "modprobe $*" >> "%s/calls"\ncase "$1" in -r) mv "%s/net/wlan0" "%s/wlan0.gone" ;; *) mv "%s/wlan0.gone" "%s/net/wlan0" ;; esac\n' "$T" "$T" "$T" "$T" "$T" > "$T/bin/modprobe"
printf '#!/bin/sh\ncase "$*" in *info) cat "%s/iwinfo" 2>/dev/null ;; *) cat "%s/stations" 2>/dev/null ;; esac\n' "$T" "$T" > "$T/bin/iw"
printf '\ttype AP\n' > "$T/iwinfo"
chmod +x "$T/bin/"*

idle_env() {
  env PATH="$T/bin:$PATH" CONF="$T/aloop.conf" RUN_DIR="$T/run" CMDLINE="$T/cmdline" SYS_NET="$T/net" SYS_RFKILL="$T/rfkill" POLL=1 WAKE_POLL=1 "$@"
}
wait_for() {
  _n=0
  while [ "$_n" -lt "$2" ]; do
    eval "$1" && return 0
    sleep 0.2
    _n=$((_n + 1))
  done
  return 1
}

echo "aa:bb:cc:dd:ee:ff" > "$T/stations"
idle_env sh "$REPO/image/net-idle.sh" run > "$T/log" 2>&1 &
WATCHER=$!
sleep 5
grep -q "modprobe -r" "$T/calls" && fail "the radio went off while a station was attached" || pass "a station on the AP keeps the radio on"

: > "$T/stations"
printf '{"link":{"peers":2}}' > "$T/run/status.json"
sleep 5
grep -q "modprobe -r" "$T/calls" && fail "the radio went off with two Link peers" || pass "Link peers keep the radio on"

printf '{"link":{"peers":0}}' > "$T/run/status.json"
wait_for 'grep -q "modprobe -r brcmfmac" "$T/calls"' 40 && pass "no peer and no station for the idle time: the driver is unloaded" || fail "the radio stayed on with nothing using it"
[ "$(grep '^modprobe -r' "$T/calls" | head -n 1)" = "modprobe -r brcmfmac_wcc" ] && pass "what holds the driver is unloaded before it" || fail "the driver's holder stayed, so the driver cannot be unloaded"
grep -q "rc-service autoap stop" "$T/calls" && pass "autoap is stopped before the radio goes off" || fail "autoap was not stopped"
[ "$(cat "$T/rfkill/rfkill0/soft")" = 1 ] && pass "rfkill blocks the radio" || fail "rfkill left the radio unblocked"
[ "$(cat "$T/rfkill/rfkill1/soft")" = 0 ] && pass "Bluetooth stays unblocked with Wi-Fi off, so Bluetooth MIDI keeps playing" || fail "Wi-Fi off blocked Bluetooth too"
grep -Eq "modprobe -r (bluetooth|btbcm|hci_uart|btsdio)" "$T/calls" && fail "Wi-Fi off unloaded a Bluetooth driver" || pass "Wi-Fi off unloads only the Wi-Fi driver"
[ "$(cat "$T/run/wifi_role")" = off ] && pass "telemetry's wifi_role reads off" || fail "wifi_role is '$(cat "$T/run/wifi_role" 2>/dev/null)'"
grep -q "ip link set eth0 down" "$T/calls" && pass "Ethernet with no cable is powered down" || fail "Ethernet with no cable stayed up"

idle_env sh "$REPO/image/net-idle.sh" wake
wait_for 'grep -q "rc-service autoap start" "$T/calls"' 25 && pass "the wake brings the radio back and starts autoap" || fail "the wake did not bring the radio back"
grep -q "^modprobe brcmfmac" "$T/calls" && pass "the driver is loaded again" || fail "the driver was not loaded again"
[ "$(cat "$T/rfkill/rfkill0/soft")" = 0 ] && pass "rfkill unblocks the radio" || fail "rfkill still blocks the radio"

: > "$T/calls"
: > "$T/run/wifi-always-on"
sleep 5
grep -q "modprobe -r" "$T/calls" && fail "the radio went off with always-on set" || pass "always-on keeps the radio on with nobody joined"
rm -f "$T/run/wifi-always-on"
wait_for 'grep -q "modprobe -r brcmfmac" "$T/calls"' 40 && pass "without always-on the radio goes off again" || fail "the radio stayed on after always-on was cleared"
: > "$T/run/wifi-always-on"
wait_for 'grep -q "rc-service autoap start" "$T/calls"' 25 && pass "setting always-on brings the radio back" || fail "always-on did not bring the radio back"
rm -f "$T/run/wifi-always-on"
grep -q 'conf_value radio_idle_seconds 300' "$REPO/image/net-idle.sh" && pass "the default window is five minutes" || fail "the default window is not five minutes"

kill "$WATCHER" 2>/dev/null; WATCHER=""
printf 'console=serial0 ip=10.0.0.2::10.0.0.1:255.255.255.0\n' > "$T/cmdline"
printf '[wifi]\nradio_idle_seconds = 3\nwired_carrier_seconds = 2\nwired_back_seconds = 3\n' > "$T/aloop.conf"
echo 1 > "$T/net/eth0/carrier"
: > "$T/calls"
idle_env sh "$REPO/image/net-idle.sh" run > "$T/log2" 2>&1 &
WATCHER=$!
sleep 4
grep -q "ip link set eth0 down" "$T/calls" && fail "a netbooted board powered down its boot link" || pass "a netbooted board keeps Ethernet up"
echo 0 > "$T/net/eth0/carrier"
wait_for 'grep -q "ip link set eth0 up" "$T/calls"' 40 && pass "a netbooted board that loses its port puts it up again by itself" || fail "a netbooted board left its port off"

kill "$WATCHER" 2>/dev/null; WATCHER=""
printf 'console=serial0\n' > "$T/cmdline"
rm -f "$T/run/wifi_role" "$T/run/radio-wake"
[ ! -e "$T/wlan0.gone" ] || mv "$T/wlan0.gone" "$T/net/wlan0"
printf '\ttype managed\n' > "$T/iwinfo"
echo "aa:bb:cc:dd:ee:ff" > "$T/stations"
printf '{"link":{"peers":1}}' > "$T/run/status.json"
: > "$T/calls"
idle_env sh "$REPO/image/net-idle.sh" run > "$T/log3" 2>&1 &
WATCHER=$!
sleep 5
grep -q "modprobe -r" "$T/calls" && fail "a station with a Link peer lost its radio" || pass "a board that is itself a station keeps the radio on while it has a Link peer"
printf '{"link":{"peers":0}}' > "$T/run/status.json"
wait_for 'grep -q "modprobe -r brcmfmac" "$T/calls"' 40 && pass "being a station elsewhere with no Link peer does not count: the radio goes off" || fail "the access point we are joined to kept the radio on"
exit $FAILED

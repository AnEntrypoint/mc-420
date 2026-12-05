#!/bin/bash
set -u
[ $# -ge 1 ] || { echo 'usage: tools/pi-window/window.sh <remote-script> [args]  (password read from ALOOP_PI_PASSWORD_FILE, mode 600)'; exit 2; }
PASSFILE=${ALOOP_PI_PASSWORD_FILE:-/config/.secrets/aloop-pi.pass}
[ "$(stat -c %a "$PASSFILE" 2>/dev/null)" = 600 ] || { echo "password file missing or not mode 600: $PASSFILE"; exit 2; }
SCRIPT=$1; shift
IF=${ALOOP_PI_IF:-wld0}
PHY=${ALOOP_PI_PHY:-phy0}
PI=${ALOOP_PI_HOST:-192.168.4.1}
SELF=${ALOOP_PI_SELF:-192.168.4.230/24}
D=$(mktemp -d)
down() {
  [ -f "$D/wpa.pid" ] && sudo -n kill "$(sudo -n cat "$D/wpa.pid")" 2>/dev/null
  sudo -n iw dev "$IF" del 2>/dev/null
  sudo -n rm -rf "$D"
}
trap down EXIT
trap 'exit 143' TERM INT
printf 'ctrl_interface=/run/wpa_ticker\nnetwork={\n  ssid="ticker"\n  key_mgmt=NONE\n  scan_freq=2437\n  freq_list=2437\n}\n' > "$D/wpa.conf"
printf '#!/bin/sh\ncat "%s"\n' "$PASSFILE" > "$D/ask"
chmod 700 "$D/ask"
if ! iw dev "$IF" info >/dev/null 2>&1; then
  sudo -n iw phy "$PHY" interface add ticker0 type managed || exit 11
  sudo -n udevadm settle
fi
sudo -n ip link set "$IF" up
sudo -n wpa_supplicant -B -i "$IF" -D nl80211 -c "$D/wpa.conf" -P "$D/wpa.pid" -f "$D/wpa.log" >/dev/null || exit 12
for i in $(seq 1 30); do iw dev "$IF" link | grep -q 'SSID: ticker' && break; sleep 1; done
iw dev "$IF" link | grep -q 'SSID: ticker' || { echo NOASSOC; exit 13; }
sudo -n ip addr add "$SELF" dev "$IF" 2>/dev/null
sleep 2
for i in $(seq 1 10); do ping -c1 -W1 -I "$IF" "$PI" >/dev/null 2>&1 && break; done
rc=255
for i in 1 2 3 4; do
  SSH_ASKPASS="$D/ask" SSH_ASKPASS_REQUIRE=force setsid -w ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=15 -o ServerAliveInterval=5 -o ServerAliveCountMax=6 "root@$PI" "${ALOOP_PI_CMD:-sh -s $*}" < "$SCRIPT"
  rc=$?
  [ $rc -ne 255 ] && break
  sleep 3
done
echo "ssh rc=$rc"
exit $rc

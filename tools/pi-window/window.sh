#!/bin/bash
set -u
[ $# -ge 1 ] || { echo 'usage: tools/pi-window/window.sh <remote-script> [args]  (password read from ALOOP_PI_PASSWORD_FILE, mode 600; when the device refuses it, mc420)'; exit 2; }
PASSFILE=${ALOOP_PI_PASSWORD_FILE:-/config/.secrets/aloop-pi.pass}
[ "$(stat -c %a "$PASSFILE" 2>/dev/null)" = 600 ] || { echo "password file missing or not mode 600: $PASSFILE"; exit 2; }
SCRIPT=$1; shift
IF=${ALOOP_PI_IF:-wld0}
PHY=${ALOOP_PI_PHY:-phy0}
PI=${ALOOP_PI_HOST:-192.168.4.1}
SELF=${ALOOP_PI_SELF:-192.168.4.230/24}
D=$(mktemp -d)
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export ALOOP_TICKER_IF="$IF" ALOOP_PI_PHY="$PHY" ALOOP_PI_HOST="$PI" ALOOP_PI_SELF="$SELF"
down() {
  sh "$HERE/ticker-join.sh" down > /dev/null
  rm -rf "$D"
}
trap down EXIT
trap 'exit 143' TERM INT
printf '#!/bin/sh\nif [ -e "%s" ]; then echo mc420; else : > "%s"; cat "%s"; fi\n' "$D/refused" "$D/refused" "$PASSFILE" > "$D/ask"
chmod 700 "$D/ask"
sh "$HERE/ticker-join.sh" up "${ALOOP_PI_WINDOW_S:-3600}" || exit $?
sleep 2
for i in $(seq 1 10); do ping -c1 -W1 -I "$IF" "$PI" >/dev/null 2>&1 && break; done
rc=255
for i in 1 2 3 4; do
  rm -f "$D/refused"
  SSH_ASKPASS="$D/ask" SSH_ASKPASS_REQUIRE=force setsid -w ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=15 -o ServerAliveInterval=5 -o ServerAliveCountMax=6 "root@$PI" "${ALOOP_PI_CMD:-sh -s $*}" < "$SCRIPT"
  rc=$?
  [ $rc -ne 255 ] && break
  sleep 3
done
echo "ssh rc=$rc"
exit $rc

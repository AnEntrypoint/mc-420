#!/bin/sh
set -eu
IFACE="${IFACE:-wlan0}"
WIN="${WIN:-120}"
ST=/run/aloop/status.json
ps_state() { iw dev "$IFACE" get power_save | awk '{ print $3 }'; }
role() { cat /run/aloop/wifi_role 2>/dev/null || echo none; }
mode() { iw dev "$IFACE" info | awk '$1 == "type" { print $2 }'; }
cnt() { grep -o "\"$1\": *[0-9]*" "$ST" | head -1 | grep -o '[0-9]*$'; }
snap() {
    echo "$1 role=$(role) type=$(mode) power_save=$(ps_state) link=$(iw dev "$IFACE" link | head -1 | tr -s ' ') stations=$(iw dev "$IFACE" station dump | grep -c '^Station') xruns_capture=$(cnt xruns_capture) xruns_playback=$(cnt xruns_playback) audio_samples=$(cnt audio_samples)"
}
if [ "$(role)" != sta ] || [ "$(mode)" != managed ]; then
    echo "refused: role=$(role) type=$(mode); needs role sta and type managed"
    exit 2
fi
orig="$(ps_state)"
trap 'iw dev "$IFACE" set power_save "$orig" 2>/dev/null || true' EXIT
for state in on off; do
    iw dev "$IFACE" set power_save "$state"
    snap "start-power-save-$state"
    sleep "$WIN"
    snap "end-power-save-$state"
done
echo "restored power_save=$orig"

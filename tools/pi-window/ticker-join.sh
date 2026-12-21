#!/bin/sh
set -u
IF="${ALOOP_TICKER_IF:-ticker0}"
PHY="${ALOOP_PI_PHY:-phy0}"
PI="${ALOOP_PI_HOST:-192.168.4.1}"
SELF="${ALOOP_PI_SELF:-192.168.4.230/24}"
STATE="${ALOOP_TICKER_STATE:-${XDG_RUNTIME_DIR:-/tmp}/aloop-ticker-$IF}"
LOST_S="${ALOOP_TICKER_LOST_S:-30}"
POLL_S="${ALOOP_TICKER_POLL_S:-5}"

usage() {
  echo "usage: tools/pi-window/ticker-join.sh up [max-seconds] | down"
  echo "  up joins the ticker AP on $IF and leaves by itself when the AP or the Pi is gone $LOST_S s or max-seconds pass (default 3600)"
}

associated() { iw dev "$IF" link 2>/dev/null | grep -q 'SSID: ticker'; }
pi_answers() { ping -c1 -W1 -I "$IF" "$PI" >/dev/null 2>&1; }

down() {
  if [ -f "$STATE/watch.pid" ] && [ "$(cat "$STATE/watch.pid")" != "$$" ]; then
    kill "$(cat "$STATE/watch.pid")" 2>/dev/null
  fi
  [ -f "$STATE/wpa.pid" ] && sudo -n kill "$(sudo -n cat "$STATE/wpa.pid")" 2>/dev/null
  sudo -n ip addr del "$SELF" dev "$IF" 2>/dev/null
  [ -f "$STATE/created" ] && sudo -n iw dev "$IF" del 2>/dev/null
  rm -rf "$STATE" 2>/dev/null || sudo -n rm -rf "$STATE"
  echo "[ticker] down: supplicant stopped, $IF released"
}

watch() {
  deadline=$(( $(date +%s) + $1 ))
  lost=0
  while [ "$(date +%s)" -lt "$deadline" ]; do
    sleep "$POLL_S"
    if associated && pi_answers; then lost=0; else lost=$((lost + POLL_S)); fi
    if [ "$lost" -ge "$LOST_S" ]; then
      echo "[ticker] AP or Pi gone for ${lost}s"
      down
      exit 0
    fi
  done
  echo "[ticker] ${1}s lifetime over"
  down
}

up() {
  life="${1:-3600}"
  mkdir -p "$STATE"
  if ! iw dev "$IF" info >/dev/null 2>&1; then
    sudo -n iw phy "$PHY" interface add "$IF" type managed || exit 11
    : > "$STATE/created"
    sudo -n udevadm settle
  fi
  printf 'ctrl_interface=/run/wpa_ticker\nnetwork={\n  ssid="ticker"\n  key_mgmt=NONE\n  scan_freq=2437\n  freq_list=2437\n  bgscan=""\n}\n' > "$STATE/wpa.conf"
  sudo -n ip link set "$IF" up
  sudo -n wpa_supplicant -B -i "$IF" -D nl80211 -c "$STATE/wpa.conf" -P "$STATE/wpa.pid" -f "$STATE/wpa.log" >/dev/null || { down; exit 12; }
  n=0
  while [ "$n" -lt 30 ] && ! associated; do sleep 1; n=$((n + 1)); done
  associated || { echo NOASSOC; down; exit 13; }
  sudo -n ip addr add "$SELF" dev "$IF" 2>/dev/null
  setsid sh "$0" watch "$life" < /dev/null > "$STATE/watch.log" 2>&1 &
  echo $! > "$STATE/watch.pid"
  echo "[ticker] up on $IF for at most ${life}s; leaves when the AP or the Pi is gone ${LOST_S}s"
}

case "${1:-}" in
  up) shift; up "$@" ;;
  down) down ;;
  watch) shift; watch "$@" ;;
  *) usage; exit 2 ;;
esac

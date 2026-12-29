#!/bin/sh

set -eu

IFACE="eth0"
ROOT="/srv/tftp/aloop-netboot"
SERVER="192.168.137.1"
NET="192.168.137.0"
MODE="standalone"
LOGS="/tmp"

usage() {
  cat <<'USAGE'
usage: sudo image/serve-netboot.sh [--iface IFACE] [--root DIR] [--server IP] [--net NET] [--logs DIR] [--proxy]

  --iface    interface cabled to the Pi           (default eth0)
  --root     the netboot root (build-netboot.sh)  (default /srv/tftp/aloop-netboot)
  --server   this host's IP on that link          (default 192.168.137.1)
  --net      the LAN network                       (default 192.168.137.0)
  --logs     where the dnsmasq and HTTP logs go      (default /tmp)
  --proxy    proxy DHCP instead of standalone (another DHCP server leases)

Build the netboot root with a matching NETBOOT_SERVER so its cmdline HTTP URLs
point back here:  NETBOOT_SERVER=<--server> image/build-netboot.sh

Leave it running; watch the log for the Pi's DHCPACK -> TFTP GETs -> HTTP GETs
of modloop/apkovl. Ctrl-C stops everything.
USAGE
}

while [ $# -gt 0 ]; do
  case "$1" in
    --iface)  IFACE="$2"; shift 2 ;;
    --root)   ROOT="$2"; shift 2 ;;
    --server) SERVER="$2"; shift 2 ;;
    --net)    NET="$2"; shift 2 ;;
    --logs)   LOGS="$2"; shift 2 ;;
    --proxy)  MODE="proxy"; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done

command -v dnsmasq >/dev/null || { echo "dnsmasq not installed (apt-get install dnsmasq)"; exit 2; }
command -v python3 >/dev/null || { echo "python3 needed for the HTTP root server";        exit 2; }
[ -d "$ROOT" ] || { echo "netboot root not found: $ROOT (run image/build-netboot.sh first)"; exit 2; }
[ -f "$ROOT/config.txt" ] || { echo "netboot root looks wrong: no config.txt in $ROOT"; exit 2; }
mkdir -p "$LOGS"
LOG_DNS="$LOGS/aloop-dnsmasq.log"
LOG_HTTP="$LOGS/aloop-http.log"
NIC="${ALOOP_SYS_NET:-/sys/class/net}/$IFACE"
NIC_POWER="$NIC/device/power/control"
WAKE_PID=""

wake_the_port_while_it_has_no_link() {
  while :; do
    [ "$(cat "$NIC/carrier" 2>/dev/null)" = 1 ] || ethtool "$IFACE" >/dev/null 2>&1 || true
    sleep 3
  done
}

if [ -w "$NIC_POWER" ]; then
  echo on > "$NIC_POWER"
  echo "[serve] $IFACE runtime power management off, so a cable plugged in later raises carrier"
elif command -v ethtool >/dev/null; then
  wake_the_port_while_it_has_no_link &
  WAKE_PID=$!
  echo "[serve] $IFACE is asked for its link every 3 s while it has none, so a sleeping NIC sees the Pi come back"
fi
ip link set "$IFACE" up
ip -4 addr show dev "$IFACE" | grep -q "inet $SERVER/" || ip addr add "$SERVER/24" dev "$IFACE"
echo "[serve] $IFACE carries $SERVER/24 (carrier: $(cat /sys/class/net/$IFACE/carrier 2>/dev/null || echo unknown))"

if [ "$MODE" = "standalone" ]; then
  BASE="$(echo "$NET" | sed 's/\.0$//')"
  DHCP="--dhcp-range=${BASE}.50,${BASE}.150,255.255.255.0,1h --dhcp-boot=bootcode.bin"
  echo "[serve] STANDALONE DHCP on $IFACE (${BASE}.50-.150) — ensure NO other DHCP server leases here"
else
  DHCP="--dhcp-range=${NET},proxy"
  echo "[serve] PROXY DHCP on $IFACE for $NET (another DHCP server must lease the Pi)"
fi

cleanup() { [ -z "$WAKE_PID" ] || kill "$WAKE_PID" 2>/dev/null || true; kill "$HTTP_PID" 2>/dev/null || true; kill "$DNS_PID" 2>/dev/null || true; }
trap cleanup INT TERM EXIT

start_http_root_server() {
  ( cd "$ROOT" && exec python3 -m http.server 8080 --bind "$SERVER" ) >"$LOG_HTTP" 2>&1 &
  HTTP_PID=$!
}

start_http_root_server
echo "[serve] HTTP root  http://$SERVER:8080/  (apks / modloop-rpi / apkovl)"

start_dhcp_and_tftp() {
  # shellcheck disable=SC2086
  dnsmasq --keep-in-foreground --log-facility=- --log-dhcp \
    --interface="$IFACE" --bind-interfaces --except-interface=lo \
    --dhcp-authoritative \
    $DHCP \
    --dhcp-vendorclass=set:rpi,PXEClient \
    --dhcp-option-force=tag:rpi,43,"Raspberry Pi Boot" \
    --dhcp-option-force=tag:rpi,66,"$SERVER" \
    --enable-tftp --tftp-root="$ROOT" --tftp-no-fail \
    --port=0 >"$LOG_DNS" 2>&1 &
  DNS_PID=$!
}

start_dhcp_and_tftp
echo "[serve] TFTP root: $ROOT   (Pi requests under <serial>/ — auto-linked below)"
echo "[serve] logs: $LOG_DNS $LOG_HTTP"
echo "[serve] watching for the Pi's DHCP + TFTP + HTTP — Ctrl-C to stop"
echo "[serve] ------------------------------------------------------------"

make_served_tree_world_readable() {
  chmod -R a+rX "$ROOT" 2>/dev/null || true
}

make_served_tree_world_readable

serial_from_tftp_log() {
  grep -oE 'file /[^ ]*' "$LOG_DNS" 2>/dev/null \
         | grep -oE '/[0-9a-f]{8}/[^/]+$' | cut -d/ -f2 | head -n1 || true
}

link_serial_tftp_dir() {
  ( cd "$ROOT" && mkdir -p "$1" && for f in *; do
        [ "$f" = "$1" ] && continue; ln -sf "../$f" "$1/$f"; done )
}

watch_for_serial_tftp_requests() {
  SEEN=""
  while kill -0 "$DNS_PID" 2>/dev/null; do
    SER="$(serial_from_tftp_log)"
    if [ -n "$SER" ] && [ "$SER" != "$SEEN" ] && [ ! -e "$ROOT/$SER" ]; then
      link_serial_tftp_dir "$SER"
      echo "[serve] created per-serial TFTP dir $SER/ -> root (Pi will re-fetch)"
      SEEN="$SER"
    fi
    tail -n 3 "$LOG_DNS" 2>/dev/null | grep -E 'DHCPACK|tftp:' || true
    tail -n 3 "$LOG_HTTP" 2>/dev/null | grep -E '"GET ' || true
    sleep 3
  done
}

watch_for_serial_tftp_requests

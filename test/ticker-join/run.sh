#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
REPO=$PWD
T=$(mktemp -d)
trap '[ -f "$T/sup.pids" ] && kill $(cat "$T/sup.pids") 2>/dev/null; rm -rf "$T"' EXIT
mkdir -p "$T/bin"
cat > "$T/bin/sudo" <<'EOF'
#!/bin/sh
[ "$1" = -n ] && shift
exec "$@"
EOF
cat > "$T/bin/iw" <<EOF
#!/bin/sh
case "\$*" in
  *"interface add"*) : > "$T/iface" ;;
  *" info") [ -f "$T/iface" ] ;;
  *" link") [ -f "$T/ap" ] && printf 'Connected\n\tSSID: ticker\n' || echo 'Not connected.' ;;
  *" del") rm -f "$T/iface" ;;
esac
EOF
cat > "$T/bin/wpa_supplicant" <<EOF
#!/bin/sh
while [ \$# -gt 0 ]; do [ "\$1" = -P ] && P="\$2"; shift; done
sleep 120 > /dev/null 2>&1 &
echo \$! > "\$P"
echo \$! > "$T/sup.pid"
echo \$! >> "$T/sup.pids"
EOF
cat > "$T/bin/ping" <<EOF
#!/bin/sh
[ -f "$T/ap" ]
EOF
printf '#!/bin/sh\nexit 0\n' > "$T/bin/ip"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/udevadm"
chmod +x "$T/bin/"*
export PATH="$T/bin:$PATH" ALOOP_TICKER_STATE="$T/state" ALOOP_TICKER_LOST_S=2 ALOOP_TICKER_POLL_S=1
fail=0
alive() { kill -0 "$(cat "$T/sup.pid")" 2>/dev/null; }
stopped_within() {
  i=0
  while [ "$i" -lt "$1" ]; do alive || { [ ! -d "$T/state" ] && return 0; }; sleep 1; i=$((i + 1)); done
  return 1
}
check() { if "$@"; then echo "ticker-join: $NAME: yes"; else echo "ticker-join: $NAME: NO"; fail=1; fi; }

: > "$T/ap"
sh tools/pi-window/ticker-join.sh up 60 > /dev/null
NAME="supplicant running after up"; check alive
rm -f "$T/ap"
NAME="AP gone: supplicant stopped and state removed within 8 s"; check stopped_within 8

: > "$T/ap"
sh tools/pi-window/ticker-join.sh up 3 > /dev/null
NAME="lifetime over: supplicant stopped within 8 s"; check stopped_within 8

sh tools/pi-window/ticker-join.sh up 60 > /dev/null
sh tools/pi-window/ticker-join.sh down > /dev/null
NAME="down: supplicant stopped at once"; check stopped_within 1

[ "$fail" -eq 0 ] && echo "ticker-join: PASS" || echo "ticker-join: FAIL"
exit "$fail"

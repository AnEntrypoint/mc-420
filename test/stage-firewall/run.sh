#!/bin/sh
set -u
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
REPO="$(CDPATH= cd -- "$HERE/../.." && pwd)"
RULES="$REPO/image/config/stage-firewall.nft"
FAILED=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILED=1; }
[ "$(id -u)" = 0 ] || { echo "run as root: it builds two network namespaces"; exit 2; }

cleanup() {
  ip netns pids pi 2>/dev/null | xargs -r kill 2>/dev/null
  ip netns pids phone 2>/dev/null | xargs -r kill 2>/dev/null
  ip netns del pi 2>/dev/null
  ip netns del phone 2>/dev/null
}
trap cleanup EXIT
cleanup

ip netns add pi
ip netns add phone
ip link add wlan0 netns pi type veth peer name air0 netns phone
ip link add eth0 netns pi type veth peer name wire0 netns phone
ip -n pi addr add 192.168.4.1/24 dev wlan0
ip -n pi addr add 10.77.0.1/24 dev eth0
ip -n phone addr add 192.168.4.2/24 dev air0
ip -n phone addr add 10.77.0.2/24 dev wire0
for ns in pi phone; do ip -n "$ns" link set lo up; done
ip -n pi link set wlan0 up; ip -n pi link set eth0 up
ip -n phone link set air0 up; ip -n phone link set wire0 up

SERVE='
import socket, sys, threading
def tcp(port):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("0.0.0.0", port)); s.listen(8)
    while True:
        c, _ = s.accept(); c.sendall(b"hello"); c.close()
def udp(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("0.0.0.0", port))
    while True:
        d, a = s.recvfrom(512); s.sendto(b"ok", a)
for p in (22, 9401): threading.Thread(target=tcp, args=(p,), daemon=True).start()
for p in (4445, 4446, 20808): threading.Thread(target=udp, args=(p,), daemon=True).start()
threading.Event().wait()
'
ip netns exec pi python3 -I -c "$SERVE" &
sleep 1
ip netns exec pi nft -f "$RULES" || { fail "nft refused $RULES"; exit 1; }
pass "nft loads the stage ruleset"

tcp_reaches() {
  ip netns exec phone python3 -I -c '
import socket, sys
s = socket.socket(); s.settimeout(1.5)
try:
    s.connect((sys.argv[1], int(sys.argv[2]))); sys.exit(0 if s.recv(5) == b"hello" else 1)
except Exception:
    sys.exit(1)
' "$1" "$2"
}
udp_answers() {
  ip netns exec phone python3 -I -c '
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.5)
s.sendto(b"REBOOT:x", (sys.argv[1], int(sys.argv[2])))
try:
    s.recvfrom(16); sys.exit(0)
except Exception:
    sys.exit(1)
' "$1" "$2"
}

tcp_reaches 192.168.4.1 22 && fail "tcp/22 (SSH) answers over Wi-Fi" || pass "tcp/22 (SSH) is dropped over Wi-Fi"
tcp_reaches 10.77.0.1 22 && pass "tcp/22 (SSH) answers over the wire" || fail "tcp/22 (SSH) is closed over the wire"
tcp_reaches 192.168.4.1 9401 && pass "tcp/9401 stays reachable over Wi-Fi, where aloop asks for the token (ADR-113)" || fail "tcp/9401 is dropped over Wi-Fi"
tcp_reaches 10.77.0.1 9401 && pass "tcp/9401 answers over the wire" || fail "tcp/9401 is closed over the wire"
udp_answers 192.168.4.1 4446 && fail "udp/4446 (reboot, MIDI verb) answers over Wi-Fi" || pass "udp/4446 is dropped over Wi-Fi"
udp_answers 10.77.0.1 4446 && pass "udp/4446 answers over the wire" || fail "udp/4446 is dropped over the wire"
udp_answers 192.168.4.1 4445 && pass "udp/4445 telemetry still answers over Wi-Fi" || fail "udp/4445 telemetry is dropped over Wi-Fi"
udp_answers 192.168.4.1 20808 && pass "udp/20808 (Link discovery) still answers over Wi-Fi" || fail "udp/20808 is dropped over Wi-Fi"

OPEN_CONF=$(mktemp)
echo 'wifi_control_ports = open' > "$OPEN_CONF"
ip netns exec pi nft delete table inet aloop_stage
SERVICE=$(sed -n '/init.d\/stage-firewall" <<.SVC.$/,/^SVC$/p' "$REPO/image/lib-boot-tree.sh" | sed '1d;$d' | sed "s|/etc/aloop-stage-firewall.nft|$RULES|; s|/etc/aloop.conf|$OPEN_CONF|")
ip netns exec pi sh -c 'ebegin() { :; }; ewarn() { :; }; eend() { return "$1"; }
eval "$1"
start' service "$SERVICE" || fail "the service does not start with wifi_control_ports = open"
rm -f "$OPEN_CONF"
tcp_reaches 192.168.4.1 22 && fail "wifi_control_ports = open lets the default password in over Wi-Fi" || pass "SSH stays closed over Wi-Fi with wifi_control_ports = open"
udp_answers 192.168.4.1 4446 && pass "udp/4446 opens with wifi_control_ports = open" || fail "wifi_control_ports = open opens nothing"

ip netns exec phone python3 -I -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("0.0.0.0", 8080)); s.listen(1)
c, _ = s.accept(); c.sendall(b"hello"); c.close()
' &
sleep 0.5
ip netns exec pi python3 -I -c '
import socket, sys
s = socket.socket(); s.settimeout(1.5)
try:
    s.connect(("192.168.4.2", 8080)); sys.exit(0 if s.recv(5) == b"hello" else 1)
except Exception:
    sys.exit(1)
' && pass "a connection the Pi opens over Wi-Fi still gets its answer" || fail "the ruleset broke outgoing TCP over Wi-Fi"
exit $FAILED

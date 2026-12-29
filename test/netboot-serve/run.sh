#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/bin" "$T/root" "$T/logs" "$T/net/fake0/device/power"
echo auto > "$T/net/fake0/device/power/control"
: > "$T/root/config.txt"
cat > "$T/bin/dnsmasq" <<'EOF'
#!/bin/sh
case " $* " in
  *" --log-facility=- "*) echo "dnsmasq-tftp: file /srv/root/7bec0617/start4.elf not found for 192.0.2.1" >&2 ;;
esac
sleep 4
EOF
printf '#!/bin/sh\nexec sleep 8\n' > "$T/bin/python3"
printf '#!/bin/sh\nexit 0\n' > "$T/bin/ip"
chmod +x "$T/bin/"*
PATH="$T/bin:$PATH" ALOOP_SYS_NET="$T/net" timeout 20 sh image/serve-netboot.sh --iface fake0 --server 192.0.2.1 --net 192.0.2.0 --root "$T/root" --logs "$T/logs" > "$T/out" 2>&1
fail=0
check() { if eval "$2"; then echo "netboot-serve: $1: yes"; else echo "netboot-serve: $1: NO"; fail=1; fi; }
check "dnsmasq's lines reach the log file" 'grep -q "7bec0617/start4.elf" "$T/logs/aloop-dnsmasq.log"'
check "the board serial is linked from that log" '[ -e "$T/root/7bec0617/config.txt" ]'
check "the NIC's runtime power management is off" '[ "$(cat "$T/net/fake0/device/power/control")" = on ]'
rm -rf "$T/net/fake0/device"
echo 0 > "$T/net/fake0/carrier"
printf '#!/bin/sh\necho "$*" >> "%s/asked"\n' "$T" > "$T/bin/ethtool"
chmod +x "$T/bin/ethtool"
PATH="$T/bin:$PATH" ALOOP_SYS_NET="$T/net" timeout 20 sh image/serve-netboot.sh --iface fake0 --server 192.0.2.1 --net 192.0.2.0 --root "$T/root" --logs "$T/logs" > "$T/out2" 2>&1
check "a port whose power setting cannot be written is asked for its link while it has none" 'grep -qx fake0 "$T/asked"'
[ "$fail" -eq 0 ] && echo "netboot-serve: PASS" || { cat "$T/out"; echo "netboot-serve: FAIL"; }
exit "$fail"

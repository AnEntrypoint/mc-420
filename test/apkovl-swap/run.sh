#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/ovl/etc" "$T/ovl/opt/aloop"
printf '[audio]\nblock_size = 64\nplayback_gate_frames = 960\n' > "$T/ovl/etc/aloop.conf"
printf 'old-binary' > "$T/ovl/opt/aloop/aloop"
chmod 644 "$T/ovl/etc/aloop.conf"
chmod 755 "$T/ovl/opt/aloop/aloop"
( cd "$T/ovl" && tar --owner=0 --group=0 -czf "$T/a.tar.gz" ./etc ./opt && gunzip "$T/a.tar.gz" && tar --owner=0 --group=0 --mode=+x -rf "$T/a.tar" ./opt/aloop/aloop && gzip "$T/a.tar" )
printf 'new-binary-bytes' > "$T/new"
python3 tools/netboot/apkovl-swap.py "$T/a.tar.gz" --set playback_gate_frames=192 --set playback_gate_ceiling_frames=960 --binary "$T/new" > "$T/out.txt"
fail=0
check() { if eval "$2"; then echo "apkovl-swap: $1: yes"; else echo "apkovl-swap: $1: NO"; fail=1; fi; }
mkdir "$T/x"
tar -xzf "$T/a.tar.gz" -C "$T/x" 2>/dev/null
check "the existing key is rewritten in place, once" '[ "$(grep -c "^playback_gate_frames" "$T/x/etc/aloop.conf")" = 1 ] && grep -qx "playback_gate_frames = 192" "$T/x/etc/aloop.conf"'
check "a missing key is added" 'grep -qx "playback_gate_ceiling_frames = 960" "$T/x/etc/aloop.conf"'
check "other keys stay" 'grep -qx "block_size = 64" "$T/x/etc/aloop.conf"'
check "both binary entries carry the new bytes" '[ "$(tar -xzOf "$T/a.tar.gz" ./opt/aloop/aloop)" = "new-binary-bytesnew-binary-bytes" ]'
check "the binary stays executable and root-owned" 'tar -tzvf "$T/a.tar.gz" ./opt/aloop/aloop | tail -1 | grep -q "^-rwxr-xr-x root/root"'
check "the config stays root-owned" 'tar -tzvf "$T/a.tar.gz" ./etc/aloop.conf | grep -q "root/root"'
[ "$fail" -eq 0 ] && echo "apkovl-swap: PASS" || { cat "$T/out.txt"; echo "apkovl-swap: FAIL"; }
exit "$fail"

#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
REPO=$PWD
[ "$(id -u)" = 0 ] || { echo "prebuilt-root mount: run as root (real squashfs, overlay and tmpfs mounts)"; exit 2; }
T=$(mktemp -d)
HTTP_PID=
cleanup() {
  [ -z "$HTTP_PID" ] || kill "$HTTP_PID" 2>/dev/null
  for m in sysroot media/aloop-root media/aloop-rw; do umount "$T/r/$m" 2>/dev/null; done
  rm -rf "$T"
}
trap cleanup EXIT
fails=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

mkdir -p "$T/lower/etc/apk" "$T/lower/usr/share/aloop" "$T/lower/lib/apk/db" "$T/lower/sbin" "$T/ovl/etc" "$T/serve"
echo from-the-prebuilt-root > "$T/lower/etc/marker"
printf 'root:x:0:0:root:/root:/bin/sh\nsshd:x:22:22:sshd:/dev/null:/sbin/nologin\n' > "$T/lower/etc/passwd"
printf 'root:*::0:::::\nsshd:!::0:::::\n' > "$T/lower/etc/shadow"
printf 'P:alpine-base\n\nP:openssh-server\n' > "$T/lower/lib/apk/db/installed"
printf 'root:$6$x$y:19000:0:::::\n' > "$T/ovl/etc/shadow"
echo from-the-overlay > "$T/ovl/etc/refreshed"
tar -C "$T/ovl" -czf "$T/aloop.apkovl.tar.gz" etc
echo 0000 > "$T/lower/usr/share/aloop/root-apkovl.sha256"
mksquashfs "$T/lower" "$T/serve/aloop-root.sqfs" -comp zstd -noappend -quiet >/dev/null
printf 'not a squashfs' > "$T/serve/broken.sqfs"

boot() {
  for m in sysroot media/aloop-root media/aloop-rw; do umount "$T/r/$m" 2>/dev/null; done
  rm -rf "$T/r"
  mkdir -p "$T/r/proc" "$T/r/sysroot" "$T/r/media/mmcblk0p1"
  cp "$T/serve/aloop-root.sqfs" "$T/r/media/mmcblk0p1/"
  printf '%s\n' "$1" > "$T/r/proc/cmdline"
  ROOT="$T/r" OVL="$T/aloop.apkovl.tar.gz" REPO="$REPO" sh -c '
    sysroot="$ROOT/sysroot"
    rootflags="mode=0755"
    is_url() { case "$1" in http://*|https://*|ftp://*) return 0 ;; *) return 1 ;; esac; }
    unpack_apkovl() { tar -C "$2" -zxvf "$1" > /dev/null; }
    . "$REPO/image/config/init-prebuilt-root.sh"
    aloop_root_ro="$ROOT/media/aloop-root"
    aloop_root_rw="$ROOT/media/aloop-rw"
    aloop_mount_prebuilt_root || exit 3
    aloop_unpack_apkovl "$OVL" "$sysroot"
  ' > "$T/out" 2>&1
}

boot "quiet aloop_root=aloop-root.sqfs"
mountpoint -q "$T/r/sysroot" && grep -qx from-the-prebuilt-root "$T/r/sysroot/etc/marker" && pass "the root on the boot medium mounts as squashfs under an overlay" || fail "boot medium mount: $(cat "$T/out")"
grep -q " $T/r/media/aloop-root squashfs ro" /proc/mounts && pass "the prebuilt root is read-only" || fail "squashfs not read-only: $(grep aloop /proc/mounts)"
grep -qx from-the-overlay "$T/r/sysroot/etc/refreshed" && [ -f "$T/r/media/aloop-rw/upper/etc/refreshed" ] && pass "a refreshed overlay lands in the tmpfs layer" || fail "overlay unpack: $(cat "$T/out")"
grep -q '^root:\$6\$x\$y:' "$T/r/sysroot/etc/shadow" && grep -qx 'sshd:!::0:::::' "$T/r/sysroot/etc/shadow" && pass "root keeps the overlay's password and sshd stays locked" || fail "shadow: $(cat "$T/r/sysroot/etc/shadow")"
echo written-at-run-time > "$T/r/sysroot/etc/marker"
unsquashfs -cat "$T/serve/aloop-root.sqfs" etc/marker | grep -qx from-the-prebuilt-root && [ -f "$T/r/media/aloop-rw/upper/etc/marker" ] && pass "writes at run time go to RAM and leave the root untouched" || fail "write went to the root"
grep -qx "prebuilt aloop-root.sqfs" "$T/r/sysroot/etc/aloop-boot-root" && pass "/etc/aloop-boot-root names the prebuilt root" || fail "no /etc/aloop-boot-root"

PORT=18080
(cd "$T/serve" && exec python3 -m http.server "$PORT" --bind 127.0.0.1 >/dev/null 2>&1) &
HTTP_PID=$!
i=0; while [ $i -lt 50 ] && ! wget -q -O /dev/null "http://127.0.0.1:$PORT/aloop-root.sqfs"; do sleep 0.1; i=$((i + 1)); done
boot "ip=dhcp aloop_root=http://127.0.0.1:$PORT/aloop-root.sqfs"
grep -qx from-the-prebuilt-root "$T/r/sysroot/etc/marker" && [ -f "$T/r/media/aloop-rw/aloop-root.sqfs" ] && pass "the netboot root is fetched over HTTP into RAM and mounted" || fail "http root: $(cat "$T/out")"

boot "aloop_root=http://127.0.0.1:$PORT/broken.sqfs"
grep -q "package install instead" "$T/out" && ! mountpoint -q "$T/r/sysroot" && ! mountpoint -q "$T/r/media/aloop-rw" && ! mountpoint -q "$T/r/media/aloop-root" && pass "a root that is not a squashfs leaves nothing mounted for the package install" || fail "broken root: $(cat "$T/out"); $(grep "$T" /proc/mounts)"

boot "aloop_root=http://127.0.0.1:$PORT/missing.sqfs"
grep -q "could not be read" "$T/out" && ! mountpoint -q "$T/r/media/aloop-rw" && pass "a root the server lacks falls back to the package install" || fail "missing root: $(cat "$T/out")"

[ "$fails" -eq 0 ] && echo "prebuilt-root mount: PASS" || echo "prebuilt-root mount: $fails FAIL"
exit "$fails"

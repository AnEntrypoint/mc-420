#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
REPO=$PWD
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fails=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

run_case() {
  rm -rf "$T/root" "$T/calls"
  mkdir -p "$T/root/proc" "$T/root/sysroot/etc" "$T/root/media/mmcblk0p1" "$T/root/media/aloop-rw" "$T/root/tmp"
  printf '%s\n' "$1" > "$T/root/proc/cmdline"
  : > "$T/calls"
  env -i PATH="$PATH" T="$T" REPO="$REPO" MOCK_FAIL="${2:-}" HAVE_FILE="${3:-yes}" busybox sh -c '
    ROOT="$T/root"
    sysroot="$ROOT/sysroot"
    rootflags="mode=0755"
    MOCK=mock
    mock() {
      echo "$*" >> "$T/calls"
      case "$MOCK_FAIL" in
        "") return 0 ;;
      esac
      case "$*" in
        *"$MOCK_FAIL"*) return 1 ;;
      esac
      case "$1" in
        wget) printf hsqs > "$4" ;;
      esac
      return 0
    }
    is_url() { case "$1" in http://*|https://*|ftp://*) return 0 ;; *) return 1 ;; esac; }
    unpack_apkovl() { ovlfiles=/tmp/ovlfiles; tar -C "$2" -zxvf "$1" > "$T/ovlfiles"; }
    apk() { echo "apk $*" >> "$T/calls"; }
    . "$REPO/image/config/init-prebuilt-root.sh"
    aloop_root_ro="$ROOT/media/aloop-root"
    aloop_root_rw="$ROOT/media/aloop-rw"
    [ "$HAVE_FILE" = yes ] && printf hsqs > "$ROOT/media/mmcblk0p1/aloop-root.sqfs"
    if aloop_mount_prebuilt_root; then echo "result mounted $aloop_root_mode"; else echo "result classic $aloop_root_mode"; fi
  ' > "$T/out" 2>&1
}

run_case "console=ttyS0 isolcpus=1,3"
grep -q "result classic packages" "$T/out" && ! grep -q mount "$T/calls" && pass "no aloop_root: nothing is mounted and the package install runs" || fail "no aloop_root: $(cat "$T/out")"

run_case "console=ttyS0 aloop_root=aloop-root.sqfs quiet"
grep -q "result mounted prebuilt" "$T/out" && pass "aloop_root on the boot medium: the prebuilt root is mounted" || fail "boot medium root: $(cat "$T/out")"
grep -q "mount -t squashfs -o ro,loop $T/root/media/mmcblk0p1/aloop-root.sqfs" "$T/calls" && pass "the squashfs is mounted read-only from the boot medium" || fail "squashfs mount: $(cat "$T/calls")"
grep -q "mount -t overlay -o lowerdir=$T/root/media/aloop-root,upperdir=$T/root/media/aloop-rw/upper,workdir=$T/root/media/aloop-rw/work aloop-root $T/root/sysroot" "$T/calls" && pass "the overlay puts a tmpfs over the read-only root at sysroot" || fail "overlay mount: $(cat "$T/calls")"
grep -qx "prebuilt aloop-root.sqfs" "$T/root/sysroot/etc/aloop-boot-root" && pass "the booted system records that it runs the prebuilt root" || fail "no /etc/aloop-boot-root"
grep -q "aloop-root: prebuilt aloop-root.sqfs mounted" "$T/out" && pass "the console says which root booted" || fail "no console line"

run_case "aloop_root=http://192.168.137.1:8080/aloop-root.sqfs"
grep -q "wget -q -O $T/root/media/aloop-rw/aloop-root.sqfs http://192.168.137.1:8080/aloop-root.sqfs" "$T/calls" && grep -q "result mounted prebuilt" "$T/out" && pass "a netboot root is fetched over HTTP into the tmpfs and mounted" || fail "http root: $(cat "$T/calls") $(cat "$T/out")"

run_case "aloop_root=http://192.168.137.1:8080/aloop-root.sqfs" "wget"
grep -q "result classic packages" "$T/out" && grep -q "package install instead: http://192.168.137.1:8080/aloop-root.sqfs could not be read" "$T/out" && pass "a failed download falls back to the package install" || fail "failed download: $(cat "$T/out")"
grep -q "umount $T/root/media/aloop-rw" "$T/calls" && pass "the fallback frees the tmpfs" || fail "tmpfs kept after fallback"

run_case "aloop_root=aloop-root.sqfs" "-t squashfs"
grep -q "result classic packages" "$T/out" && grep -q "is not a squashfs this kernel mounts" "$T/out" && pass "a kernel without the squashfs support falls back to the package install" || fail "squashfs failure: $(cat "$T/out")"

run_case "aloop_root=aloop-root.sqfs" "-t overlay"
grep -q "result classic packages" "$T/out" && grep -q "the overlay mount failed" "$T/out" && grep -q "umount $T/root/media/aloop-root" "$T/calls" && pass "a kernel without overlayfs falls back and unmounts the squashfs" || fail "overlay failure: $(cat "$T/out")"

run_case "aloop_root=aloop-root.sqfs" "" "no"
grep -q "result classic packages" "$T/out" && grep -q "aloop-root.sqfs could not be read" "$T/out" && pass "a boot medium without the root file falls back to the package install" || fail "missing file: $(cat "$T/out")"

network_case() {
  rm -rf "$T/net"
  mkdir -p "$T/net/proc" "$T/net/sys/class/net/eth0" "$T/net/sys/class/net/lo"
  echo 1 > "$T/net/sys/class/net/lo/carrier"
  echo "$3" > "$T/net/sys/class/net/eth0/carrier"
  echo "$2" > "$T/net/proc/cmdline"
  env -i PATH="$PATH" ROOT="$T/net" KOPT_apkovl="$1" REPO="$REPO" busybox sh -c '
    is_url() { case "$1" in http://*|https://*|ftp://*) return 0 ;; *) return 1 ;; esac; }
    . "$REPO/image/config/init-prebuilt-root.sh"
    aloop_everything_comes_from_the_network' > "$T/out" 2>&1
}
HTTP_ROOT=aloop_root=http://192.168.137.1:8080/aloop-root.sqfs
HTTP_OVERLAY=http://192.168.137.1:8080/aloop.apkovl.tar.gz
network_case "$HTTP_OVERLAY" "$HTTP_ROOT" 1 && pass "root and overlay over HTTP with the cable up: no boot medium is searched" || fail "a netboot still searches a boot medium"
network_case "$HTTP_OVERLAY" "$HTTP_ROOT" 0 && fail "no cable: the search was skipped" || pass "no cable: the boot medium is searched as before"
network_case "" "aloop_root=aloop-root.sqfs" 1 && fail "an SD boot skipped the search for its card" || pass "an SD boot searches its card, cable or not"
network_case "$HTTP_OVERLAY" "quiet" 1 && fail "no prebuilt root: the search was skipped" || pass "without a prebuilt root the search stays"

mkdir -p "$T/ovl/etc" "$T/ovl/etc/apk" "$T/sys/etc" "$T/sys/usr/share/aloop" "$T/sys/lib/apk/db" "$T/lower/etc"
printf 'root:x:0:0:root:/root:/bin/sh\nsshd:x:22:22:sshd:/dev/null:/sbin/nologin\n' > "$T/lower/etc/passwd"
printf 'root:x:0:root\nsshd:x:22:\n' > "$T/lower/etc/group"
printf 'root:x:0:0:root:/root:/bin/sh\naloop:x:1000:1000::/home/aloop:/bin/sh\n' > "$T/ovl/etc/passwd"
printf 'root:x:0:root\n' > "$T/ovl/etc/group"
printf 'root:$6$x$y:19000:0:::::\n' > "$T/ovl/etc/shadow"
printf 'openssh-server\nwpa_supplicant\niw\n' > "$T/ovl/etc/apk/world"
tar -C "$T/ovl" -czf "$T/ovl.tar.gz" etc
reset_sys() {
  printf 'root:x:0:0:root:/root:/bin/sh\nsshd:x:22:22:sshd:/dev/null:/sbin/nologin\n' > "$T/sys/etc/passwd"
  printf 'root:x:0:root\nsshd:x:22:\n' > "$T/sys/etc/group"
  printf 'root:$6$x$y:19000:0:::::\nsshd:!::0:::::\n' > "$T/sys/etc/shadow"
}
reset_sys
printf 'P:alpine-base\nV:1\n\nP:openssh-server\nV:1\n\nP:wpa_supplicant\nV:1\n\nP:iw\nV:1\n' > "$T/sys/lib/apk/db/installed"

unpack_case() {
  : > "$T/calls"
  env -i PATH="$PATH" T="$T" REPO="$REPO" BUILT="$1" PKGS="$2" busybox sh -c '
    sysroot="$T/sys"
    is_url() { return 1; }
    unpack_apkovl() { echo "unpack $1" >> "$T/calls"; tar -C "$2" -zxf "$1"; }
    apk() { echo "apk $*" >> "$T/calls"; }
    . "$REPO/image/config/init-prebuilt-root.sh"
    aloop_root_ro="$T/lower"
    aloop_root_mode=prebuilt
    printf "%s\n" "$BUILT" > "$sysroot/usr/share/aloop/root-apkovl.sha256"
    aloop_unpack_apkovl "$T/ovl.tar.gz" "$sysroot"
    echo "result $?"
    pkgs="$PKGS"
    aloop_apk_add --root "$sysroot" --quiet $pkgs
  ' > "$T/out" 2>&1
}

unpack_case "$(sha256sum "$T/ovl.tar.gz" | cut -d' ' -f1)" "openssh-server wpa_supplicant iw alpine-base"
! grep -q unpack "$T/calls" && grep -q "already part of the prebuilt root" "$T/out" && pass "the overlay built into the root is not unpacked again" || fail "identical overlay: $(cat "$T/calls") $(cat "$T/out")"
! grep -q "^apk" "$T/calls" && grep -q "every package of the world is in the prebuilt root" "$T/out" && pass "no package is installed when the root holds the whole world" || fail "apk ran: $(cat "$T/calls")"

reset_sys
unpack_case "0000" "openssh-server wpa_supplicant iw alpine-base"
grep -q "unpack $T/ovl.tar.gz" "$T/calls" && pass "a refreshed overlay is unpacked over the root" || fail "refreshed overlay not unpacked"
grep -qx 'sshd:!::0:::::' "$T/sys/etc/shadow" && grep -q '^root:\$6\$x\$y:' "$T/sys/etc/shadow" && pass "the overlay's shadow keeps root's password and the system accounts stay locked" || fail "shadow: $(cat "$T/sys/etc/shadow")"

grep -q '^sshd:x:22:22:' "$T/sys/etc/passwd" && grep -q '^aloop:x:1000:' "$T/sys/etc/passwd" && grep -q '^sshd:x:22:$' "$T/sys/etc/group" && pass "accounts of the root's packages survive an overlay that ships its own passwd and group" || fail "accounts: $(cat "$T/sys/etc/passwd" "$T/sys/etc/group")"
grep -qx 'aloop:!::0:::::' "$T/sys/etc/shadow" && pass "an overlay account without a password is locked" || fail "aloop not locked: $(cat "$T/sys/etc/shadow")"
[ "$(grep -c '^sshd:' "$T/sys/etc/passwd")" = 1 ] && pass "no account is added twice" || fail "duplicate sshd"

reset_sys
cp "$T/ovl.tar.gz" "$T/ovl.good"
head -c $(($(wc -c < "$T/ovl.good") / 2)) "$T/ovl.good" > "$T/ovl.tar.gz"
unpack_case "0000" "openssh-server wpa_supplicant iw alpine-base"
! grep -q unpack "$T/calls" && grep -q "is damaged: the settings built into the prebuilt root are used" "$T/out" && grep -qx 'result 0' "$T/out" && pass "a damaged overlay leaves the prebuilt root as it was built instead of failing the boot into a reboot loop" || fail "damaged overlay: $(cat "$T/calls") $(cat "$T/out")"
cp "$T/ovl.good" "$T/ovl.tar.gz"

unpack_case "0000" "openssh-server hostapd=2.10-r0 alpine-base"
grep -q "^apk add --root $T/sys --quiet openssh-server hostapd=2.10-r0 alpine-base" "$T/calls" && pass "a package the root lacks is installed from the repository" || fail "missing package not installed: $(cat "$T/calls")"

[ "$fails" -eq 0 ] && echo "prebuilt-root: PASS" || echo "prebuilt-root: $fails FAIL"
exit "$fails"

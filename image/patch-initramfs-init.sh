#!/bin/sh
set -eu
IMG="${1:?usage: patch-initramfs-init.sh <initramfs.gz>}"
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
IMG="$(CDPATH= cd -- "$(dirname -- "$IMG")" && pwd)/$(basename -- "$IMG")"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

archive() { if command -v cpio >/dev/null 2>&1; then cpio "$@"; else busybox cpio "$@"; fi; }

mkdir "$WORK/in" "$WORK/out"
(cd "$WORK/in" && gzip -dc "$IMG" | archive -i init) 2>/dev/null
[ -s "$WORK/in/init" ] || { echo "[patch-init] ERROR: no /init in $IMG" >&2; exit 1; }
gzip -dc "$IMG" > "$WORK/unpacked"
if grep -aq '^self_recover() {' "$WORK/unpacked" && grep -aq '^aloop_everything_comes_from_the_network() {' "$WORK/unpacked"; then
  echo "[patch-init] $IMG already reboots instead of opening a shell and boots the prebuilt root"
  exit 0
fi

awk -v recovery="$HERE/config/init-self-recovery.sh" -v prebuilt="$HERE/config/init-prebuilt-root.sh" '
  function put(file,   line) { while ((getline line < file) > 0) print line; close(file) }
  /^# some helpers$/ { put(recovery); put(prebuilt); helped++ }
  /^exec switch_root / || /^[ \t]+exec switch_root / { print "watchdog_hand_over"; handed++ }
  /^[ \t]*ebegin "(Loading boot drivers|Mounting boot media|Loading user settings from)/ { print "watchdog_progress"; progressed++ }
  /^[ \t]*ebegin "Installing packages to root filesystem/ { print "watchdog_progress_slow"; progressed++ }
  /^# read the kernel options/ { print "watchdog_begin"; begun++ }
  /^[ \t]*(exec )?\/bin\/busybox sh$/ { sub(/(exec )?\/bin\/busybox sh$/, "self_recover"); shells++ }
  /^ebegin "Mounting boot media"/ { searching = 1 }
  searching && /^\$MOCK nlplug-findfs / { sub(/^/, "aloop_everything_comes_from_the_network || "); searching = 0; searches++ }
  /wget -O "\$ovl" "\$url" \|\| ovl=$/ { sub(/\|\| ovl=$/, "|| self_recover"); fetches++ }
  /^\$MOCK mount -t tmpfs -o \$rootflags tmpfs \$sysroot$/ { print "aloop_mount_prebuilt_root ||"; sysrooted++ }
  /^\tapk add --root \$sysroot --initdb --quiet$/ { sub(/apk add/, "aloop_root_is_prebuilt || apk add"); dbinits++ }
  /^\tunpack_apkovl "\$ovl" \$sysroot$/ { sub(/unpack_apkovl/, "aloop_unpack_apkovl"); unpacks++ }
  /^\tapk add --root \$sysroot \$repo_opt \$apkflags \$pkgs/ { sub(/apk add/, "aloop_apk_add"); installs++ }
  { print }
  END {
    if (helped != 1 || begun != 1 || handed != 2 || fetches != 1 || shells < 4 || progressed != 4 || sysrooted != 1 || dbinits != 1 || unpacks != 1 || installs != 2 || searches != 1) {
      printf "[patch-init] ERROR: this init is not the one the patch knows (helpers %d, start %d, hand-over %d, fetch %d, shells %d, progress marks %d, sysroot mount %d, apk db init %d, overlay unpack %d, package installs %d, boot media searches %d)\n", helped, begun, handed, fetches, shells, progressed, sysrooted, dbinits, unpacks, installs, searches > "/dev/stderr"
      exit 1
    }
  }' "$WORK/in/init" > "$WORK/out/init"
chmod 755 "$WORK/out/init"
sh -n "$WORK/out/init"

(cd "$WORK/out" && echo init | archive -o -H newc 2>/dev/null | gzip -9) > "$WORK/extra.gz"
cat "$IMG" "$WORK/extra.gz" > "$WORK/new"
cat "$WORK/new" > "$IMG"
echo "[patch-init] $IMG: a failed boot step reboots; the hardware watchdog (15 s) resets a boot step that makes no progress for 60 s (120 s for the package install) and keeps feeding 45 s past switch_root; with aloop_root= on the command line the prebuilt squashfs root is mounted read-only under a tmpfs and no package is installed"

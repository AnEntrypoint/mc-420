#!/bin/sh
set -eu
IMG="${1:?usage: initramfs-self-recovery.sh <initramfs.gz>}"
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
IMG="$(CDPATH= cd -- "$(dirname -- "$IMG")" && pwd)/$(basename -- "$IMG")"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

archive() { if command -v cpio >/dev/null 2>&1; then cpio "$@"; else busybox cpio "$@"; fi; }

mkdir "$WORK/in" "$WORK/out"
(cd "$WORK/in" && gzip -dc "$IMG" | archive -i init) 2>/dev/null
[ -s "$WORK/in/init" ] || { echo "[self-recovery] ERROR: no /init in $IMG" >&2; exit 1; }
if gzip -dc "$IMG" | grep -aq '^self_recover() {'; then
  echo "[self-recovery] $IMG already reboots instead of opening a shell"
  exit 0
fi

awk -v helpers="$HERE/config/init-self-recovery.sh" '
  function put(file,   line) { while ((getline line < file) > 0) print line; close(file) }
  /^# some helpers$/ { put(helpers); helped++ }
  /^exec switch_root / || /^[ \t]+exec switch_root / { print "watchdog_hand_over"; handed++ }
  /^[ \t]*ebegin "(Loading boot drivers|Mounting boot media|Loading user settings from)/ { print "watchdog_progress"; progressed++ }
  /^[ \t]*ebegin "Installing packages to root filesystem/ { print "watchdog_progress_slow"; progressed++ }
  /^# read the kernel options/ { print "watchdog_begin"; begun++ }
  /^[ \t]*(exec )?\/bin\/busybox sh$/ { sub(/(exec )?\/bin\/busybox sh$/, "self_recover"); shells++ }
  /wget -O "\$ovl" "\$url" \|\| ovl=$/ { sub(/\|\| ovl=$/, "|| self_recover"); fetches++ }
  { print }
  END {
    if (helped != 1 || begun != 1 || handed != 2 || fetches != 1 || shells < 4 || progressed != 4) {
      printf "[self-recovery] ERROR: this init is not the one the patch knows (helpers %d, start %d, hand-over %d, fetch %d, shells %d, progress marks %d)\n", helped, begun, handed, fetches, shells, progressed > "/dev/stderr"
      exit 1
    }
  }' "$WORK/in/init" > "$WORK/out/init"
chmod 755 "$WORK/out/init"
sh -n "$WORK/out/init"

(cd "$WORK/out" && echo init | archive -o -H newc 2>/dev/null | gzip -9) > "$WORK/extra.gz"
cat "$IMG" "$WORK/extra.gz" > "$WORK/new"
cat "$WORK/new" > "$IMG"
echo "[self-recovery] $IMG: a failed boot step reboots; the hardware watchdog (15 s) resets a boot step that makes no progress for 60 s (120 s for the package install), and keeps feeding 45 s past switch_root for aloop to take over"

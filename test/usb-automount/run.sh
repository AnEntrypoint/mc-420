#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
BUSYBOX=$(command -v busybox || true)
[ -n "$BUSYBOX" ] || { echo "no busybox: skipped"; exit 77; }
"$BUSYBOX" --list | grep -qx mdev || { echo "this busybox has no mdev: skipped"; exit 77; }
SUDO=
if [ "$(id -u)" -ne 0 ]; then
  sudo -n true 2>/dev/null || { echo "no root for a chroot: skipped"; exit 77; }
  SUDO="sudo -n"
fi
R=$(mktemp -d)
trap '$SUDO rm -rf "$R"' EXIT
mkdir -p "$R/bin" "$R/usr/local/bin" "$R/dev" "$R/etc" "$R/proc" "$R/tmp" "$R/opt/aloop" "$R/lib/mdev" "$R/media"
cp "$BUSYBOX" "$R/bin/busybox"
for lib in $(ldd "$BUSYBOX" 2>/dev/null | grep -o '/[^ ]*' | sort -u); do
  mkdir -p "$R$(dirname "$lib")"
  cp -L "$lib" "$R$lib"
done
for applet in sh grep basename mkdir cat mv rm; do ln -s busybox "$R/bin/$applet"; done
printf 'root:x:0:0::/:/bin/sh\n' > "$R/etc/passwd"
printf 'root:x:0:\ndisk:x:6:\ncdrom:x:11:\n' > "$R/etc/group"
cp test/usb-automount/alpine-3.20-mdev.conf "$R/etc/mdev.conf"
cp src/usb/usb-automount.sh src/usb/usb-automount-setup.sh "$R/opt/aloop/"
: > "$R/proc/mounts"
cat > "$R/lib/mdev/persistent-storage" <<'STUB'
#!/bin/sh
echo "persistent-storage $ACTION $MDEV" >> /tmp/log
STUB
cat > "$R/usr/local/bin/mount" <<'STUB'
#!/bin/sh
for a in "$@"; do case "$a" in /dev/*) dev=$a ;; /media/*) at=$a ;; esac; done
[ -e "/tmp/fs-$(basename "$dev")" ] || exit 1
echo "$dev $at stub rw 0 0" >> /proc/mounts
echo "mounted $dev" >> /tmp/log
STUB
cat > "$R/usr/local/bin/umount" <<'STUB'
#!/bin/sh
for a in "$@"; do case "$a" in /media/*) at=$a ;; esac; done
grep -v " $at " /proc/mounts > /tmp/mounts.left || true
cat /tmp/mounts.left > /proc/mounts
echo "unmounted $at" >> /tmp/log
STUB
printf '#!/bin/sh\nexit 0\n' > "$R/usr/local/bin/modprobe"
chmod 755 "$R/lib/mdev/persistent-storage" "$R/usr/local/bin/"* "$R/opt/aloop/"*.sh

inside() { $SUDO chroot "$R" /bin/busybox env -i PATH=/usr/local/bin:/bin "$@"; }
disk() {
  name=$1; major=$2; parent=$3
  mkdir -p "$R/sys/class/block" "$R/sys/devices/$parent"
  printf '%s\n' "$major" > "$R/sys/devices/$parent/dev"
  ln -sfn "/sys/devices/$parent" "$R/sys/class/block/$name"
}
hotplug() {
  inside ACTION="$1" DEVPATH="/devices/$2" SUBSYSTEM=block /bin/busybox mdev
}
failed=0
want() {
  if [ "$(cat "$R/tmp/log" 2>/dev/null)" = "$(printf '%b' "$2")" ]; then
    echo "PASS $1"
  else
    echo "FAIL $1: the log reads:"
    cat "$R/tmp/log" 2>/dev/null | sed 's/^/    /'
    failed=1
  fi
  $SUDO rm -f "$R/tmp/log"
}

inside /bin/sh /opt/aloop/usb-automount-setup.sh
inside /bin/sh /opt/aloop/usb-automount-setup.sh
want "a boot with no stick mounts nothing" ""
[ "$(grep -c usb-automount "$R/etc/mdev.conf")" = 1 ] && echo "PASS the setup adds its rule once" || { echo "FAIL the setup adds its rule once"; failed=1; }

disk sda 8:0 p/sda
disk sda1 8:1 p/sda/sda1
: > "$R/tmp/fs-sda1"
hotplug add p/sda
want "a stick with a partition table: the disk is left alone and Alpine's own handler still runs" "persistent-storage add sda"
hotplug add p/sda/sda1
want "a stick plugged in while running is mounted" "mounted /dev/sda1\npersistent-storage add sda1"
hotplug remove p/sda/sda1
want "a stick pulled out is unmounted" "unmounted /media/aloop-usb\npersistent-storage remove sda1"

rm -f "$R/tmp/fs-sda1"
disk sdb 8:16 p/sdb
: > "$R/tmp/fs-sdb"
hotplug add p/sdb
want "a stick without a partition table is mounted whole" "mounted /dev/sdb\npersistent-storage add sdb"
hotplug remove p/sdb
want "and unmounted when pulled out" "unmounted /media/aloop-usb\npersistent-storage remove sdb"

rm -rf "$R/dev/sda" "$R/dev/sda1" "$R/dev/sdb"
$SUDO mknod "$R/dev/sdb" b 8 16
inside /bin/sh /opt/aloop/usb-automount-setup.sh
want "a stick without a partition table that is there at boot is mounted" "mounted /dev/sdb"
exit $failed

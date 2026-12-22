#!/bin/sh
set -eu
[ $# -ge 5 ] || { echo "usage: tools/efficiency/boot-vm.sh <qemu-system-aarch64> <netboot-dir> <alpine-virt-dir> <overlay.tar.gz> <work-dir> [dhcp|nodhcp] [seconds]"; exit 2; }
QEMU=$1; NB=$2; VIRT=$3; OVERLAY=$4; OUT=$5; NET=${6:-nodhcp}; SECS=${7:-120}
ROOT="$OUT/root"
rm -rf "$ROOT"
mkdir -p "$ROOT"
for p in alpine-baselayout alpine-baselayout-data alpine-release busybox busybox-binsh busybox-openrc busybox-mdev-openrc mdev-conf musl openrc ifupdown-ng libcap2 libcrypto3 libssl3 zlib openssh-server openssh-server-common openssh-server-common-openrc openssh-keygen libedit libncursesw ncurses-terminfo-base wpa_supplicant libnl3 iw dbus-libs pcsc-lite-libs; do
  for f in "$NB/apks/aarch64/$p"-[0-9]*.apk; do tar -xzf "$f" -C "$ROOT" --exclude='.PKGINFO' --exclude='.SIGN*' --exclude='.*-*' 2>/dev/null || true; done
done
tar -xzf "$OVERLAY" -C "$ROOT"
(cd "$ROOT" && gzip -dc "$VIRT/initramfs-virt" | cpio -idmu --quiet 'lib/modules/*')
cat > "$ROOT/init" <<'INIT'
#!/bin/busybox sh
/bin/busybox --install -s
mount -t proc proc /proc
mount -t sysfs sys /sys
mount -t devtmpfs dev /dev
modprobe virtio_pci
modprobe virtio_net
modprobe af_packet
(
  seen=" "
  while :; do
    now=$(cut -d' ' -f1 /proc/uptime)
    for s in $(ls /run/openrc/starting /run/openrc/started 2>/dev/null | grep -v :) aloop-process; do
      case "$seen" in *" $s "*) continue ;; esac
      if [ "$s" = aloop-process ]; then pidof aloop >/dev/null || continue
      elif [ ! -e "/run/openrc/started/$s" ]; then continue; fi
      seen="$seen$s "
      echo "BOOTVM $now $s" > /dev/console
    done
    sleep 0.2
  done
) &
exec /sbin/init
INIT
chmod 755 "$ROOT/init"
(cd "$ROOT" && find . | cpio -o -H newc --quiet --owner 0:0) | gzip -1 > "$OUT/initramfs.gz"
case "$NET" in
  dhcp) NETDEV=user,id=n ;;
  *) NETDEV=hubport,id=n,hubid=0 ;;
esac
timeout "$SECS" "$QEMU" -M virt,gic-version=2 -cpu cortex-a53 -smp 4 -m 1024 -nographic -no-reboot -nic none \
  -netdev "$NETDEV" -device virtio-net-pci,netdev=n,romfile= -kernel "$VIRT/vmlinuz-virt" -initrd "$OUT/initramfs.gz" \
  -append "console=ttyAMA0 quiet" < /dev/null > "$OUT/console.txt" 2>&1 || true
grep -a -o 'BOOTVM.*' "$OUT/console.txt" | tr -d '\r'

set -e
B=/media/mmcblk0p1
mount -o remount,rw $B
trap 'sync; mount -o remount,ro $B' EXIT
swap() {
  mv "$B/$1" "$B/swap.tmp"
  mv "$B/$2" "$B/$1"
  mv "$B/swap.tmp" "$B/$2"
}
for f in vmlinuz initramfs modloop; do swap boot/$f-rpi boot/$f-trial; done
swap aloop.apkovl.tar.gz trial.ovl.gz
sync
md5sum $B/boot/vmlinuz-rpi $B/boot/modloop-rpi $B/boot/initramfs-rpi $B/aloop.apkovl.tar.gz $B/boot/vmlinuz-trial $B/trial.ovl.gz
echo promoted: the previous set is now the tryboot set

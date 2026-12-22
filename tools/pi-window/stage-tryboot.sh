#!/bin/sh
set -eu
TREE=$1
OUT=$2
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
mkdir "$D/boot"
cp "$TREE/boot/vmlinuz-rpi" "$D/boot/vmlinuz-trial"
cp "$TREE/boot/initramfs-rpi" "$D/boot/initramfs-trial"
cp "$TREE/boot/modloop-rpi" "$D/boot/modloop-trial"
cp "$TREE/aloop.apkovl.tar.gz" "$D/trial.ovl.gz"
mkdir "$D/factory-kits"
if [ -f "$TREE/factory-kits.tar" ]; then tar -C "$D" -xf "$TREE/factory-kits.tar"; fi
printf '%s apkovl=/media/mmcblk0p1/trial.ovl.gz panic=10\n' "$(tr -d '\n' < "$TREE/cmdline.txt")" > "$D/cmdline-trial.txt"
sed -e 's|^kernel=.*|kernel=boot/vmlinuz-trial|' -e 's|^initramfs .*|initramfs boot/initramfs-trial|' "$TREE/config.txt" > "$D/tryboot.txt"
echo 'cmdline=cmdline-trial.txt' >> "$D/tryboot.txt"
tar -C "$D" -cf "$OUT" boot factory-kits trial.ovl.gz cmdline-trial.txt tryboot.txt

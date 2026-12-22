#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
mkdir -p .host-tests/usb .host-tests/stick
sudo sysctl -q -w vm.mmap_rnd_bits=28
sudo mount -t tmpfs -o size=256m,mode=777 tmpfs .host-tests/usb
dd if=/dev/zero of=.host-tests/stick.img bs=1M count=512 status=none
tools/ci-image/run.sh 'mkfs.vfat -F 32 .host-tests/stick.img > /dev/null'
sudo mount -o loop,uid="$(id -u)" .host-tests/stick.img .host-tests/stick
BITS=$(sudo sysctl -n vm.mmap_rnd_bits)
[ -z "${GITHUB_ENV:-}" ] || echo "ALOOP_MMAP_RND_BITS=$BITS" >> "$GITHUB_ENV"
echo "tmpfs at .host-tests/usb, FAT32 at .host-tests/stick, vm.mmap_rnd_bits=$BITS"

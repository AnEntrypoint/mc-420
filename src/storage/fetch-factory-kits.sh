#!/bin/sh
set -eu
KITS=/run/aloop/factory-kits
[ -d "$KITS" ] && exit 0
overlay=$(sed -n 's/.*apkovl=\(http:[^ ]*\)\/[^ /]*.*/\1/p' /proc/cmdline)
[ -n "$overlay" ] || exit 0
mkdir -p /run/aloop
rm -rf "$KITS.part"
mkdir "$KITS.part"
wget -q -T 20 -O - "$overlay/factory-kits.tar" | tar -x -C "$KITS.part"
mv "$KITS.part/factory-kits" "$KITS"
rmdir "$KITS.part"

#!/bin/sh
set -eu
CARD="${1:?usage: sd-boot-time-card.sh <mounted boot partition of the card> [undo]}"
OVERLAY="$CARD/aloop.apkovl.tar.gz"
KEPT="$CARD/overlay-as-flashed.gz"
[ -f "$CARD/config.txt" ] && [ -f "$OVERLAY" ] || { echo "$CARD is not the boot partition of an MC-420 card"; exit 2; }
if [ "${2:-}" = undo ]; then
  [ -f "$KEPT" ] || { echo "the card is as it was flashed"; exit 0; }
  mv "$KEPT" "$OVERLAY"
  sync
  echo "the card is as it was flashed again"
  exit 0
fi
[ ! -f "$KEPT" ] || { echo "the card already answers on its network socket"; exit 0; }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
gzip -dc "$OVERLAY" > "$WORK/overlay.tar"
mkdir -p "$WORK/add/etc/network" "$WORK/add/etc/runlevels/default"
printf 'auto lo\niface lo inet loopback\n\nauto eth0\niface eth0 inet dhcp\n' > "$WORK/add/etc/network/interfaces"
ln -s /etc/init.d/networking "$WORK/add/etc/runlevels/default/networking"
tar -C "$WORK/add" --owner=0 --group=0 -rf "$WORK/overlay.tar" ./etc/network/interfaces ./etc/runlevels/default/networking
gzip -9 "$WORK/overlay.tar"
cp "$OVERLAY" "$KEPT"
cp "$WORK/overlay.tar.gz" "$OVERLAY"
sync
echo "the card now asks for an address on its network socket, after the sound has started; each start also unpacks the changed overlay, so take the headline figure from the card as flashed ($0 $CARD undo)"

#!/bin/sh
set -eu
[ $# -eq 2 ] || { echo "usage: tools/audio/netboot-variants.sh <aloop.apkovl.tar.gz> <served netboot root>"; exit 2; }
OVERLAY=$1
ROOT=$2
REPO=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
. "$REPO/image/pack-apkovl.sh"
[ -f "$ROOT/aloop.apkovl.tar.gz" ] || { echo "$ROOT serves no aloop.apkovl.tar.gz"; exit 2; }
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM
mkdir "$WORK/tree"
tar -xzf "$OVERLAY" -C "$WORK/tree"

serve() {
  cp "$1" "$ROOT/.$2.new"
  mv "$ROOT/.$2.new" "$ROOT/$2"
}

variant() {
  sed -i -e "s/^playback_gate_frames = .*/playback_gate_frames = $2/" -e "s/^playback_gate_ceiling_frames = .*/playback_gate_ceiling_frames = $3/" "$WORK/tree/etc/aloop.conf"
  [ "$(grep -c -e "^playback_gate_frames = $2\$" -e "^playback_gate_ceiling_frames = $3\$" "$WORK/tree/etc/aloop.conf")" = 2 ] || { echo "$1: the overlay's aloop.conf has no gate lines"; exit 1; }
  pack_apkovl "$WORK/tree" "$WORK/$1.tar"
  gzip -9 "$WORK/$1.tar"
  if apkovl_packed_twice "$WORK/$1.tar.gz"; then echo "$1: a file is packed twice"; exit 1; fi
  serve "$WORK/$1.tar.gz" "aloop.apkovl.$1.tar.gz"
}

variant 960 960 960
variant 192 192 192
variant adaptive 192 960
serve "$OVERLAY" aloop.apkovl.tar.gz
echo "aloop $(sha256sum "$WORK/tree/opt/aloop/aloop" | cut -c1-16)"
ls -l "$ROOT"/aloop.apkovl*.tar.gz

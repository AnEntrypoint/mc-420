#!/bin/sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
TOOLS='throttled retune midi-player oncore reboot-arg'
for t in $TOOLS; do gcc -static -s -O2 -o "$D/$t" "$HERE/$t.c"; done
{
  echo 'set -e'
  for t in $TOOLS; do
    echo "base64 -d <<'B64' | gunzip > /tmp/$t"
    gzip -9 -c "$D/$t" | base64
    echo B64
    echo "chmod 755 /tmp/$t"
  done
  echo 'grep -vE "^(synth_core|debug_tap_seconds|duplex_restart) *=" /etc/aloop.conf > /tmp/aloop.conf.keep'
  echo '/tmp/throttled | head -1; md5sum /opt/aloop/aloop | cut -c1-32'
} > "$D/push.sh"
bash "$HERE/window.sh" "$D/push.sh"

#!/bin/sh
set -eu
CONF=/etc/mdev.conf
RULE='-sd[a-z][0-9]* root:disk 660 */opt/aloop/usb-automount.sh'
if ! grep -qxF -e "$RULE" "$CONF" 2>/dev/null; then
  { printf '%s\n' "$RULE"; cat "$CONF" 2>/dev/null || true; } > "$CONF.aloop"
  mv "$CONF.aloop" "$CONF"
fi

for DEV in /dev/sd[a-z] /dev/sd[a-z][0-9]*; do
  [ -b "$DEV" ] || continue
  MDEV=$(basename "$DEV") /opt/aloop/usb-automount.sh add
done

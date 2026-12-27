#!/bin/sh
set -eu
B="${CARD:-/media/mmcblk0p1}"
PAIRS="boot/vmlinuz-rpi:boot/vmlinuz-trial:boot/vmlinuz-zprev:boot/vmlinuz-znew
boot/initramfs-rpi:boot/initramfs-trial:boot/initramfs-zprev:boot/initramfs-znew
boot/modloop-rpi:boot/modloop-trial:boot/modloop-zprev:boot/modloop-znew
aloop.apkovl.tar.gz:trial.ovl.gz:prev.ovl.gz:new.ovl.gz"
DONE="$B/promote.switched"

refuse() {
  echo "promote refused, nothing changed: $1" >&2
  exit 1
}

booting_trial() { grep -q '^kernel=boot/vmlinuz-trial' "$B/config.txt"; }

each() {
  for _pair in $PAIRS; do
    IFS=: read -r live trial prev new <<PAIR
$_pair
PAIR
    "$1"
  done
}

add_size() {
  [ -f "$B/$trial" ] || refuse "no $trial on the card -- stage a trial first"
  [ -f "$B/$live" ] || refuse "no $live on the card"
  need=$((need + $(wc -c < "$B/$trial") / 1024 + 1))
}

set_aside_and_copy() {
  [ -f "$B/$prev" ] || mv "$B/$live" "$B/$prev"
  cp "$B/$trial" "$B/$new"
  sync
  mv "$B/$new" "$B/$live"
  sync
}

previous_set_becomes_the_trial_set() {
  [ ! -f "$B/$prev" ] || mv "$B/$prev" "$B/$trial"
  sync
}

write_config() {
  cp "$1" "$B/config.txt.new"
  sync
  mv "$B/config.txt.new" "$B/config.txt"
  sync
}

finish() {
  each previous_set_becomes_the_trial_set
  rm -f "$DONE" "$B/config.rpi.txt" "$B/config.trial.txt" "$B/config.txt.new"
  sync
}

mount -o remount,rw "$B"
trap 'sync; mount -o remount,ro "$B"' EXIT

if ! booting_trial; then
  if [ -f "$DONE" ]; then
    finish
    echo finished the interrupted promotion: the previous set is now the tryboot set
    exit 0
  fi
  grep -q '^kernel=boot/vmlinuz-rpi' "$B/config.txt" || refuse "config.txt does not boot boot/vmlinuz-rpi"
  [ -f "$B/cmdline-trial.txt" ] || refuse "no cmdline-trial.txt on the card -- stage a trial first"
  need=2048
  each add_size
  free=$(df -Pk "$B" | awk 'NR == 2 { print $4 }')
  [ "$free" -ge "$need" ] || refuse "$B has $free KiB free and the copy needs $need"
  cp "$B/config.txt" "$B/config.rpi.txt"
  sync
  { sed -e 's|^kernel=.*|kernel=boot/vmlinuz-trial|' -e 's|^initramfs .*|initramfs boot/initramfs-trial|' "$B/config.rpi.txt"
    echo 'cmdline=cmdline-trial.txt'; } > "$B/config.trial.txt"
  write_config "$B/config.trial.txt"
  rm -f "$B/config.trial.txt"
fi

[ -f "$B/config.rpi.txt" ] || refuse "config.txt boots the trial set and there is no config.rpi.txt to return to"
each set_aside_and_copy
: > "$DONE"
sync
write_config "$B/config.rpi.txt"
finish
md5sum "$B/boot/vmlinuz-rpi" "$B/boot/modloop-rpi" "$B/boot/initramfs-rpi" "$B/aloop.apkovl.tar.gz" "$B/boot/vmlinuz-trial" "$B/trial.ovl.gz"
echo promoted: the previous set is now the tryboot set

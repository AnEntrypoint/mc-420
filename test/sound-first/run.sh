#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
. image/sound-first.sh
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
FAILED=0
overlay() {
  rm -rf "$T/o"
  mkdir -p "$T/o/etc/init.d" "$T/o/etc/runlevels/boot" "$T/o/etc/runlevels/default"
  echo "$1" > "$T/o/etc/init.d/aloop"
  : > "$T/o/etc/runlevels/$2/networking"
  tar -C "$T/o" -czf "$T/o.tar.gz" .
}
expect() {
  overlay "$2" "$3"
  if why=$(sound_waits_for_network "$T/o.tar.gz"); then got=waits; else got=first; fi
  if [ "$got" = "$1" ]; then echo "PASS $1: $4"; else echo "FAIL $4: expected $1, got $got ($why)"; FAILED=1; fi
}
grep -q 'tools/netboot/etc/init.d/aloop" "$OVL/etc/init.d/aloop"' image/lib-boot-tree.sh || { echo "FAIL the image no longer ships tools/netboot/etc/init.d/aloop"; exit 1; }
shipped=$(grep '^depend()' tools/netboot/etc/init.d/aloop)
level=$(grep -o 'runlevels/[a-z]*/networking' image/build-netboot.sh | head -1 | cut -d/ -f2)
expect first "$shipped" "$level" "the netboot overlay as shipped"
expect waits "$shipped" boot "networking in the boot runlevel"
expect waits 'depend() { after local; need localmount; before autoap networking sshd; }' default "after local, which is after everything"
expect waits 'depend() { need localmount; before autoap sshd; }' default "no order against networking"
exit $FAILED

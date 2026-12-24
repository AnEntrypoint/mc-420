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
service() {
  awk -v start="init.d/$1\" <<'SVC'" 'index($0, start) { on = 1; next } $0 == "SVC" { on = 0 } on' image/lib-boot-tree.sh
}
started() {
  rm -rf "$T/o"
  mkdir -p "$T/o/etc/init.d" "$T/o/etc/runlevels/boot" "$T/o/etc/runlevels/default"
  printf '%s\n' "$1" > "$T/o/etc/init.d/sound-prep"
  for place in $2; do : > "$T/o/etc/runlevels/$place"; done
  tar -C "$T/o" -czf "$T/o.tar.gz" .
}
judge() {
  if why=$(sound_starts_late "$T/o.tar.gz"); then got=late; else got=first; fi
  if [ "$got" = "$1" ]; then echo "PASS $1: $2"; else echo "FAIL $2: expected $1, got $got ($why)"; FAILED=1; fi
}
prep=$(service sound-prep)
[ -n "$prep" ] || { echo "FAIL the image has no sound-prep service"; exit 1; }
shipped_places=$(sed -n 's/^  for _svc in \(sound-prep.*\); do$/\1/p' image/lib-boot-tree.sh | tr ' ' '\n' | sed 's|^|boot/|' | tr '\n' ' ')
started "$prep" "$shipped_places"
judge first "the services as shipped"
started "$prep" "boot/sound-prep boot/audio-setup default/aloop"
judge late "aloop in the default runlevel, after local"
started "$prep" "boot/sound-prep boot/audio-setup boot/aloop default/aloop"
judge late "aloop in both runlevels"
started 'depend() { need localmount; }' "$shipped_places"
judge late "the USB-C card may come after aloop, which opens it once"

mkdir -p "$T/proc/11" "$T/proc/12" "$T/proc/13" "$T/bin"
echo 'irq/30-xhci_hcd' > "$T/proc/11/comm"
echo 'irq/38-mmc0' > "$T/proc/12/comm"
echo 'xhci-helper' > "$T/proc/13/comm"
printf '#!/bin/sh\necho "$*" >> "%s"\n' "$T/raised" > "$T/bin/chrt"
printf '#!/bin/sh\necho grep >> "%s"\nexec /bin/busybox grep "$@"\n' "$T/greps" > "$T/bin/grep"
printf '#!/bin/sh\necho cat >> "%s"\nexec /bin/busybox cat "$@"\n' "$T/greps" > "$T/bin/cat"
chmod +x "$T/bin/"*
{ sed -n '/^log()/p; /^USB_HOST_IRQS=/p; /^BLUETOOTH_UART_IRQS=/p; /^USB_HOST_IRQ_PRIORITY=/p; /^raise_controller_irq_threads()/,/^}/p' kernel/rt-tune.sh; echo raise_controller_irq_threads; } | sed "s|/proc/|$T/proc/|g" > "$T/raise.sh"
PATH="$T/bin:$PATH" sh "$T/raise.sh" > /dev/null
if [ "$(cat "$T/raised")" = "-f -p 90 11" ]; then echo "PASS only the USB host's interrupt thread is raised to 90"; else echo "FAIL raised: $(cat "$T/raised")"; FAILED=1; fi
if [ "$(wc -l < "$T/greps")" = 1 ]; then echo "PASS one program reads every task's name, however many tasks run"; else echo "FAIL $(wc -l < "$T/greps") programs started to read three names"; FAILED=1; fi
exit $FAILED

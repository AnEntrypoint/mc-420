#!/bin/sh
set -u
cd "$(dirname "$0")/../.."
SCRIPT="$PWD/image/bootloader-update.sh"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fails=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; fails=$((fails + 1)); }
expect() { if eval "$2"; then pass "$1"; else fail "$1: $(cat "$T/out")"; fi; }
number() { printf "$(printf '\\%03o\\%03o\\%03o\\%03o' $(($1 >> 24 & 255)) $(($1 >> 16 & 255)) $(($1 >> 8 & 255)) $(($1 & 255)))"; }

DEFAULTS='BOOT_UART=0
WAKE_ON_GPIO=1
POWER_OFF_ON_HALT=0'
board() {
  rm -rf "$T/media" "$T/dt" "$T/nvmem"
  mkdir -p "$T/media/mmcblk0p1/bootloader-update" "$T/dt/aliases" "$T/dt/chosen/bootloader" "$T/dt/reserved-memory/nvram@0" "$T/nvmem/rmem0" "$T/nvmem/other0" "$T/bin"
  M="$T/media/mmcblk0p1"
  echo image > "$M/bootloader-update/pieeprom.upd"
  printf '%s\nts: 2000\ntarget-soc: 2711\n' "$(sha256sum "$M/bootloader-update/pieeprom.upd" | cut -d' ' -f1)" > "$M/bootloader-update/pieeprom.sig"
  printf '[all]\n%s\n' "$DEFAULTS" > "$M/bootloader-update/replaces.conf"
  printf 'raspberrypi,4-model-b\0brcm,bcm2711\0' > "$T/dt/compatible"
  printf '/reserved-memory/nvram@0\0' > "$T/dt/aliases/blconfig"
  number "$1" > "$T/dt/chosen/bootloader/build-timestamp"
  number "$2" > "$T/dt/chosen/bootloader/update-timestamp"
  ln -s "$T/dt/reserved-memory/nvram@0" "$T/nvmem/rmem0/of_node"
  printf '[all]\n%s\n\0\0' "$3" > "$T/nvmem/rmem0/nvmem"
  echo "${4:-pi4}" > "$T/board"
  printf '#!/bin/sh\necho "$*" >> "%s/mounts"\n' "$T" > "$T/bin/mount"
  chmod 755 "$T/bin/mount"
  : > "$T/mounts"
}
run() { PATH="$T/bin:$PATH" MEDIA_ROOT="$T/media" FIRMWARE_TREE="$T/dt" NVMEM_DEVICES="$T/nvmem" BOARD_FILE="$T/board" sh "$SCRIPT" "$@" > "$T/out" 2>&1; }
staged() { [ -f "$M/pieeprom.upd" ] && [ -f "$M/pieeprom.sig" ]; }
untouched() { [ ! -e "$M/pieeprom.upd" ] && [ ! -e "$M/pieeprom.sig" ] && [ ! -s "$T/mounts" ]; }

expect "the script parses under busybox ash" 'busybox sh -n "$SCRIPT" 2> "$T/out"'
board 1000 1000 "$DEFAULTS"
run status
expect "status reads the board and changes nothing" 'untouched && grep -q "built at 1000" "$T/out" && grep -q "watchdog is not set" "$T/out"'
run stage
expect "an older bootloader with default settings is staged" 'staged && cmp -s "$M/pieeprom.sig" "$M/bootloader-update/pieeprom.sig"'
expect "the boot medium is read-only again afterwards" '[ "$(tail -n1 "$T/mounts")" = "-o remount,ro $M" ]'
run unstage
expect "unstage removes both files" '[ ! -e "$M/pieeprom.upd" ] && [ ! -e "$M/pieeprom.sig" ]'
board 3000 0 "$DEFAULTS"
run stage
expect "a newer bootloader that never recorded an update is left alone" 'untouched && grep -q "newer than the offered" "$T/out"'
board 1000 2000 "$DEFAULTS"
run stage
expect "an update already taken is not staged again" 'untouched'
board 1000 1000 "$DEFAULTS
BOOT_ORDER=0xf21"
run stage
expect "the owner's own settings stop it, by name" 'untouched && grep -q "BOOT_ORDER=0xf21" "$T/out"'
run stage --replace-config
expect "--replace-config accepts losing them" staged
board 1000 1000 "$DEFAULTS"
rm "$T/dt/aliases/blconfig"
run stage
expect "unreadable settings stop it" 'untouched && grep -q "cannot be read" "$T/out"'
board 1000 1000 "$DEFAULTS"
rm "$T/dt/chosen/bootloader/build-timestamp"
run stage
expect "an unknown bootloader age stops it" untouched
board 1000 1000 "$DEFAULTS" pi5
run stage
expect "another board's bootloader is refused" untouched
board 1000 1000 "$DEFAULTS"
printf 'raspberrypi,5-model-b\0brcm,bcm2712\0' > "$T/dt/compatible"
run stage
expect "a Pi 4 card in a Pi 5 stages nothing" untouched
board 1000 1000 "$DEFAULTS"
echo damaged > "$M/bootloader-update/pieeprom.upd"
run stage
expect "a damaged image is not left on the card" '[ ! -e "$M/pieeprom.upd" ] && [ ! -e "$M/pieeprom.sig" ] && grep -q "could not be written" "$T/out"'
rm -rf "$T/media/mmcblk0p1"
run stage
expect "a netbooted board has nothing to stage" 'grep -q "no bootloader-update folder" "$T/out"'
[ "$fails" -eq 0 ] && echo "bootloader-update: PASS" || echo "bootloader-update: $fails FAIL"
exit "$fails"

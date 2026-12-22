#!/bin/sh
set -u
MEDIA_ROOT="${MEDIA_ROOT:-/media}"
FIRMWARE_TREE="${FIRMWARE_TREE:-/sys/firmware/devicetree/base}"
NVMEM_DEVICES="${NVMEM_DEVICES:-/sys/bus/nvmem/devices}"
BOARD_FILE="${BOARD_FILE:-/etc/aloop-board}"
say() { echo "bootloader-update: $*"; }
fail() { say "$*" >&2; exit 1; }

boot_medium() {
  for _dir in "$MEDIA_ROOT"/*/bootloader-update; do
    [ -f "$_dir/pieeprom.upd" ] && { dirname "$_dir"; return 0; }
  done
  return 1
}

big_endian_number() {
  [ -f "$1" ] || return 1
  _hex=$(hexdump -v -e '1/1 "%02x"' "$1")
  [ -n "$_hex" ] && echo $((0x$_hex))
}

running_config() {
  [ -f "$FIRMWARE_TREE/aliases/blconfig" ] || return 1
  _wanted=$(readlink -f "$FIRMWARE_TREE$(tr -d '\000' < "$FIRMWARE_TREE/aliases/blconfig")")
  for _device in "$NVMEM_DEVICES"/*; do
    [ -e "$_device/of_node" ] || continue
    case "$_wanted/" in
      "$(readlink -f "$_device/of_node")/"*) tr -d '\000\377\r' < "$_device/nvmem"; return 0 ;;
    esac
  done
  return 1
}

settings_other_than() {
  grep -E '^[A-Z0-9_]+=' | grep -vxF -f "$1"
}

command="${1:-status}"
MEDIUM=$(boot_medium) || fail "no bootloader-update folder on the boot medium: only the Pi 4 and Pi 5 SD images carry one"
OFFER="$MEDIUM/bootloader-update"
OFFERED_TIME=$(sed -n 's/^ts: //p' "$OFFER/pieeprom.sig")
OFFERED_SOC=$(sed -n 's/^target-soc: //p' "$OFFER/pieeprom.sig")
BUILD_TIME=$(big_endian_number "$FIRMWARE_TREE/chosen/bootloader/build-timestamp") || BUILD_TIME=
UPDATE_TIME=$(big_endian_number "$FIRMWARE_TREE/chosen/bootloader/update-timestamp") || UPDATE_TIME=
CONFIG=$(running_config) || CONFIG=

write_to_medium() {
  mount -o remount,rw "$MEDIUM" || fail "$MEDIUM cannot be made writable"
  "$@"
  _result=$?
  sync
  mount -o remount,ro "$MEDIUM"
  return $_result
}

place_files() {
  cp "$OFFER/pieeprom.upd" "$MEDIUM/pieeprom.upd" && sync \
    && [ "$(sha256sum "$MEDIUM/pieeprom.upd" | cut -d' ' -f1)" = "$(head -n1 "$OFFER/pieeprom.sig")" ] \
    && cp "$OFFER/pieeprom.sig" "$MEDIUM/pieeprom.sig"
}

remove_files() { rm -f "$MEDIUM/pieeprom.upd" "$MEDIUM/pieeprom.sig"; }

case "$command" in
  status)
    say "this board's bootloader was built at ${BUILD_TIME:-unknown}, last updated at ${UPDATE_TIME:-unknown}; the offered one is $OFFERED_TIME"
    [ -n "$CONFIG" ] && echo "$CONFIG"
    if echo "$CONFIG" | grep -q '^BOOT_WATCHDOG_TIMEOUT=[1-9]'; then say "the boot watchdog is set"; else say "the boot watchdog is not set"; fi
    [ ! -f "$MEDIUM/pieeprom.sig" ] || say "an update is staged: the bootloader takes it at the next power-on if it is newer"
    ;;
  stage)
    case "$(cat "$BOARD_FILE" 2>/dev/null)-$OFFERED_SOC" in
      pi4-2711|pi5-2712) ;;
      *) fail "the offered bootloader is for chip $OFFERED_SOC, not for this board" ;;
    esac
    tr '\000' '\n' < "$FIRMWARE_TREE/compatible" 2>/dev/null | grep -qx "brcm,bcm$OFFERED_SOC" || fail "this board does not have the bcm$OFFERED_SOC the offered bootloader is for"
    [ -n "$BUILD_TIME" ] && [ -n "$UPDATE_TIME" ] || fail "the firmware does not say how old this board's bootloader is, so it is left alone"
    [ "$BUILD_TIME" -lt "$OFFERED_TIME" ] || fail "this board's bootloader ($BUILD_TIME) is newer than the offered one ($OFFERED_TIME), so it is left alone"
    [ "$UPDATE_TIME" -lt "$OFFERED_TIME" ] || fail "this board already took an update at $UPDATE_TIME, not older than the offered one ($OFFERED_TIME)"
    if [ "${2:-}" != --replace-config ]; then
      [ -n "$CONFIG" ] || fail "this board's bootloader settings cannot be read; 'stage --replace-config' replaces them unseen"
      OWN_SETTINGS=$(echo "$CONFIG" | settings_other_than "$OFFER/replaces.conf")
      [ -z "$OWN_SETTINGS" ] || fail "these bootloader settings would be lost, 'stage --replace-config' accepts that: $(echo "$OWN_SETTINGS" | tr '\n' ' ')"
    fi
    write_to_medium place_files || { write_to_medium remove_files; fail "the update could not be written to $MEDIUM"; }
    say "staged. Reboot, and keep the power on until the board is up again: a power cut while it writes needs a Raspberry Pi Imager rescue card"
    ;;
  unstage)
    write_to_medium remove_files && say "no update is staged"
    ;;
  *) echo "usage: bootloader-update.sh [status|stage [--replace-config]|unstage]" >&2; exit 2 ;;
esac

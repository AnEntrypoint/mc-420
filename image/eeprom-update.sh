#!/bin/sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
fail() { echo "[eeprom] ERROR: $*" >&2; exit 1; }

[ $# -eq 2 ] || { echo "usage: eeprom-update.sh <pi4|pi5> <out dir>    write the bootloader self-update files and the default settings they replace" >&2; exit 2; }
BOARD="$1"
OUT="$2"
. "$HERE/eeprom.pin"
case "$BOARD" in
  pi4) SOC=$EEPROM_PI4_SOC; IMAGE_BYTES=$EEPROM_PI4_BYTES; IMAGE_PATH=$EEPROM_PI4_PATH; IMAGE_SHA256=$EEPROM_PI4_SHA256 ;;
  pi5) SOC=$EEPROM_PI5_SOC; IMAGE_BYTES=$EEPROM_PI5_BYTES; IMAGE_PATH=$EEPROM_PI5_PATH; IMAGE_SHA256=$EEPROM_PI5_SHA256 ;;
  *) fail "board '$BOARD' has no bootloader EEPROM image here, only pi4 and pi5 do" ;;
esac

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
DOWNLOADS="${EEPROM_DOWNLOADS:-$WORK/downloads}"
mkdir -p "$DOWNLOADS"

sha256_of() { sha256sum "$1" | cut -d' ' -f1; }

fetch_pinned() {
  _file="$DOWNLOADS/$2"
  if [ ! -f "$_file" ]; then
    curl -fsSL --retry 3 --retry-all-errors --max-time 600 -o "$_file.part" "https://raw.githubusercontent.com/$EEPROM_REPO/$EEPROM_COMMIT/$1" \
      || fail "cannot download $1 at $EEPROM_COMMIT"
    mv "$_file.part" "$_file"
  fi
  [ "$(sha256_of "$_file")" = "$2" ] || fail "$1 does not match its pinned sha256 $2"
}

fetch_pinned "$EEPROM_CONFIG_TOOL_PATH" "$EEPROM_CONFIG_TOOL_SHA256"
fetch_pinned "$IMAGE_PATH" "$IMAGE_SHA256"
DEFAULT_IMAGE="$DOWNLOADS/$IMAGE_SHA256"
config_tool() { python3 -I "$DOWNLOADS/$EEPROM_CONFIG_TOOL_SHA256" "$@"; }

[ "$(wc -c < "$DEFAULT_IMAGE" | tr -d ' ')" = "$IMAGE_BYTES" ] || fail "$IMAGE_PATH is not $IMAGE_BYTES bytes"
BUILD_TIMESTAMP=$(LC_ALL=C grep -a -o 'BUILD_TIMESTAMP=[0-9][0-9]*' "$DEFAULT_IMAGE" | sort -u | cut -d= -f2)
echo "$BUILD_TIMESTAMP" | grep -Eqx '[0-9]{10}' || fail "$IMAGE_PATH does not carry exactly one build timestamp"
UPDATE_TIMESTAMP=$((BUILD_TIMESTAMP + EEPROM_CONFIG_REVISION))

config_tool --out "$WORK/default.conf" "$DEFAULT_IMAGE" || fail "cannot read the default config of $IMAGE_PATH"
[ "$(grep '^\[' "$WORK/default.conf")" = "[all]" ] || fail "the default config of $IMAGE_PATH is not one [all] section, so appended keys could miss some boards"

DEFAULT_BOOT_ORDER=$(sed -n 's/^BOOT_ORDER=//p' "$WORK/default.conf")
DEFAULT_BOOT_ORDER="${DEFAULT_BOOT_ORDER:-$EEPROM_BOOT_ORDER_WHEN_UNSET}"
echo "$DEFAULT_BOOT_ORDER" | grep -Eqx '0xf[013-9a-e]{1,6}' \
  || fail "default BOOT_ORDER '$DEFAULT_BOOT_ORDER' does not end in a restart, or already boots from the network"
BOOT_ORDER_NETWORK_LAST="0xf2${DEFAULT_BOOT_ORDER#0xf}"

{
  grep -Ev '^(BOOT_ORDER|BOOT_WATCHDOG_TIMEOUT|ENABLE_SELF_UPDATE)=' "$WORK/default.conf"
  echo "BOOT_ORDER=$BOOT_ORDER_NETWORK_LAST"
  echo "BOOT_WATCHDOG_TIMEOUT=$EEPROM_BOOT_WATCHDOG_SECONDS"
  echo "ENABLE_SELF_UPDATE=1"
} > "$WORK/wanted.conf"

config_tool --config "$WORK/wanted.conf" --timestamp "$UPDATE_TIMESTAMP" --out "$WORK/pieeprom.upd" "$DEFAULT_IMAGE" \
  || fail "cannot write the config into $IMAGE_PATH"
[ "$(wc -c < "$WORK/pieeprom.upd" | tr -d ' ')" = "$IMAGE_BYTES" ] || fail "the written image is not $IMAGE_BYTES bytes"
config_tool --out "$WORK/written.conf" "$WORK/pieeprom.upd" || fail "cannot read back the written image"
cmp -s "$WORK/wanted.conf" "$WORK/written.conf" || fail "the written image does not carry the wanted config"

printf '%s\nts: %s\ntarget-soc: %s\n' "$(sha256_of "$WORK/pieeprom.upd")" "$UPDATE_TIMESTAMP" "$SOC" > "$WORK/pieeprom.sig"

mkdir -p "$OUT"
cp "$WORK/pieeprom.upd" "$WORK/pieeprom.sig" "$OUT/"
cp "$WORK/default.conf" "$OUT/replaces.conf"
echo "[eeprom] $BOARD: ${IMAGE_PATH##*/} with BOOT_ORDER=$BOOT_ORDER_NETWORK_LAST BOOT_WATCHDOG_TIMEOUT=$EEPROM_BOOT_WATCHDOG_SECONDS, update timestamp $UPDATE_TIMESTAMP, in $OUT"

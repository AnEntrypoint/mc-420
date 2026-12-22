#!/bin/sh
set -u
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
. "$REPO/image/eeprom.pin"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
ALREADY_DOWNLOADED="${EEPROM_DOWNLOADS:-}"
export EEPROM_DOWNLOADS="$T/downloads"
mkdir -p "$EEPROM_DOWNLOADS"
[ -z "$ALREADY_DOWNLOADED" ] || cp "$ALREADY_DOWNLOADED"/* "$EEPROM_DOWNLOADS/"
FAILED=0
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: expected '$3', got '$2'"; FAILED=1; fi; }
config_tool() { python3 -I "$EEPROM_DOWNLOADS/$EEPROM_CONFIG_TOOL_SHA256" "$@"; }
value_of() { sed -n "s/^$1=//p" "$2"; }
untouched_keys() { grep -Ev '^(BOOT_ORDER|BOOT_WATCHDOG_TIMEOUT|ENABLE_SELF_UPDATE)=' "$1"; }
sig_line() { sed -n "$1p" "$2/pieeprom.sig"; }

check_board() {
  board=$1; pristine="$EEPROM_DOWNLOADS/$2"; boot_order=$3; build_timestamp=$4; soc=$5; bytes=$6; timestamp_bytes=$7
  out="$T/$board"
  "$REPO/image/eeprom-update.sh" "$board" "$out" || { echo "FAIL $board: the script failed"; FAILED=1; return; }
  config_tool --out "$T/$board.default" "$pristine"
  config_tool --out "$T/$board.written" "$out/pieeprom.upd"
  echo "$board config written:"
  sed 's/^/  /' "$T/$board.written"
  check "$board only the two update files and the settings they replace" "$(ls "$out" | tr '\n' ' ')" "pieeprom.sig pieeprom.upd replaces.conf "
  check "$board settings it replaces" "$(cat "$out/replaces.conf")" "$(cat "$T/$board.default")"
  check "$board image size" "$(wc -c < "$out/pieeprom.upd" | tr -d ' ')" "$bytes"
  check "$board boot watchdog" "$(value_of BOOT_WATCHDOG_TIMEOUT "$T/$board.written")" "$EEPROM_BOOT_WATCHDOG_SECONDS"
  check "$board self-update stays on" "$(value_of ENABLE_SELF_UPDATE "$T/$board.written")" 1
  check "$board network boots last" "$(value_of BOOT_ORDER "$T/$board.written")" "$boot_order"
  check "$board every other default key unchanged" "$(untouched_keys "$T/$board.written")" "$(untouched_keys "$T/$board.default")"
  check "$board no key set twice" "$(grep = "$T/$board.written" | cut -d= -f1 | sort | uniq -d)" ""
  check "$board sig sha256" "$(sig_line 1 "$out")" "$(sha256sum "$out/pieeprom.upd" | cut -d' ' -f1)"
  check "$board sig timestamp is just past the image build" "$(sig_line 2 "$out")" "ts: $((build_timestamp + 1))"
  check "$board sig chip" "$(sig_line 3 "$out")" "target-soc: $soc"
  config_tool --config "$T/$board.default" --out "$T/$board.restored" "$out/pieeprom.upd"
  check "$board only config and update timestamp differ from the release" "$(cmp -l "$pristine" "$T/$board.restored" | wc -l | tr -d ' ')" "$timestamp_bytes"
  "$REPO/image/eeprom-update.sh" "$board" "$T/$board.again" >/dev/null
  check "$board same bytes on every build" "$(cat "$T/$board.again/pieeprom.upd" "$T/$board.again/pieeprom.sig" | sha256sum)" "$(cat "$out/pieeprom.upd" "$out/pieeprom.sig" | sha256sum)"
}

check_refused() {
  name=$1; board=$2
  if "$REPO/image/eeprom-update.sh" "$board" "$T/refused" >/dev/null 2>"$T/refusal"; then check "$name" accepted refused; else check "$name" refused refused; fi
  sed 's/^/  /' "$T/refusal"
  check "$name, nothing written" "$(ls "$T/refused" 2>/dev/null)" ""
}

check_board pi4 "$EEPROM_PI4_SHA256" 0xf241 1794947999 2711 524288 8
check_board pi5 "$EEPROM_PI5_SHA256" 0xf2461 1796195647 2712 2097152 16
for board in pi3 pi-zero2 opi-prime ""; do check_refused "board '$board'" "$board"; done
printf x >> "$EEPROM_DOWNLOADS/$EEPROM_PI4_SHA256"
check_refused "a damaged image" pi4
exit $FAILED

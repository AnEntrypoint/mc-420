#!/bin/sh
set -u
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
REPO="$(CDPATH= cd -- "$HERE/../.." && pwd)"
SCRIPT="$REPO/image/audio-setup.sh"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
FAILED=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; FAILED=1; }

awk -F'|' -v OFS='|' '$1 == "codec-zero" { $6 = "Test Codec HAT" } { print }' "$REPO/config/audio-setups.conf" > "$T/table"

setup() {
  rm -rf "$T/media" "$T/run" "$T/bin"
  mkdir -p "$T/media" "$T/run" "$T/bin"
  printf '[audio]\nsample_rate = 48000\n# instrument_device_match = AIR 192\n' > "$T/aloop.conf"
  printf '%s\n' "$1" > "$T/choice"
  printf '%s\n' "$2" > "$T/board"
  printf '' > "$T/hat"
  printf ' 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n                      bcm2835 Headphones\n' > "$T/cards"
  cat > "$T/bin/amixer" <<'AMIXER'
#!/bin/sh
printf '%s\n' "$*" >> "$AMIXER_LOG"
AMIXER
  chmod +x "$T/bin/amixer"
  : > "$T/amixer.log"
  : > "$T/rebooted"
}

run() {
  PATH="$T/bin:$PATH" TABLE="$T/table" CONF="$T/aloop.conf" CHOICE_FILE="$T/choice" BOARD_FILE="$T/board" \
  BOOT_MEDIA_DIRS="$T/media" RUN_DIR="$T/run" CARDS="$T/cards" HAT_PRODUCT="$T/hat" CARD_WAIT=1 \
  AMIXER_LOG="$T/amixer.log" REBOOT="touch $T/rebooted.yes" sh "$SCRIPT" "$@"
}

setup usb pi4
run prepare >/dev/null
grep -q '^# instrument_device_match = AIR 192$' "$T/aloop.conf" && ! grep -q '^instrument_device_match' "$T/aloop.conf" \
  && pass "usb leaves aloop's own card choice alone" || fail "usb changed instrument_device_match"
grep -qx 'name=usb' "$T/run/audio-setup" && pass "usb is published to the run dir" || fail "run dir does not name usb"

setup pcm5102 pi4
run prepare >/dev/null
grep -qx 'instrument_device_match = snd_rpi_hifiberry_dac' "$T/aloop.conf" && pass "pcm5102 points aloop at the HiFiBerry DAC card" || fail "pcm5102 did not set the card match"
grep -qx 'capture=0' "$T/run/audio-setup" && pass "pcm5102 is published as output only" || fail "pcm5102 capture is not 0"

setup codec-zero pi-zero2
printf 'pcm5102\n' > "$T/media/audio-setup.txt"
: > "$T/media/config.txt"
run prepare >/dev/null
[ "$(cat "$T/media/audio.txt")" = "$(TABLE="$T/table" sh "$SCRIPT" config-lines pcm5102)" ] && grep -qx 'dtoverlay=hifiberry-dac' "$T/media/audio.txt" && pass "a setup named on the boot medium rewrites audio.txt" || fail "audio.txt is '$(cat "$T/media/audio.txt" 2>/dev/null)'"
[ -e "$T/rebooted.yes" ] && pass "a changed overlay reboots once" || fail "no reboot after rewriting audio.txt"
rm -f "$T/rebooted.yes"
run prepare >/dev/null
[ ! -e "$T/rebooted.yes" ] && pass "an overlay already in place does not reboot again" || fail "rebooted although audio.txt already matched"

setup codec-zero pi-zero2
printf 'pcm5102\n' > "$T/media/audio-setup.txt"
: > "$T/media/config.txt"
TABLE="$T/table" sh "$SCRIPT" config-lines codec-zero > "$T/media/audio.txt"
_before=$(cat "$T/media/audio.txt")
( trap '' XFSZ; ulimit -f 0; run prepare > /dev/null 2>&1 )
[ ! -e "$T/rebooted.yes" ] && pass "a card that takes no write does not reboot the board over and over" || fail "rebooted although audio.txt could not be written"
[ "$(cat "$T/media/audio.txt")" = "$_before" ] && pass "a failed write leaves audio.txt as it was" || fail "audio.txt after a failed write is '$(cat "$T/media/audio.txt")'"
rm -f "$T/rebooted.yes"

setup codec-zero pi4
printf '\357\273\277PCM5102\r\n' > "$T/media/audio-setup.txt"
run prepare >/dev/null
grep -qx 'name=pcm5102' "$T/run/audio-setup" && pass "a choice saved by a Windows editor, with its byte order mark and capitals, is read" || fail "the edited choice gave $(grep name= "$T/run/audio-setup")"

setup auto pi-zero2
printf 'Test Codec HAT\000' > "$T/hat"
printf ' 0 [Zero           ]: RPi-simple - RPi Codec Zero\n                      RPi Codec Zero\n' > "$T/cards"
run prepare >/dev/null
grep -qx 'name=codec-zero' "$T/run/audio-setup" && pass "auto picks the Codec Zero from its HAT EEPROM" || fail "auto did not pick codec-zero"
run mixer >/dev/null
_controls=$(TABLE="$T/table" awk -F'|' '$1 == "codec-zero" { print $11 }' "$T/table" | tr ';' '\n' | grep -c .)
grep -qx -- "-q -c 0 cset name=Aux Switch on" "$T/amixer.log" && grep -qx -- "-q -c 0 cset name=DAI Left Source MUX ADC Left" "$T/amixer.log" && [ "$(wc -l < "$T/amixer.log")" -eq "$_controls" ] \
  && pass "the Codec Zero mixer route is set on card 0, all $_controls controls" || { fail "mixer calls:"; cat "$T/amixer.log"; }

setup onboard-jack pi-zero2
printf 'onboard-jack\n' > "$T/media/audio-setup.txt"
printf 'codec-zero\n' > "$T/choice"
run prepare >/dev/null
grep -qx 'name=codec-zero' "$T/run/audio-setup" && pass "a setup not made for the board falls back to the image's own (codec-zero on pi-zero2)" || fail "onboard-jack on a pi-zero2 did not fall back to codec-zero: $(grep name= "$T/run/audio-setup")"

setup onboard-jack pi5
run prepare >/dev/null
grep -qx 'name=usb' "$T/run/audio-setup" && pass "an image whose own setup does not suit the board falls back to usb" || fail "onboard-jack on a pi5 did not fall back to usb"

on_a_board() {
  PATH="$T/bin:$PATH" TABLE="$T/table" CONF="$T/aloop.conf" CHOICE_FILE="$T/choice" BOARD_FILE="$T/board" \
  MEDIA_ROOT="$T/media" RUN_DIR="$T/run" CARDS="$T/cards" HAT_PRODUCT="$T/hat" CARD_WAIT=1 \
  AMIXER_LOG="$T/amixer.log" REBOOT="touch $T/rebooted.yes" sh "$SCRIPT" "$@"
}
setup usb pi5
mkdir -p "$T/media/nvme0n1p1" "$T/media/aloop-usb" "$T/media/sdb1"
printf 'hifiberry-amp\n' > "$T/media/aloop-usb/audio-setup.txt"
on_a_board media > /dev/null && fail "the data drive or a stick without an image was taken for the boot medium" || pass "no image on any medium: none is named"
printf 'pcm5102\n' > "$T/media/nvme0n1p1/audio-setup.txt"
on_a_board prepare 2> /dev/null
grep -qx 'name=pcm5102' "$T/run/audio-setup" && [ "$(on_a_board media)" = "$T/media/nvme0n1p1" ] && pass "a board started from an NVMe disk reads its sound card choice there" || fail "the choice on the NVMe disk was not read"
mkdir -p "$T/media/mmcblk0p1"
: > "$T/media/mmcblk0p1/aloop.apkovl.tar.gz"
printf 'rpi-dacplus\n' > "$T/media/mmcblk0p1/audio-setup.txt"
on_a_board prepare 2> /dev/null
grep -qx 'name=rpi-dacplus' "$T/run/audio-setup" && [ "$(on_a_board media)" = "$T/media/mmcblk0p1" ] && pass "a card is still read first" || fail "the card did not come first"

setup nonsense pi4
run prepare >/dev/null
grep -qx 'name=usb' "$T/run/audio-setup" && pass "an unknown setup name falls back to usb" || fail "unknown name did not fall back"

setup pcm5102 pi4
printf 'token = kept' > "$T/aloop.conf"
run prepare >/dev/null
grep -qx 'token = kept' "$T/aloop.conf" && grep -qx '\[audio\]' "$T/aloop.conf" && grep -qx 'instrument_device_match = snd_rpi_hifiberry_dac' "$T/aloop.conf" \
  && pass "a config without a final newline keeps its last setting and gets the new one" || fail "the last line and the new setting were joined"

for conf in "$REPO"/config/*.conf; do
  [ -z "$(tail -c 1 "$conf")" ] && pass "$(basename "$conf") ends with a newline, so a setting appended to it stands alone" || fail "$(basename "$conf") has no final newline"
done

[ "$(TABLE="$T/table" sh "$SCRIPT" config-lines onboard-jack)" = "dtparam=audio=on" ] && pass "config-lines gives dtparam lines" || fail "config-lines for onboard-jack"
rows=0
for name in $(awk -F'|' 'NR > 1 { print $1 }' "$REPO/config/audio-setups.conf"); do
  rows=$((rows + 1))
  setup_lines=$(TABLE="$REPO/config/audio-setups.conf" sh "$SCRIPT" config-lines "$name")
  odd=$(printf '%s\n' "$setup_lines" | grep -v '^$' | grep -Ev '^(dtoverlay|dtparam)=[A-Za-z0-9_,=.-]+$' || true)
  [ -z "$odd" ] || fail "setup $name gives config.txt lines the firmware would not read: $odd"
  for board in $(awk -F'|' -v n="$name" '$1 == n { gsub(",", " ", $2); print $2 }' "$REPO/config/audio-setups.conf"); do
    TABLE="$REPO/config/audio-setups.conf" sh "$SCRIPT" suits "$name" "$board" || fail "setup $name is listed for $board but does not suit it"
  done
done
[ "$rows" -gt 0 ] && pass "all $rows rows of config/audio-setups.conf give clean config.txt lines and suit their boards" || fail "config/audio-setups.conf has no rows"
exit $FAILED

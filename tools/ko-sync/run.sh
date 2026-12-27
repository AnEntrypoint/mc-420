#!/bin/sh
set -u
HERE=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH='' cd -- "$HERE/../.." && pwd)
[ $# -ge 3 ] || { echo "usage: tools/ko-sync/run.sh <aloop> <out-dir> <seconds> [KO_NAME=value ...]"; exit 2; }
ALOOP=$1; OUT=$2; SECS=$3; shift 3
for setting; do case $setting in KO_VIRTUAL=*) KO_VIRTUAL=${setting#KO_VIRTUAL=}; export KO_VIRTUAL;; KO_KEYBOARD=*) KO_KEYBOARD=${setting#KO_KEYBOARD=};; esac; done
mkdir -p "$OUT/asound/card1" "$OUT/asound/card2" "$OUT/asound/card5"
OUT=$(CDPATH='' cd -- "$OUT" && pwd)
A="$OUT/asound"
printf ' 1 [Key25          ]: USB-Audio - APC Key 25\n                      AKAI professional LLC APC Key 25\n 2 [EP40           ]: USB-Audio - EP-40\n                      teenage engineering EP-40\n 5 [Virtual        ]: Virtual - Virtual\n                      Virtual card\n' > "$A/cards"
printf ' 10: [ 1- 0]: raw midi\n 11: [ 2- 0]: raw midi\n' > "$A/devices"
for c in 1:Key25 2:EP40 5:Virtual; do echo "${c#*:}" > "$A/card${c%%:*}/id"; done
mkdir -p "$A/card5/pcm0p"; echo card: 5 > "$A/card5/pcm0p/info"
if [ "${KO_SHAPE:-}" != playback ]; then
  mkdir -p "$A/card5/pcm0c"; echo card: 5 > "$A/card5/pcm0c/info"; echo 1234:0001 > "$A/card5/usbid"
fi
RUN_DIR=/run/aloop
WALL=$SECS
if [ "${KO_VIRTUAL:-}" = 1 ]; then
  RUN_DIR=$OUT/run
  rm -rf "$RUN_DIR" "$OUT/usb"
  mkdir -p "$RUN_DIR" "$OUT/usb"
  WALL=${KO_WALL_SECONDS:-$((SECS * 4 + 600))}
  [ -n "${KO_VIRTUAL_SOCKET:-}" ] || { KO_VIRTUAL_SECONDS=$SECS; export KO_VIRTUAL_SECONDS; }
  KO_RUN_DIR=$RUN_DIR KO_USB_MOUNT=$OUT/usb KO_OUT_WAV=${KO_OUT_WAV-$OUT/out.wav} KO_VIRTUAL_PROGRAM=$(basename -- "$ALOOP")
  export KO_RUN_DIR KO_USB_MOUNT KO_OUT_WAV KO_VIRTUAL_PROGRAM
fi
KITS=$RUN_DIR/factory-kits
MADE_KITS=
if [ "${KO_SHAPE:-}" = playback ] && [ ! -e "$KITS" ]; then
  mkdir -p "$KITS" && python3 "$HERE/playback-kit.py" "$KITS/kit-07" && MADE_KITS=$KITS
fi
printf 'APC Key 25\nAPC Key 25 MIDI 1\n\nOutput 0\n  Tx bytes     : 0\nInput 0\n  Rx bytes     : 0\n' > "$A/card1/midi0"
printf 'EP-40\nEP-40 MIDI 1\n\nOutput 0\n  Tx bytes     : 0\nInput 0\n  Rx bytes     : 0\n' > "$A/card2/midi0"
echo 09e8:0027 > "$A/card1/usbid"; echo 2367:0011 > "$A/card2/usbid"
if [ "${KO_KEYBOARD:-}" = 1 ]; then
  mkdir -p "$A/card3"
  printf ' 3 [Instrument     ]: USB-Audio - SMK37 Instrument\n                      SMK37 Instrument\n' >> "$A/cards"
  printf ' 12: [ 3- 0]: raw midi\n' >> "$A/devices"
  echo Instrument > "$A/card3/id"; echo 1209:0037 > "$A/card3/usbid"
  printf 'SMK37 Instrument\nSMK37 Instrument MIDI 1\n\nOutput 0\n  Tx bytes     : 0\nInput 0\n  Rx bytes     : 0\n' > "$A/card3/midi0"
fi
# shellcheck disable=SC2086
case $(uname -m) in x86_64) COND_VERSION=GLIBC_2.3.2;; *) COND_VERSION=GLIBC_2.17;; esac
printf '%s {\n  global: pthread_cond_init; pthread_cond_wait; pthread_cond_timedwait; pthread_cond_signal; pthread_cond_broadcast;\n};\n' "$COND_VERSION" > "$OUT/shim.map"
cc -O2 -Wall -Wextra -shared -fPIC ${KO_CFLAGS:-} -Wl,--version-script="$OUT/shim.map" -o "$OUT/shim.so" "$HERE/shim.c" "$HERE/vclock.c" -ldl -lm -lpthread || exit 2
sed -e 's/^instrument_device = .*/instrument_device = hw:Virtual,0/' -e 's/^audio_device = .*/audio_device = none_here/' \
    -e 's/^display = .*/display = off/' -e '/^ *iface_wait_sec/d' -e '/^ *input2_mode/d' "$REPO/config/aloop.conf" > "$OUT/aloop.conf"
printf '\niface_wait_sec = 0\ninput2_mode = passthrough\nhome_fx = %s\nuser_fx = %s\n' "${KO_AUDIO_CORE:-5}" "${KO_USER_CORE:-7}" >> "$OUT/aloop.conf"
[ -z "${KO_GATE:-}" ] || sed -i "s/^playback_gate_frames = .*/playback_gate_frames = $KO_GATE/" "$OUT/aloop.conf"
[ -z "${KO_GATE_CEILING:-}" ] || sed -i "s/^playback_gate_ceiling_frames = .*/playback_gate_ceiling_frames = $KO_GATE_CEILING/" "$OUT/aloop.conf"
[ -z "${KO_PERIODS:-}" ] || sed -i "s/^\[inputs\]/instrument_periods = $KO_PERIODS\n&/" "$OUT/aloop.conf"
[ "${KO_VIRTUAL:-}" != 1 ] || sed -i "s|^usb_mount_point = .*|usb_mount_point = $OUT/usb|" "$OUT/aloop.conf"
grep -qx 'iface_wait_sec = 0' "$OUT/aloop.conf" || { echo "the rig's settings did not reach $OUT/aloop.conf: Link would wait 60 s and the KO would get no clock" >&2; exit 2; }
env "$@" KO_LOG="$OUT/bytes.log" KO_ASOUND="$A" timeout -k 30 -s INT "$WALL" env LD_PRELOAD="$OUT/shim.so" "$ALOOP" --config "$OUT/aloop.conf" > "$OUT/aloop.log" 2>&1
[ -z "$MADE_KITS" ] || [ "$RUN_DIR" != /run/aloop ] || rm -rf "$MADE_KITS"
python3 "$HERE/${KO_REPORT:-analyze.py}" "$OUT"

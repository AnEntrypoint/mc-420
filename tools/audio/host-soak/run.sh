#!/bin/sh
set -u
OUT="$1"; SECS="$2"; ALOOP="$3"; CONF="$4"
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PY=${PYTHON:-python3}
mkdir -p "$OUT"
[ -S "${XDG_RUNTIME_DIR:-}/pulse/native" ] || XDG_RUNTIME_DIR=/run/user/$(id -u)
export XDG_RUNTIME_DIR
export PULSE_SERVER=unix:$XDG_RUNTIME_DIR/pulse/native
cat > "$OUT/asound.conf" <<'EOF'
pcm.!hw {
  @args [ CARD DEV SUBDEV ]
  @args.CARD { type string default "Loopback" }
  @args.DEV { type integer default 0 }
  @args.SUBDEV { type integer default -1 }
  type asym
  playback.pcm { type pulse device "mc420-out" }
  capture.pcm { type pulse device "alsa_output.platform-snd_aloop.0.analog-stereo.monitor" }
}
EOF
sed -e 's/^instrument_device = .*/instrument_device = hw:Loopback,0/' -e 's/^audio_device = .*/audio_device = no_usb_gadget_on_this_host/' "$CONF" > "$OUT/aloop.conf"
PULSE_LATENCY_MSEC=${PULSE_LATENCY_MSEC:-2} ALSA_CONFIG_PATH=/usr/share/alsa/alsa.conf:$OUT/asound.conf timeout -s INT $((SECS + 60)) "$ALOOP" --config "$OUT/aloop.conf" > "$OUT/aloop.log" 2>&1 &
ALOOP_PID=$!
sleep 8
grep -q 'OTG gadget mirror' "$OUT/aloop.log" || { echo "the OTG mirror opened through the hw redirect; the soak would record two copies"; kill -INT "$ALOOP_PID"; echo "SOAK_DONE 3"; exit 3; }
$PY "$HERE/gen.py" "$((SECS + 20))" | pw-cat --playback --raw --format s16 --rate 48000 --channels 2 --latency 64 --target alsa_output.platform-snd_aloop.0.analog-stereo - &
GEN_PID=$!
pw-record -P '{ node.name=mc420-rec node.autoconnect=false }' --format s16 --rate 48000 --channels 4 "$OUT/rec.wav" &
REC_PID=$!
sleep 2
pw-link alsa_output.platform-snd_aloop.0.analog-stereo:monitor_FL mc420-rec:input_FL
pw-link alsa_output.platform-snd_aloop.0.analog-stereo:monitor_FR mc420-rec:input_FR
pw-link mc420-out:monitor_FL mc420-rec:input_RL
pw-link mc420-out:monitor_FR mc420-rec:input_RR
node "$HERE/driver.cjs" "$OUT" "$SECS"
rc=$?
kill -INT "$REC_PID" 2>/dev/null; wait "$REC_PID"
kill "$GEN_PID" 2>/dev/null; wait "$GEN_PID" 2>/dev/null
kill -INT "$ALOOP_PID" 2>/dev/null; wait "$ALOOP_PID" 2>/dev/null
$PY "$HERE/analyze.py" "$OUT" > "$OUT/analysis.json"
echo "SOAK_DONE $rc"

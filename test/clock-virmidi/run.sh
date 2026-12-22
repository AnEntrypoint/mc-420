#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/clock-virmidi
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Werror -pthread ${ALSA_CFLAGS:-} -o "$OUT/clock-virmidi" test/clock-virmidi/witness.cpp src/control/midi_clock.cpp ${ALSA_LIBS:--lasound}
virmidi_card() { sed -n 's/^ *\([0-9][0-9]*\) \[VirMIDI *\].*/\1/p' /proc/asound/cards | head -n 1; }
loaded_here=no
if [ -z "$(virmidi_card)" ]; then
    sudo modprobe snd-virmidi midi_devs=2
    loaded_here=yes
fi
unload() { if [ "$loaded_here" = yes ]; then sudo modprobe -r snd-virmidi snd-seq-virmidi; fi; }
trap unload EXIT
card=$(virmidi_card)
aconnect "Virtual Raw MIDI $card-0:0" "Virtual Raw MIDI $card-1:0"
aconnect -l | grep -A2 "Virtual Raw MIDI $card-0" || true
"$OUT/clock-virmidi" "$card"

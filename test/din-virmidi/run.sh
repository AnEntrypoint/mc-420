#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
OUT=build/din-virmidi
mkdir -p "$OUT"
ALSA_INCLUDE=${ALSA_INCLUDE:-/usr/include}
sudo -n modprobe snd-virmidi midi_devs=2
CARD=$(awk '/\[VirMIDI/ { print $1; exit }' /proc/asound/cards)
[ -n "$CARD" ] || { echo "no VirMIDI card after modprobe"; exit 2; }
aconnect "Virtual Raw MIDI $CARD-1:0" "Virtual Raw MIDI $CARD-0:0" 2>/dev/null || true
g++ -std=c++17 -Wall -Wextra -Werror -I "$ALSA_INCLUDE" -I src/control -I src/storage -o "$OUT/din-virmidi" test/din-virmidi/witness.cpp -l:libasound.so.2
"$OUT/din-virmidi" "$CARD"

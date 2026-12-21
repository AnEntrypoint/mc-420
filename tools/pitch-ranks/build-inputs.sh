#!/bin/sh
set -eu
convention="$1"
out="$2"
work=$(mktemp -d)
mkdir -p "$work/corpus"
cp test-audio-corpus/instruments/*.wav "$work/corpus/"
python3 tools/ceiling-dedup/make_sines.py "$work/sines"
cp "$work/sines/"*.wav "$work/corpus/"
python3 -c 'import math,struct,sys,wave; SR=48000; w=wave.open(sys.argv[1],"wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR); w.writeframes(b"".join(struct.pack("<h", round(0.3*math.sin(2*math.pi*2093.005*i/SR)*32767)) for i in range(3*SR))); w.close()' "$work/corpus/sine_2093.wav"
case "$convention" in
  normalised) node tools/corpus-level/normalise-corpus.mjs --src "$work/corpus" --out "$out" --rms 0.1 ;;
  raw) mkdir -p "$out" && cp "$work/corpus/"*.wav "$out/" ;;
  corpus-gain) python3 tools/corpus-level/scale-corpus.py --src "$work/corpus" --out "$out" --gain 0.00707945784384138 ;;
  *) echo "build-inputs: unknown convention $convention" >&2; exit 2 ;;
esac
rm -rf "$work"

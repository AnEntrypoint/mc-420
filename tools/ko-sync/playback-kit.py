#!/usr/bin/env python3
import json
import math
import os
import struct
import sys
import wave

RATE = 48000
CHIRP_FRAMES = 480
TAIL_FRAMES = 480
LEVEL = 0.25


def chirp_at(frame):
    c = frame / RATE
    return math.sin(2.0 * math.pi * (1000.0 * c + 250000.0 * c * c))


kit = sys.argv[1]
os.makedirs(kit, exist_ok=True)
frames = [chirp_at(i) * LEVEL for i in range(CHIRP_FRAMES)] + [0.0] * TAIL_FRAMES
with wave.open(os.path.join(kit, 'keys.wav'), 'wb') as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(b''.join(struct.pack('<h', int(round(v * 32767))) for v in frames))
with open(os.path.join(kit, 'kit.json'), 'w') as f:
    json.dump({'keys': {'file': 'keys.wav', 'gain': 1.0}, 'slots': {}}, f)

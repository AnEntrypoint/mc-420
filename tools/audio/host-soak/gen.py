import sys
import numpy as np

sr = 48000
seconds = int(sys.argv[1])
t = np.arange(sr) / sr
click = np.zeros(sr)
n = 96
click[:n] = 0.6 * np.sin(2 * np.pi * 4000 * np.arange(n) / sr) * np.hanning(n)
out = sys.stdout.buffer
try:
    for s in range(seconds):
        f = 110.0 * 2 ** ((s % 12) / 12.0)
        tone = 0.18 * np.sin(2 * np.pi * f * (t + s)) + 0.08 * np.sin(2 * np.pi * 2.01 * f * (t + s))
        tone *= 0.6 + 0.4 * np.sin(2 * np.pi * 2.0 * (t + s))
        frame = np.stack([tone, click], axis=1)
        out.write((np.clip(frame, -1, 1) * 32767).astype('<i2').tobytes())
    out.flush()
except BrokenPipeError:
    pass

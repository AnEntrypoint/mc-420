import argparse
import json
import pathlib
import wave

import numpy as np
from scipy.signal import lfilter

SR = 48000
ENV_TAU_S = 0.003
FLOOR = 1e-6
HOLD_SAMPLES = int(35.0 * 0.001 * SR)
BIN_S = 0.1


def read_wav(path):
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 1 or w.getframerate() != SR:
            raise SystemExit(f"{path.name}: expected mono {SR} Hz")
        width = w.getsampwidth()
        raw = w.readframes(w.getnframes())
    if width == 2:
        return np.frombuffer(raw, dtype="<i2").astype(np.float32) / np.float32(32768.0)
    if width == 4:
        return np.frombuffer(raw, dtype="<i4").astype(np.float32) / np.float32(2147483648.0)
    raise SystemExit(f"{path.name}: unsupported sample width {width}")


def ready_mask(x):
    pole = np.float32(np.exp(np.float32(-1.0) / np.float32(ENV_TAU_S * SR)))
    env = lfilter(np.array([np.float32(1.0) - pole], dtype=np.float32), np.array([1.0, -pole], dtype=np.float32), (x * x).astype(np.float32))
    above = env > np.float32(FLOOR)
    idx = np.arange(above.size)
    last_below = np.maximum.accumulate(np.where(above, -1, idx))
    run = idx - last_below
    return run >= HOLD_SAMPLES


def summarise(mask):
    times = (np.arange(mask.size) + 1) / SR
    bins = int(np.ceil(mask.size / (BIN_S * SR)))
    per_bin = [round(float(mask[int(b * BIN_S * SR):int((b + 1) * BIN_S * SR)].mean()), 4) for b in range(bins)]
    ready_idx = np.flatnonzero(mask)
    return {
        "ready_any": bool(ready_idx.size),
        "first_ready_s": round(float(times[ready_idx[0]]), 4) if ready_idx.size else None,
        "ready_after_1s": bool(np.any(mask & (times >= 1.0))),
        "bin_s": BIN_S,
        "ready_fraction_bins": per_bin,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    files = sorted(pathlib.Path(args.src).glob("*.wav"))
    if not files:
        raise SystemExit(f"no wav files under {args.src}")
    table = {f.stem: summarise(ready_mask(read_wav(f))) for f in files}
    pathlib.Path(args.out).write_text(json.dumps(table, indent=1) + "\n")
    silent = sorted(k for k, v in table.items() if not v["ready_any"])
    print(f"files {len(table)} ready {len(table) - len(silent)} gate-silent {len(silent)}")
    for k in silent:
        print(f"gate-silent {k}")


if __name__ == "__main__":
    main()

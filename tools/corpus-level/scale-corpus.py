import argparse
import pathlib
import wave

import numpy as np

SR = 48000


def read_int16(path):
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 1 or w.getframerate() != SR or w.getsampwidth() != 2:
            raise SystemExit(f"{path.name}: expected mono 16-bit {SR} Hz")
        return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768.0


def write_int32(path, x):
    pcm = np.clip(np.round(x * 2147483648.0), -2147483648, 2147483647).astype("<i4")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(4)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--gain", type=float, required=True)
    ap.add_argument("--unscaled-prefix", default="sine_")
    args = ap.parse_args()
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    files = sorted(pathlib.Path(args.src).glob("*.wav"))
    if not files:
        raise SystemExit(f"no wav files under {args.src}")
    for f in files:
        gain = 1.0 if f.stem.startswith(args.unscaled_prefix) else args.gain
        write_int32(out / f.name, read_int16(f) * gain)
        print(f"{f.name} gain {gain!r}")


if __name__ == "__main__":
    main()

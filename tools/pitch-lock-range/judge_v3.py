import argparse
import json
import pathlib
import sys

import numpy as np

import judge as v1
import judge_v2 as v2

HZ = [1720.0, 1975.5, 2300.0, 2600.0, 2900.0]
BELOW = [24, 10, 2]
CONTROL_HZ = [622.3, 932.3, 1244.5]
KINDS = ["sine", "harm", "vib", "vibwide", "noisy"]
BAND_CENTS = 900.0
S1_CENTS = v1.S1_CENTS
CONTROL_MARGIN_CENTS = 10.0
WIDE_CONTROL_WORST = {24: 29.0, 10: 8.3, 2: 2.0}


def bound(kind, below):
    if kind == "vibwide":
        return max(S1_CENTS, WIDE_CONTROL_WORST[below] + CONTROL_MARGIN_CENTS)
    return S1_CENTS


def band_hz(y, target):
    y = y[v1.SKIP:]
    n = y.size - y.size % 2
    spec = np.fft.fft(y[:n])
    freqs = np.fft.fftfreq(n, 1.0 / v1.SR)
    lo, hi = target * 2 ** (-BAND_CENTS / 1200), target * 2 ** (BAND_CENTS / 1200)
    a = np.fft.ifft(np.where((freqs >= lo) & (freqs <= hi), 2.0 * spec, 0.0))
    f = np.diff(np.unwrap(np.angle(a))) * v1.SR / (2 * np.pi)
    w = np.abs(a[1:]) ** 2
    keep = slice(2000, -2000)
    return float(np.sum(f[keep] * w[keep]) / np.sum(w[keep]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--controls", action="store_true")
    args = ap.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    work = pathlib.Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    exe = v1.build(root, work, "base" if args.controls else "cand", not args.controls)
    report, fails = {}, []
    for kind in KINDS:
        for hz in CONTROL_HZ if args.controls else HZ:
            x = v2.synth(kind, hz)
            for below in BELOW:
                note = v1.note_of(hz) - below
                target = v1.hz_of(note)
                key = f"{kind}_{int(hz)}_to_{note}"
                y, _ = v1.render(exe, work, x, note, key)
                e = round(v1.cents(band_hz(y, target), target), 1)
                report[key] = e
                print("S1", key, e, flush=True)
                if abs(e) > (S1_CENTS if args.controls else bound(kind, below)):
                    fails.append(f"S1 {key} {e} c")
    (work / "report-v3.json").write_text(json.dumps({"S1": report, "fails": fails}, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

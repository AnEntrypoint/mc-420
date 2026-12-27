import argparse
import json
import pathlib
import sys

import numpy as np

import judge as v1

HZ = [1661.2, 1864.7, 2217.5, 2489.0, 2794.0]
BELOW = [19, 7, 3]
KINDS = ["sine", "harm", "vib", "vibwide", "noisy"]
SKIP = v1.SKIP


def synth(kind, hz):
    t = np.arange(v1.SR * 3) / v1.SR
    if kind == "sine":
        x = 0.1 * np.sin(2 * np.pi * hz * t + 0.3)
    elif kind == "harm":
        h = sum(np.sin(2 * np.pi * hz * k * t + 1.3 * k) / k for k in range(1, 9) if hz * k < 20000)
        x = 0.1 * h / np.std(h)
    elif kind in ("vib", "vibwide"):
        depth, rate = (30.0, 5.5) if kind == "vib" else (60.0, 7.0)
        f = hz * 2.0 ** (depth * np.sin(2 * np.pi * rate * t) / 1200.0)
        x = 0.1 * np.sin(2 * np.pi * np.cumsum(f) / v1.SR)
    else:
        noise = np.random.default_rng(77).standard_normal(t.size)
        x = 0.1 * np.sin(2 * np.pi * hz * t) + 0.008 * noise
    return x.astype(np.float32)


def mean_hz(y):
    y = y[SKIP:]
    n = y.size - y.size % 2
    spec = np.fft.fft(y[:n])
    h = np.zeros(n)
    h[0] = h[n // 2] = 1
    h[1:n // 2] = 2
    a = np.fft.ifft(spec * h)
    f = np.diff(np.unwrap(np.angle(a))) * v1.SR / (2 * np.pi)
    w = np.abs(a[1:]) ** 2
    keep = slice(2000, -2000)
    return float(np.sum(f[keep] * w[keep]) / np.sum(w[keep]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    work = pathlib.Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    base = v1.build(root, work, "base", False)
    cand = v1.build(root, work, "cand", not args.identity)
    report, fails = {}, []
    for kind in KINDS:
        for hz in HZ:
            x = synth(kind, hz)
            for below in BELOW:
                note = v1.note_of(hz) - below
                target = v1.hz_of(note)
                key = f"{kind}_{int(hz)}_to_{note}"
                yb, _ = v1.render(base, work, x, note, key + ".base")
                yc, _ = v1.render(cand, work, x, note, key + ".cand")
                eb = round(v1.cents(mean_hz(yb), target), 1)
                ec = round(v1.cents(mean_hz(yc), target), 1)
                report[key] = {"base": eb, "cand": ec}
                print("S1", key, "base", eb, "cand", ec, flush=True)
                if abs(ec) > v1.S1_CENTS:
                    fails.append(f"S1 {key} {ec} c")
                if not kind.startswith("vib"):
                    mb, mc = v1.measure(yb, target, None), v1.measure(yc, target, None)
                    if mc is None or (mb and mc["off_db"] > max(mb["off_db"] + v1.R3_MARGIN_DB, v1.R3_FLOOR_DB)):
                        fails.append(f"R3 {key} {mc} against {mb}")
    (work / "report-v2.json").write_text(json.dumps({"S1": report, "fails": fails}, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

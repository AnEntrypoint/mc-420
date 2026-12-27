import argparse
import json
import pathlib
import subprocess
import sys

import numpy as np

import judge as v1
import judge_v3 as v3

HZ = [1610.0, 1840.0, 2060.0, 2410.0, 2540.0, 2750.0, 2940.0]
BELOW = [14, 8, 1]
KINDS = ["sine", "harm", "harmbright", "vib", "noisy"]
S1_CENTS = v1.S1_CENTS
R2_CENTS = v1.R2_CENTS


def synth(kind, hz):
    t = np.arange(v1.SR * 3) / v1.SR
    rng = np.random.default_rng(int(hz))
    if kind == "sine":
        x = 0.12 * np.sin(2 * np.pi * hz * t + 1.0)
    elif kind in ("harm", "harmbright"):
        slope = 1.0 if kind == "harm" else 0.7
        h = sum(np.sin(2 * np.pi * hz * k * t + rng.random() * 6.28) / k ** slope
                for k in range(1, 9) if hz * k < 21000)
        x = 0.1 * h / np.std(h)
    elif kind == "vib":
        f = hz * 2.0 ** (25.0 * np.sin(2 * np.pi * 6.0 * t) / 1200.0)
        x = 0.12 * np.sin(2 * np.pi * np.cumsum(f) / v1.SR)
    else:
        x = 0.12 * np.sin(2 * np.pi * hz * t) + 0.008 * rng.standard_normal(t.size)
    return x.astype(np.float32)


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
    report, fails = {"S1": {}, "R1": {}, "R2": {}}, []
    for kind in KINDS:
        for hz in HZ:
            x = synth(kind, hz)
            for below in BELOW:
                note = v1.note_of(hz) - below
                target = v1.hz_of(note)
                key = f"{kind}_{int(hz)}_to_{note}"
                yc, _ = v1.render(cand, work, x, note, key + ".cand")
                yb, db = v1.render(base, work, x, note, key + ".base")
                e = round(v1.cents(v3.band_hz(yc, target), target), 1)
                report["S1"][key] = {"cand": e, "base_capped": bool(db.max() >= v1.CAP_HZ)}
                print("S1", key, "cand", e, "base capped", bool(db.max() >= v1.CAP_HZ), flush=True)
                if abs(e) > S1_CENTS:
                    fails.append(f"S1 {key} {e} c")
    normalised = work / "normalised"
    subprocess.run(["node", str(root / "tools/corpus-level/normalise-corpus.mjs"), "--src",
                    str(root / "test-audio-corpus/instruments"), "--out", str(normalised), "--rms", "0.1"],
                   check=True, stdout=subprocess.DEVNULL)
    for wav in sorted(normalised.glob("*.wav")):
        x = v1.read_wav(wav)
        for note in (48, 72):
            yb, db = v1.render(base, work, x, note, f"{wav.stem}.b{note}")
            if db.size and db.max() < v1.CAP_HZ:
                yc, _ = v1.render(cand, work, x, note, f"{wav.stem}.c{note}")
                same = yb.tobytes() == yc.tobytes()
                report["R1"][f"{wav.stem}@{note}"] = same
                if not same:
                    fails.append(f"R1 {wav.stem}@{note} differs")
    for stem in v1.JUDGED_CORPUS:
        x = v1.read_wav(normalised / (stem + ".wav"))
        target = v1.hz_of(72)
        yb, db = v1.render(base, work, x, 72, stem + ".b72")
        yc, _ = v1.render(cand, work, x, 72, stem + ".c72")
        mask = db >= v1.CAP_HZ
        mb, mc = v1.measure(yb, target, mask), v1.measure(yc, target, mask)
        report["R2"][stem] = {"base": mb, "cand": mc}
        print("R2", stem, "base", mb, "cand", mc)
        if mb is None or mc is None:
            fails.append(f"R2 {stem} no clamped window")
        elif abs(mc["cents"]) > R2_CENTS or abs(mc["cents"]) > abs(mb["cents"]):
            fails.append(f"R2 {stem} cand {mc['cents']} c base {mb['cents']} c")
    report["fails"] = fails
    (work / "report-cap.json").write_text(json.dumps(report, indent=1))
    print("R1 bit-identical:", sum(report["R1"].values()), "of", len(report["R1"]))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

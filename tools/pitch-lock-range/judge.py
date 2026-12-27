import argparse
import json
import math
import pathlib
import shutil
import subprocess
import sys
import wave

import numpy as np

SR = 48000
BLOCK = 64
WIN = 8192
HOP = 2048
SKIP = 48000
CAP_HZ = 1500.0
SEARCH_CENTS = 900.0
S1_CENTS = 20.0
R2_CENTS = 50.0
R3_MARGIN_DB = 3.0
R3_FLOOR_DB = -30.0
SYNTH_HZ = [1568.0, 1760.0, 2093.0, 2349.3, 2637.0, 2960.0]
BELOW_HZ = [440.0, 1046.5, 1318.5]
BELOW_NOTE = 60
JUDGED_CORPUS = ["crotale_high_C7", "flute_high_C7", "glockenspiel_high_C7", "piano_high_C7", "violin_high_sulE_C7E7"]
CORPUS_NOTE = 84
CLAMP_LINE = "m_ext = anchor > kExtFreqDetMaxHz ? kExtFreqDetMaxHz : anchor;"
CANDIDATE_LINE = "m_ext = anchor;"


def hz_of(note):
    return 440.0 * 2.0 ** ((note - 69) / 12.0)


def note_of(hz):
    return int(round(69 + 12 * math.log2(hz / 440.0)))


def cents(a, b):
    return 1200.0 * math.log2(a / b)


def synth(kind, hz):
    t = np.arange(SR * 3) / SR
    if kind == "sine":
        x = 0.14 * np.sin(2 * np.pi * hz * t)
    elif kind == "harm":
        h = sum(np.sin(2 * np.pi * hz * k * t + 0.7 * k) / k ** 1.5 for k in range(1, 9) if hz * k < 20000)
        x = 0.1 * h / np.std(h)
    elif kind == "vib":
        f = hz * 2.0 ** (30.0 * np.sin(2 * np.pi * 5.5 * t) / 1200.0)
        x = 0.14 * np.sin(2 * np.pi * np.cumsum(f) / SR)
    else:
        noise = np.random.default_rng(1).standard_normal(t.size)
        x = 0.14 * np.sin(2 * np.pi * hz * t) + 0.01 * noise
    return x.astype(np.float32)


def read_wav(path):
    with wave.open(str(path), "rb") as w:
        d = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)
    return (d / 32768.0).astype(np.float32)


def peak_hz(seg, lo, hi):
    n = 1 << 16
    spec = np.abs(np.fft.rfft(seg * np.hanning(seg.size), n))
    a, b = int(lo * n / SR), int(math.ceil(hi * n / SR))
    k = a + int(np.argmax(spec[a:b]))
    l, c, r = (math.log(spec[i] + 1e-20) for i in (k - 1, k, k + 1))
    den = l - 2 * c + r
    d = 0.5 * (l - r) / den if den else 0.0
    return (k + d) * SR / n


def off_harmonic_db(seg, f0):
    n = 1 << 16
    spec = np.abs(np.fft.rfft(seg * np.hanning(seg.size), n)) ** 2
    freqs = np.arange(spec.size) * SR / n
    near = np.zeros(spec.size, dtype=bool)
    k = 1
    while k * f0 < SR / 2:
        near |= np.abs(freqs - k * f0) <= max(0.02 * f0, 4 * SR / seg.size)
        k += 1
    total = spec.sum()
    return 10 * math.log10(max(spec[~near].sum(), 1e-20) / max(total, 1e-20))


def windows(y, mask):
    for start in range(SKIP, y.size - WIN, HOP):
        if mask is None or mask[start // BLOCK:(start + WIN) // BLOCK].all():
            yield y[start:start + WIN]


def measure(y, target, mask):
    lo, hi = target * 2 ** (-SEARCH_CENTS / 1200), target * 2 ** (SEARCH_CENTS / 1200)
    errs, offs = [], []
    for seg in windows(y, mask):
        if np.sqrt(np.mean(seg ** 2)) < 1e-3:
            continue
        f = peak_hz(seg, lo, hi)
        errs.append(cents(f, target))
        offs.append(off_harmonic_db(seg, f))
    if not errs:
        return None
    return {"cents": round(float(np.median(errs)), 1), "off_db": round(float(np.median(offs)), 1), "windows": len(errs)}


def build(root, work, label, candidate):
    src = work / ("src-" + label)
    if src.exists():
        shutil.rmtree(src)
    shutil.copytree(root / "src/dsp", src)
    if candidate:
        p = src / "pre_stage.h"
        text = p.read_text()
        assert text.count(CLAMP_LINE) == 2
        p.write_text(text.replace(CLAMP_LINE, CANDIDATE_LINE))
    exe = work / ("render-" + label)
    subprocess.run(["g++", "-std=c++17", "-O3", "-fno-math-errno", "-fno-trapping-math", "-I", str(src),
                    "-I", str(root / "effects/home/faust"), str(root / "tools/pitch-lock-range/render.cpp"),
                    "-o", str(exe)], check=True)
    return exe


def render(exe, work, x, note, tag):
    src = work / (tag + ".in.f32")
    x.tofile(src)
    out, det = work / (tag + ".out.f32"), work / (tag + ".det.f32")
    subprocess.run([str(exe), str(src), str(note), str(out), str(det)], check=True)
    return np.fromfile(out, np.float32), np.fromfile(det, np.float32)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    work = pathlib.Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    base = build(root, work, "base", False)
    cand = build(root, work, "cand", not args.identity)
    report = {"S1": {}, "R1": {}, "R2": {}, "R3": {}}
    fails = []
    for kind in ("sine", "harm", "vib", "noisy"):
        for hz in SYNTH_HZ:
            x = synth(kind, hz)
            for below in (12, 5):
                note = note_of(hz) - below
                target = hz_of(note)
                key = f"{kind}_{int(hz)}_to_{note}"
                yb, _ = render(base, work, x, note, key + ".base")
                yc, _ = render(cand, work, x, note, key + ".cand")
                mb, mc = measure(yb, target, None), measure(yc, target, None)
                report["S1"][key] = {"base": mb, "cand": mc}
                if mc is None or abs(mc["cents"]) > S1_CENTS:
                    fails.append(f"S1 {key} {mc}")
                if mb and mc and mc["off_db"] > max(mb["off_db"] + R3_MARGIN_DB, R3_FLOOR_DB):
                    fails.append(f"R3 {key} off-harmonic {mc['off_db']} dB against {mb['off_db']} dB")
    corpus = sorted((root / "test-audio-corpus/instruments").glob("*.wav"))
    normalised = work / "normalised"
    subprocess.run(["node", str(root / "tools/corpus-level/normalise-corpus.mjs"), "--src",
                    str(root / "test-audio-corpus/instruments"), "--out", str(normalised), "--rms", "0.1"],
                   check=True, stdout=subprocess.DEVNULL)
    for wav in corpus:
        x = read_wav(normalised / wav.name)
        yb, db = render(base, work, x, BELOW_NOTE, wav.stem + ".b60")
        if db.size and db.max() < CAP_HZ:
            yc, _ = render(cand, work, x, BELOW_NOTE, wav.stem + ".c60")
            same = yb.tobytes() == yc.tobytes()
            report["R1"][wav.stem] = same
            if not same:
                fails.append(f"R1 {wav.stem} differs")
    for hz in BELOW_HZ:
        x = synth("harm", hz)
        yb, _ = render(base, work, x, BELOW_NOTE, f"below_{int(hz)}.b")
        yc, _ = render(cand, work, x, BELOW_NOTE, f"below_{int(hz)}.c")
        same = yb.tobytes() == yc.tobytes()
        report["R1"][f"harm_{int(hz)}"] = same
        if not same:
            fails.append(f"R1 harm_{int(hz)} differs")
    for stem in JUDGED_CORPUS + ["flute_trill_high_C7", "xylophone_run_C7B7", "xylophone_roll_AM_C6B6"]:
        x = read_wav(normalised / (stem + ".wav"))
        target = hz_of(CORPUS_NOTE)
        yb, db = render(base, work, x, CORPUS_NOTE, stem + ".b84")
        yc, _ = render(cand, work, x, CORPUS_NOTE, stem + ".c84")
        mask = db >= CAP_HZ
        mb, mc = measure(yb, target, mask), measure(yc, target, mask)
        report["R2"][stem] = {"base": mb, "cand": mc}
        if stem in JUDGED_CORPUS:
            if mb is None or mc is None:
                fails.append(f"R2 {stem} no clamped window")
            elif abs(mc["cents"]) > R2_CENTS or abs(mc["cents"]) > abs(mb["cents"]):
                fails.append(f"R2 {stem} cand {mc['cents']} c base {mb['cents']} c")
    report["fails"] = fails
    (work / "report.json").write_text(json.dumps(report, indent=1))
    for section in ("S1", "R2"):
        for k, v in report[section].items():
            print(section, k, "base", v["base"], "cand", v["cand"])
    print("R1 bit-identical:", sum(report["R1"].values()), "of", len(report["R1"]))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

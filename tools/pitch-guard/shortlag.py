import argparse
import json
import math
import pathlib
import shutil
import subprocess
import sys

import numpy as np

import heldout
import score

SR = heldout.SR
ROOT = heldout.ROOT
CENTS_OFF = 35.0
BUDGET = 1.01
TONE_HZ = np.geomspace(161.0, 2900.0, 64)
HIGH_INTERVALS = [12, -7, 5, -12, 9, -2, 7, -5]


def timbre(kind, hz, rng):
    hs = [k for k in range(1, 15) if hz * k < 0.45 * SR]
    if kind == "slope08":
        return {k: 1.0 / k ** 0.8 for k in hs}
    if kind == "slope12":
        return {k: 1.0 / k ** 1.2 for k in hs}
    if kind == "formant":
        return {k: (1.0 / k if k == 1 else 0.05) + math.exp(-((hz * k - 2800.0) / 900.0) ** 2) for k in hs}
    return {k: float(rng.random()) / k ** 0.5 + (0.5 if k == 1 else 0.0) for k in hs}


def tone(kind, hz, seed, vibrato):
    rng = np.random.default_rng(seed)
    t = np.arange(SR * 2) / SR
    f = hz * 2.0 ** ((20.0 * np.sin(2 * np.pi * 6.0 * t) if vibrato else 0.0 * t) / 1200.0)
    phase = 2 * np.pi * np.cumsum(f) / SR
    x = sum(a * np.sin(k * phase + rng.random() * 6.28) for k, a in timbre(kind, hz, rng).items())
    return (0.1 * x / np.std(x)).astype(np.float32)


def high_sequence(seed):
    rng = np.random.default_rng(seed)
    cur = 440.0
    audio, truth = [], []
    for k in range(48):
        iv = HIGH_INTERVALS[(k + seed) % len(HIGH_INTERVALS)]
        nxt = cur * 2 ** (iv / 12)
        if nxt < 200 or nxt > 2500:
            nxt = cur * 2 ** (-iv / 12)
        cur = nxt
        n = int((0.2 + 0.3 * rng.random()) * SR)
        t = np.arange(n) / SR
        phase = 2 * np.pi * cur * t
        s = sum(a * np.sin(h * phase + 0.9 * h) for h, a in timbre("slope08", cur, rng).items())
        s = s / np.std(s) * 0.12 * (0.6 + 0.4 * rng.random())
        env = np.minimum(1.0, t / 0.004) * np.minimum(1.0, (n / SR - t) / 0.004)
        audio.append(s * env)
        truth.append(np.full(n, cur))
    return np.concatenate(audio).astype(np.float32), np.concatenate(truth).astype(np.float32)


def build(work, label, patch):
    tree = work / ("tree-" + label)
    if tree.exists():
        shutil.rmtree(tree)
    shutil.copytree(ROOT / "effects/home/faust", tree / "effects/home/faust")
    if patch:
        subprocess.run(["git", "apply", "--unsafe-paths", "--directory", str(tree), str(patch)], check=True, cwd=work)
    exe = work / ("bench-" + label)
    subprocess.run(["g++", "-O3", "-std=c++17", "-I", str(tree / "effects/home/faust"), "-I", str(ROOT / "src/dsp"),
                    "-I", str(ROOT / "tools/pitch-tracker-bench"), str(ROOT / "tools/pitch-tracker-bench/bench.cpp"),
                    "-o", str(exe)], check=True)
    return exe


def track(exe, work, inputs, tag):
    traces = work / tag
    if traces.exists():
        shutil.rmtree(traces)
    traces.mkdir(parents=True)
    subprocess.run([str(exe), str(traces), *[str(p) for p in inputs]], check=True, stdout=subprocess.DEVNULL)
    heldout.guard(str(exe), traces, 0)
    return {p.stem: (np.fromfile(traces / (p.stem + ".new.f32"), np.float32),
                     np.fromfile(traces / (p.stem + ".newg.f32"), np.float32)) for p in inputs}


def tone_error(trace, hz):
    t = trace[375:]
    if (t > 0).mean() < 0.5:
        return None
    return 1200.0 * math.log2(np.median(t[t > 0]) / hz)


def instructions(exe, work, files):
    out = subprocess.run(["valgrind", "--tool=callgrind", f"--callgrind-out-file={work / 'cg.out'}", str(exe),
                          str(work / "cg-traces"), *[str(f) for f in files]], check=True, capture_output=True, text=True)
    return int(out.stderr.split("refs:")[-1].split()[0].replace(",", ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--patch", default=str(ROOT / "docs/witness/pitch-short-lag/demote.patch"))
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    base = build(work, "base", None)
    cand = build(work, "cand", None if args.identity else pathlib.Path(args.patch).resolve())
    fails, report = [], {}

    tones, hz_of = [], {}
    d = work / "tones"
    d.mkdir(exist_ok=True)
    for vib in (False, True):
        for kind in ("slope08", "slope12", "formant", "random"):
            for i, hz in enumerate(TONE_HZ):
                p = d / f"{kind}{'v' if vib else ''}_{i:02d}.f32"
                tone(kind, hz, 100 + i, vib).tofile(p)
                tones.append(p)
                hz_of[p.stem] = hz
    got = {label: track(exe, work, tones, "tones-" + label) for label, exe in (("base", base), ("cand", cand))}
    wrong = {"base": [], "cand": []}
    for p in tones:
        for label in wrong:
            e = tone_error(got[label][p.stem][0], hz_of[p.stem])
            if e is None or abs(e) > CENTS_OFF:
                wrong[label].append(p.stem)
    report["D1"] = wrong
    newly = sorted(set(wrong["cand"]) - set(wrong["base"]))
    print("D1 wrong tones of", len(tones), "base", len(wrong["base"]), "cand", len(wrong["cand"]), "newly wrong", newly)
    if len(wrong["cand"]) * 4 > len(wrong["base"]) or newly:
        fails.append(f"D1: base {len(wrong['base'])} cand {len(wrong['cand'])} newly wrong {newly}")

    ref = score.read_reference(ROOT / "docs/witness/corpus-pitch-reference.md")
    corpus = sorted((ROOT / "test-audio-corpus/instruments").glob("*.wav"))
    sets = [("rms010", "0.1", 0.0), ("rms002", "0.02", 0.0), ("rms030", "0.3", 0.0), ("snr30", "0.1", 0.00316),
            ("snr15", "0.1", 0.0178)]
    standard = []
    for name, rms, noise in sets:
        nd = work / name
        nd.mkdir(exist_ok=True)
        subprocess.run(["node", str(ROOT / "tools/corpus-level/normalise-corpus.mjs"), "--src",
                        str(ROOT / "test-audio-corpus/instruments"), "--out", str(nd / "wav"), "--rms", rms],
                       check=True, stdout=subprocess.DEVNULL)
        inputs = []
        for i, wav in enumerate(corpus):
            x = heldout.wav_f32(nd / "wav" / wav.name)
            if noise:
                x = (x + noise * np.random.default_rng(1000 + i).standard_normal(x.size)).astype(np.float32)
            p = nd / (wav.stem + ".f32")
            x.tofile(p)
            inputs.append(p)
        if name == "rms010":
            standard = inputs
        got = {label: track(exe, work, inputs, f"{name}-{label}") for label, exe in (("base", base), ("cand", cand))}
        glitches = {label: sum(score.flickers(v[1])[0] for v in got[label].values()) for label in got}
        differing = sum(int((got["base"][s][0] != got["cand"][s][0]).sum()) for s in got["base"])
        print("D2", name, "glitches base", glitches["base"], "cand", glitches["cand"], "differing readings", differing)
        if glitches["cand"] > glitches["base"]:
            fails.append(f"D2 {name}: glitches {glitches['cand']} against {glitches['base']}")
        for stem, hz in ref.items():
            old = score.accuracy(got["base"][stem][1], hz)
            new = score.accuracy(got["cand"][stem][1], hz)
            if old and not new:
                fails.append(f"D2 {name} {stem}: unvoiced")
            if old and new and (new["octave_error_frac"] > old["octave_error_frac"] + score.MAX_OCTAVE_FRAC_REGRESSION
                                or new["median_abs_cents"] > old["median_abs_cents"] + score.MAX_MEDIAN_REGRESSION_CENTS):
                fails.append(f"D2 {name} {stem}: {new} against {old}")

    seqs = [(f"{n}{s}", heldout.sequence(s, k, noise, trem)) for n, k, noise, trem in
            [("plain", "plain", 0.0, False), ("weak", "weak", 0.0, False), ("bright", "bright", 0.0, False),
             ("noisy", "plain", 0.012, False), ("tremolo", "plain", 0.0, True)] for s in heldout.SEEDS]
    seqs += [(f"high{s}", high_sequence(s)) for s in heldout.SEEDS]
    sd = work / "seq"
    sd.mkdir(exist_ok=True)
    for tag, (x, truth) in seqs:
        p = sd / f"{tag}.f32"
        x.tofile(p)
        rows = {}
        for label, exe in (("base", base), ("cand", cand)):
            rows[label] = score.lock_times(track(exe, work, [p], f"seq-{label}")[tag][1], truth)
        b, c = rows["base"], rows["cand"]
        report[tag] = rows
        print("D3", tag, "base", b, "cand", c)
        if (c["never_locked"] > b["never_locked"] or (c["wrong_octave_frac"] or 0) > (b["wrong_octave_frac"] or 0)
                or (c["p90_lock_ms"] or 0) > (b["p90_lock_ms"] or 0)):
            fails.append(f"D3 {tag}: {c} against {b}")

    std = work / "std"
    if std.exists():
        shutil.rmtree(std)
    std.mkdir()
    subprocess.run([str(cand), "synth", str(std)], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(cand), str(std), *[str(work / "rms010/wav" / w.name) for w in corpus],
                    str(std / "synth_leaps.f32"), str(std / "synth_vibrato.f32")], check=True, stdout=subprocess.DEVNULL)
    heldout.guard(str(cand), std, 0)
    gate = subprocess.run([sys.executable, str(ROOT / "tools/pitch-tracker-bench/score.py"), "--traces", str(std),
                           "--trackers", "legacy,new,newg", "--truth", str(std / "synth_truth.f32"), "--assert",
                           "--reference", str(ROOT / "docs/witness/corpus-pitch-reference.md")],
                          capture_output=True, text=True)
    print("D4", gate.stdout.strip().splitlines()[-1])
    if gate.returncode:
        fails.append("D4: bench gate")

    (work / "cg-traces").mkdir(exist_ok=True)
    counts = {label: instructions(exe, work, standard) for label, exe in (("base", base), ("cand", cand))}
    print("D5 instructions base", counts["base"], "cand", counts["cand"],
          "ratio", round(counts["cand"] / counts["base"], 5))
    if counts["cand"] > counts["base"] * BUDGET:
        fails.append(f"D5: instructions {counts['cand']} against {counts['base']}")

    report["fails"] = fails
    (work / "shortlag.json").write_text(json.dumps(report, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

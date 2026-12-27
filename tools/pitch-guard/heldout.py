import argparse
import json
import os
import pathlib
import subprocess
import sys

import numpy as np

SR = 48000
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pitch-tracker-bench"))
import score

OCTAVE_MARGIN = score.MAX_OCTAVE_FRAC_REGRESSION
MEDIAN_MARGIN = score.MAX_MEDIAN_REGRESSION_CENTS
INTERVALS = [12, -12, 7, -5, 19, -19, 2, -7, 12, 5, -12, 9, -3, 4, -2, 7]
SEEDS = [7, 99, 2024, 31337]


def timbre(kind):
    if kind == "weak":
        return {1: 0.2, 2: 1.0, 3: 0.5, 4: 0.25, 5: 0.2}
    if kind == "bright":
        return {k: 1.0 / k ** 0.6 for k in range(1, 13)}
    return {k: 1.0 / k ** 1.1 for k in range(1, 9)}


def sequence(seed, kind, noise, tremolo):
    rng = np.random.default_rng(seed)
    cur = 147.0
    audio, truth = [], []
    for k in range(48):
        iv = INTERVALS[(k + seed) % len(INTERVALS)]
        nxt = cur * 2 ** (iv / 12)
        if nxt < 70 or nxt > 1100:
            nxt = cur * 2 ** (-iv / 12)
        cur = nxt
        n = int((0.2 + 0.3 * rng.random()) * SR)
        t = np.arange(n) / SR
        phase = 2 * np.pi * np.cumsum(np.full(n, cur)) / SR
        s = sum(a * np.sin(h * phase + 0.9 * h) for h, a in timbre(kind).items() if cur * h < 0.45 * SR)
        s = s / np.std(s) * 0.12 * (0.6 + 0.4 * rng.random())
        env = np.minimum(1.0, t / 0.004) * np.minimum(1.0, (n / SR - t) / 0.004)
        if tremolo:
            env = env * (1.0 - 0.45 * (0.5 - 0.5 * np.cos(2 * np.pi * 7.0 * t)))
        audio.append(s * env)
        truth.append(np.full(n, cur))
        if k % 8 == 7:
            audio.append(np.zeros(int(0.15 * SR)))
            truth.append(np.zeros(int(0.15 * SR)))
    x = np.concatenate(audio)
    if noise:
        x = x + noise * rng.standard_normal(x.size)
    return x.astype(np.float32), np.concatenate(truth).astype(np.float32)


def wav_f32(path):
    b = path.read_bytes()
    off = 12
    while off + 8 <= len(b):
        size = int.from_bytes(b[off + 4:off + 8], "little")
        if b[off:off + 4] == b"data":
            return (np.frombuffer(b[off + 8:off + 8 + size], dtype=np.int16) / 32768.0).astype(np.float32)
        off += 8 + size + (size & 1)
    raise ValueError(str(path))


def guard(bench, traces, hard):
    args = []
    for f in sorted(traces.glob("*.new.f32")):
        args += [str(f), str(f)[: -len(".new.f32")] + ".newg.f32"]
    env = dict(os.environ)
    if hard:
        env["GUARD_HARD"] = str(hard)
    else:
        env.pop("GUARD_HARD", None)
    subprocess.run([bench, "guard", *args], check=True, env=env)
    return {f.name[: -len(".newg.f32")]: np.fromfile(f, np.float32) for f in traces.glob("*.newg.f32")}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--hard", type=int, default=24)
    args = ap.parse_args()
    work = pathlib.Path(args.work)
    work.mkdir(parents=True, exist_ok=True)
    bench = str(work / "bench")
    subprocess.run(["g++", "-O3", "-std=c++17", "-I", str(ROOT / "effects/home/faust"), "-I",
                    str(ROOT / "tools/pitch-tracker-bench"), str(ROOT / "tools/pitch-tracker-bench/bench.cpp"),
                    "-o", bench], check=True)
    ref = score.read_reference(ROOT / "docs/witness/corpus-pitch-reference.md")
    corpus = sorted((ROOT / "test-audio-corpus/instruments").glob("*.wav"))
    fails, report = [], {}
    sets = [("rms002", "0.02", 0.0), ("rms030", "0.3", 0.0), ("snr30", "0.1", 0.00316), ("snr15", "0.1", 0.0178)]
    for name, rms, noise in sets:
        d = work / name
        norm, traces = d / "normalised", d / "traces"
        traces.mkdir(parents=True, exist_ok=True)
        subprocess.run(["node", str(ROOT / "tools/corpus-level/normalise-corpus.mjs"), "--src",
                        str(ROOT / "test-audio-corpus/instruments"), "--out", str(norm), "--rms", rms],
                       check=True, stdout=subprocess.DEVNULL)
        inputs = []
        for i, wav in enumerate(corpus):
            x = wav_f32(norm / wav.name)
            if noise:
                x = (x + noise * np.random.default_rng(1000 + i).standard_normal(x.size)).astype(np.float32)
            p = d / (wav.stem + ".f32")
            x.tofile(p)
            inputs.append(str(p))
        subprocess.run([bench, str(traces), *inputs], check=True, stdout=subprocess.DEVNULL)
        rows = {}
        for label, hard in (("base", 0), ("cand", args.hard)):
            got = guard(bench, traces, hard)
            glitches = sum(score.flickers(t)[0] for t in got.values())
            acc = {s: score.accuracy(got[s], hz) for s, hz in ref.items() if s in got}
            rows[label] = {"glitches": glitches, "accuracy": acc}
        report[name] = rows
        b, c = rows["base"], rows["cand"]
        print(name, "glitches base", b["glitches"], "cand", c["glitches"])
        if c["glitches"] > b["glitches"]:
            fails.append(f"K1 {name}: glitches {c['glitches']} against {b['glitches']}")
        for stem, old in b["accuracy"].items():
            new = c["accuracy"][stem]
            if not old or not new:
                if old and not new:
                    fails.append(f"K2 {name} {stem}: unvoiced")
                continue
            print(" ", stem, "octave", old["octave_error_frac"], new["octave_error_frac"], "median",
                  old["median_abs_cents"], new["median_abs_cents"])
            if new["octave_error_frac"] > old["octave_error_frac"] + OCTAVE_MARGIN:
                fails.append(f"K2 {name} {stem}: octave {new['octave_error_frac']} against {old['octave_error_frac']}")
            if new["median_abs_cents"] > old["median_abs_cents"] + MEDIAN_MARGIN:
                fails.append(f"K2 {name} {stem}: median {new['median_abs_cents']} against {old['median_abs_cents']}")
    synth_sets = [("plain", "plain", 0.0, False), ("weak", "weak", 0.0, False), ("bright", "bright", 0.0, False),
                  ("noisy", "plain", 0.012, False), ("tremolo", "plain", 0.0, True)]
    better_p90 = better_oct = 0
    total = 0
    for name, kind, noise, tremolo in synth_sets:
        for seed in SEEDS:
            tag = f"{name}{seed}"
            d = work / tag
            traces = d / "traces"
            traces.mkdir(parents=True, exist_ok=True)
            x, truth = sequence(seed, kind, noise, tremolo)
            x.tofile(d / "seq.f32")
            subprocess.run([bench, str(traces), str(d / "seq.f32")], check=True, stdout=subprocess.DEVNULL)
            rows = {}
            for label, hard in (("base", 0), ("cand", args.hard)):
                rows[label] = score.lock_times(guard(bench, traces, hard)["seq"], truth)
            report[tag] = rows
            b, c = rows["base"], rows["cand"]
            print(tag, "base", b, "cand", c)
            total += 1
            if c["never_locked"] > b["never_locked"]:
                fails.append(f"K3 {tag}: never locked {c['never_locked']} against {b['never_locked']}")
            if (c["wrong_octave_frac"] or 0) > (b["wrong_octave_frac"] or 0):
                fails.append(f"K3 {tag}: wrong octave {c['wrong_octave_frac']} against {b['wrong_octave_frac']}")
            if (c["p90_lock_ms"] or 0) > (b["p90_lock_ms"] or 0):
                fails.append(f"K3 {tag}: p90 {c['p90_lock_ms']} against {b['p90_lock_ms']}")
            better_p90 += (c["p90_lock_ms"] or 0) < (b["p90_lock_ms"] or 0)
            better_oct += (c["wrong_octave_frac"] or 0) < (b["wrong_octave_frac"] or 0)
    print("p90 lower in", better_p90, "of", total, "; wrong octave lower in", better_oct, "of", total)
    if better_p90 * 2 < total or better_oct * 2 < total:
        fails.append(f"K4: p90 lower in {better_p90}, wrong octave lower in {better_oct} of {total}")
    report["fails"] = fails
    (work / "heldout.json").write_text(json.dumps(report, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

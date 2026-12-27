import argparse
import io
import json
import math
import pathlib
import shutil
import subprocess
import sys
import tarfile

import numpy as np

import heldout
import score

SR = heldout.SR
ROOT = heldout.ROOT
BLOCK = score.BLOCK
BASE = "e39621417ded6a848d82de98cda50612029b9490"
TREES = ["effects/home/faust", "src/dsp", "tools/pitch-tracker-bench"]
SEEDS = [101, 202, 303, 404, 505, 606, 707, 808]
TONE_HZ = np.geomspace(157.0, 2830.0, 64)
CENTS_OFF = 35.0
CARRIED_MS = 22.0
BUDGET = 1.01
HIGH_INTERVALS = [12, -7, 5, -12, 9, -2, 7, -5, 12, -12, 3, -4]


def timbre(kind, hz, rng):
    hs = [k for k in range(1, 17) if hz * k < 0.45 * SR]
    if kind == "slope07":
        return {k: 1.0 / k ** 0.7 for k in hs}
    if kind == "slope10":
        return {k: 1.0 / k for k in hs}
    if kind == "slope14":
        return {k: 1.0 / k ** 1.4 for k in hs}
    if kind == "formant":
        return {k: (1.0 / k if k == 1 else 0.04) + math.exp(-((hz * k - 3300.0) / 1100.0) ** 2) for k in hs}
    return {k: float(rng.random()) / k ** 0.5 + (0.4 if k == 1 else 0.0) for k in hs}


KINDS = ["slope07", "slope10", "slope14", "formant", "random"]


def tone(kind, hz, seed, vibrato):
    rng = np.random.default_rng(seed)
    t = np.arange(SR * 2) / SR
    f = hz * 2.0 ** ((30.0 * np.sin(2 * np.pi * 5.0 * t) if vibrato else 0.0 * t) / 1200.0)
    phase = 2 * np.pi * np.cumsum(f) / SR
    x = sum(a * np.sin(k * phase + rng.random() * 6.28) for k, a in timbre(kind, hz, rng).items())
    return (0.1 * x / np.std(x)).astype(np.float32)


def notes(seed, lo, hi, amps_of, noise=0.0, dc=0.0, decay=0.0):
    rng = np.random.default_rng(seed)
    cur = math.sqrt(lo * hi) * 2.0 ** (rng.random() - 0.5)
    audio, truth = [], []
    for k in range(48):
        iv = HIGH_INTERVALS[(k + seed) % len(HIGH_INTERVALS)]
        nxt = cur * 2 ** (iv / 12)
        if nxt < lo or nxt > hi:
            nxt = cur * 2 ** (-iv / 12)
        cur = min(max(nxt, lo), hi)
        n = int((0.15 + 0.35 * rng.random()) * SR)
        t = np.arange(n) / SR
        phase = 2 * np.pi * cur * t
        s = sum(a * np.sin(h * phase + rng.random() * 6.28) for h, a in amps_of(cur, k, rng).items() if cur * h < 0.45 * SR)
        s = s / np.std(s) * 0.12 * (0.5 + 0.5 * rng.random())
        env = np.minimum(1.0, t / 0.004) * np.minimum(1.0, (n / SR - t) / 0.004)
        if decay:
            env = env * np.exp(-t / decay)
        s = s * env
        if dc:
            s = s + dc * (1 if k % 2 else -1) * np.exp(-t / 0.5)
        if noise:
            s = s + noise * rng.standard_normal(n)
        audio.append(s)
        truth.append(np.full(n, cur))
    return np.concatenate(audio).astype(np.float32), np.concatenate(truth).astype(np.float32)


def rich(slope):
    return lambda hz, k, rng: {h: 1.0 / h ** slope for h in range(1, 17)}


def weak_low(hz, k, rng):
    fund = [0.3, 0.15, 0.08][k % 3]
    return {1: fund, 2: 1.0, 3: fund * 0.5, 4: 0.3, 6: 0.15}


def sequences():
    out = []
    for s in SEEDS:
        out.append((f"rich{s}", notes(s, 200.0, 2900.0, rich(0.8))))
        out.append((f"high{s}", notes(s + 1, 1000.0, 2900.0, rich(1.0))))
        out.append((f"noisy{s}", notes(s + 2, 200.0, 2900.0, rich(1.0), noise=0.006)))
        out.append((f"low{s}", notes(s + 3, 70.0, 900.0, rich(1.1))))
        out.append((f"weak{s}", notes(s + 4, 400.0, 2800.0, weak_low)))
        out.append((f"decay{s}", notes(s + 5, 200.0, 2600.0, rich(1.3), dc=0.008, decay=0.09)))
    return out


def build(work, label, ref):
    tree = work / ("tree-" + label)
    if tree.exists():
        shutil.rmtree(tree)
    if ref:
        data = subprocess.run(["git", "-C", str(ROOT), "archive", ref, *TREES], check=True, capture_output=True).stdout
        tree.mkdir(parents=True)
        tarfile.open(fileobj=io.BytesIO(data)).extractall(tree, filter="data")
    else:
        for d in TREES:
            shutil.copytree(ROOT / d, tree / d)
    inc = ["-I", str(tree / "effects/home/faust"), "-I", str(tree / "src/dsp"), "-I", str(tree / "tools/pitch-tracker-bench")]
    bench = work / ("bench-" + label)
    subprocess.run(["g++", "-O3", "-std=c++17", *inc, str(tree / "tools/pitch-tracker-bench/bench.cpp"), "-o", str(bench)],
                   check=True)
    render = work / ("render-" + label)
    subprocess.run(["g++", "-O3", "-std=c++17", *inc, str(ROOT / "tools/pitch-lock-range/render.cpp"), "-o", str(render)],
                   check=True)
    return bench, render


def track(bench, work, inputs, tag):
    traces = work / tag
    if traces.exists():
        shutil.rmtree(traces)
    traces.mkdir(parents=True)
    subprocess.run([str(bench), str(traces), *[str(p) for p in inputs]], check=True, stdout=subprocess.DEVNULL)
    return heldout.guard(str(bench), traces, 0)


def right(trace, truth):
    return (trace > 0) & (np.abs(score.cents(np.maximum(trace, 1e-3), truth)) <= CENTS_OFF)


def per_note(base, cand, truth_samples):
    t = truth_samples[BLOCK - 1::BLOCK][: base.size]
    base, cand = base[: t.size], cand[: t.size]
    br, cr = right(base, t), right(cand, t)
    changes = [0] + [i for i in range(1, t.size) if t[i] != t[i - 1]]
    hold = int(math.ceil(score.LOCK_HOLD_S * SR / BLOCK))
    ms = BLOCK / SR * 1000.0

    def lock(ok):
        for j in range(max(0, ok.size - hold + 1)):
            if ok[j:j + hold].all():
                return j * ms
        return None

    later, carried_late, carried, locks = [], [], 0, []
    excused = np.zeros(t.size, bool)
    for n, i in enumerate(changes):
        end = changes[n + 1] if n + 1 < len(changes) else t.size
        b, c = lock(br[i:end]), lock(cr[i:end])
        is_carried = (i > 0 and base[i - 1] > 0 and right(base[i - 1:i], t[i:i + 1])[0]
                      and not right(base[i - 1:i], t[i - 1:i])[0])
        locks.append((b, c))
        if is_carried:
            carried += 1
            j = i
            while j < end and not cr[j]:
                excused[j] = True
                j += 1
            if b is not None and (c is None or c > CARRIED_MS):
                carried_late.append([n, float(t[i]), b, c])
        elif b is not None and (c is None or c > b):
            later.append([n, float(t[i]), b, c])
    both = [c - b for b, c in locks if b is not None and c is not None]
    return {"notes": len(changes), "later": later, "carried": carried, "carried_late": carried_late,
            "lost_blocks": int((br & ~cr & ~excused).sum()), "gained_blocks": int((cr & ~br).sum()),
            "never": [sum(b is None for b, _ in locks), sum(c is None for _, c in locks)],
            "earlier_notes": sum(d < 0 for d in both)}


def tone_error(trace, hz):
    t = trace[375:]
    if (t > 0).mean() < 0.5:
        return None
    return 1200.0 * math.log2(np.median(t[t > 0]) / hz)


def instructions(exe, work, inputs):
    total = 0
    for x, note in inputs:
        out = subprocess.run(["valgrind", "--tool=callgrind", f"--callgrind-out-file={work / 'cg.out'}", str(exe), str(x),
                              str(note), str(work / "cg.y"), str(work / "cg.d")], check=True, capture_output=True, text=True)
        total += int(out.stderr.split("refs:")[-1].split()[0].replace(",", ""))
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    base_bench, base_render = build(work, "base", BASE)
    cand_bench, cand_render = build(work, "cand", BASE if args.identity else None)
    fails, report = [], {}

    sd = work / "seq"
    sd.mkdir(exist_ok=True)
    totals = {"notes": 0, "later": 0, "carried": 0, "carried_late": 0, "lost_blocks": 0, "gained_blocks": 0,
              "earlier_notes": 0}
    for tag, (x, truth) in sequences():
        p = sd / f"{tag}.f32"
        x.tofile(p)
        b = track(base_bench, work, [p], "seq-base")[tag]
        c = track(cand_bench, work, [p], "seq-cand")[tag]
        row = per_note(b, c, truth)
        row["glitches"] = [score.flickers(b)[0], score.flickers(c)[0]]
        report[tag] = row
        for k in totals:
            totals[k] += len(row[k]) if isinstance(row[k], list) else row[k]
        if row["later"]:
            fails.append(f"N1 {tag}: {len(row['later'])} notes later, first {row['later'][:3]}")
        if row["carried_late"]:
            fails.append(f"N1 {tag}: carried notes over {CARRIED_MS} ms {row['carried_late'][:3]}")
        if row["lost_blocks"]:
            fails.append(f"N2 {tag}: {row['lost_blocks']} blocks right in base and wrong in candidate")
        if row["glitches"][1] > row["glitches"][0]:
            fails.append(f"N4 {tag}: glitches {row['glitches']}")
        print(tag, {k: (len(v) if isinstance(v, list) and k != "glitches" and k != "never" else v) for k, v in row.items()},
              flush=True)
    print("N1 N2 totals", totals)

    td = work / "tones"
    td.mkdir(exist_ok=True)
    tones, hz_of = [], {}
    for vib in (False, True):
        for kind in KINDS:
            for i, hz in enumerate(TONE_HZ):
                p = td / f"{kind}{'v' if vib else ''}_{i:02d}.f32"
                tone(kind, hz, 3000 + i, vib).tofile(p)
                tones.append(p)
                hz_of[p.stem] = hz
    got = {"base": track(base_bench, work, tones, "tones-base"), "cand": track(cand_bench, work, tones, "tones-cand")}
    wrong = {label: [s for s in got[label]
                     if (e := tone_error(got[label][s], hz_of[s])) is None or abs(e) > CENTS_OFF] for label in got}
    newly = sorted(set(wrong["cand"]) - set(wrong["base"]))
    glitches = {label: sum(score.flickers(t)[0] for t in got[label].values()) for label in got}
    print("N3 wrong tones of", len(tones), "base", len(wrong["base"]), "cand", len(wrong["cand"]), "newly", newly,
          "glitches", glitches)
    report["tones"] = {"wrong": wrong, "glitches": glitches}
    if len(wrong["cand"]) * 4 > len(wrong["base"]) or newly:
        fails.append(f"N3: base {len(wrong['base'])} cand {len(wrong['cand'])} newly {newly}")
    if glitches["cand"] > glitches["base"]:
        fails.append(f"N4 tones: {glitches}")

    ref = score.read_reference(ROOT / "docs/witness/corpus-pitch-reference.md")
    corpus = sorted((ROOT / "test-audio-corpus/instruments").glob("*.wav"))
    sets = [("rms005", "0.05", 0.0), ("rms020", "0.2", 0.0), ("snr20", "0.1", 0.01), ("snr10", "0.1", 0.0316)]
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
                x = (x + noise * np.random.default_rng(2000 + i).standard_normal(x.size)).astype(np.float32)
            p = nd / (wav.stem + ".f32")
            x.tofile(p)
            inputs.append(p)
        got = {"base": track(base_bench, work, inputs, f"{name}-base"), "cand": track(cand_bench, work, inputs, f"{name}-cand")}
        glitches = {label: sum(score.flickers(t)[0] for t in got[label].values()) for label in got}
        differing = {s: int((got["base"][s] != got["cand"][s]).sum()) for s in got["base"]}
        differing = {s: n for s, n in differing.items() if n}
        print("N5", name, "glitches", glitches, "differing blocks", differing)
        report[name] = {"glitches": glitches, "differing": differing}
        if glitches["cand"] > glitches["base"]:
            fails.append(f"N4 {name}: {glitches}")
        for stem, hz in ref.items():
            old = score.accuracy(got["base"][stem], hz)
            new = score.accuracy(got["cand"][stem], hz)
            if old and not new:
                fails.append(f"N5 {name} {stem}: unvoiced")
            if old and new and (new["octave_error_frac"] > old["octave_error_frac"]
                                or new["median_abs_cents"] > old["median_abs_cents"]):
                fails.append(f"N5 {name} {stem}: {new} against {old}")

    lock = work / "lock"
    lock.mkdir(exist_ok=True)
    same, cases = 0, 0
    heard = work / "rms020" / "wav"
    for wav in corpus:
        x = lock / (wav.stem + ".f32")
        heldout.wav_f32(heard / wav.name).tofile(x)
        for note in (55, 67):
            outs = []
            for label, exe in (("base", base_render), ("cand", cand_render)):
                y = lock / f"{wav.stem}.{note}.{label}.out"
                subprocess.run([str(exe), str(x), str(note), str(y), str(y) + ".det"], check=True)
                outs.append(y.read_bytes())
            cases += 1
            same += outs[0] == outs[1]
    print("N6 lock renders bit-identical", same, "of", cases)
    report["N6"] = [same, cases]
    if same != cases:
        fails.append(f"N6: {cases - same} corpus lock renders differ")

    gate = work / "gate"
    if gate.exists():
        shutil.rmtree(gate)
    gate.mkdir()
    subprocess.run([str(cand_bench), "synth", str(gate)], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(cand_bench), str(gate), *[str(work / "rms020/wav" / w.name) for w in corpus],
                    str(gate / "synth_leaps.f32"), str(gate / "synth_vibrato.f32")], check=True, stdout=subprocess.DEVNULL)
    heldout.guard(str(cand_bench), gate, 0)
    run = subprocess.run([sys.executable, str(ROOT / "tools/pitch-tracker-bench/score.py"), "--traces", str(gate),
                          "--trackers", "legacy,new,newg", "--truth", str(gate / "synth_truth.f32"), "--assert",
                          "--reference", str(ROOT / "docs/witness/corpus-pitch-reference.md")],
                         capture_output=True, text=True)
    print("N7", run.stdout.strip().splitlines()[-1])
    if run.returncode:
        fails.append("N7: bench gate")

    cost = []
    for i, hz in ((8, "low"), (40, "mid"), (56, "high")):
        cost.append((td / f"slope10_{i:02d}.f32", 60))
    counts = {"base": instructions(base_render, work, cost), "cand": instructions(cand_render, work, cost)}
    print("N8 pre stage instructions", counts, "ratio", round(counts["cand"] / counts["base"], 5))
    if counts["cand"] > counts["base"] * BUDGET:
        fails.append(f"N8: instructions {counts}")

    report["fails"] = fails
    (work / "neverlater.json").write_text(json.dumps(report, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

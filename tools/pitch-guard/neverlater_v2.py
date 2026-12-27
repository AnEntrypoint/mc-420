import argparse
import json
import pathlib
import shutil
import subprocess
import sys

import numpy as np

import heldout
import neverlater as first
import score

SR = heldout.SR
ROOT = heldout.ROOT
BLOCK = score.BLOCK
BASE = "f8f1f9e2e53f5989467e45de63cc965d3a647904"
first.SEEDS = [1111, 2222, 3333, 4444, 5555, 6666, 7777, 8888]
TONE_HZ = np.geomspace(163.0, 2790.0, 64)
SETS = [("rms007", "0.07", 0.0), ("rms015", "0.15", 0.0), ("snr20", "0.1", 0.01), ("snr10", "0.1", 0.0316)]


def stepped_out(trace, truth_samples):
    t = truth_samples[BLOCK - 1::BLOCK][: trace.size]
    ok = first.right(trace[: t.size], t)
    count = 0
    for k in range(1, t.size):
        if t[k] != t[k - 1] or trace[k] <= 0 or trace[k - 1] <= 0 or not ok[k - 1] or ok[k]:
            continue
        count += score.near_octave(score.cents(trace[k], trace[k - 1]), score.SAME_NOTE_CENTS)
    return count


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    base_bench, base_render = first.build(work, "base", BASE)
    cand_bench, cand_render = first.build(work, "cand", BASE if args.identity else None)
    fails, report = [], {}

    sd = work / "seq"
    sd.mkdir(exist_ok=True)
    totals = {"notes": 0, "later": 0, "carried": 0, "carried_late": 0, "lost_blocks": 0, "gained_blocks": 0}
    steps = [0, 0]
    for tag, (x, truth) in first.sequences():
        p = sd / f"{tag}.f32"
        x.tofile(p)
        b = first.track(base_bench, work, [p], "seq-base")[tag]
        c = first.track(cand_bench, work, [p], "seq-cand")[tag]
        row = first.per_note(b, c, truth)
        row["stepped_out"] = [stepped_out(b, truth), stepped_out(c, truth)]
        report[tag] = row
        for k in totals:
            totals[k] += len(row[k]) if isinstance(row[k], list) else row[k]
        steps = [steps[0] + row["stepped_out"][0], steps[1] + row["stepped_out"][1]]
        if row["later"]:
            fails.append(f"N1 {tag}: {len(row['later'])} notes later, first {row['later'][:3]}")
        if row["carried_late"]:
            fails.append(f"N1 {tag}: carried notes over {first.CARRIED_MS} ms {row['carried_late'][:3]}")
        if row["lost_blocks"]:
            fails.append(f"N2 {tag}: {row['lost_blocks']} blocks right in base and wrong in candidate")
        if row["stepped_out"][1] > row["stepped_out"][0]:
            fails.append(f"N4 {tag}: octave steps out of a right reading {row['stepped_out']}")
    print("N1 N2 totals", totals, "stepped out", steps)

    td = work / "tones"
    td.mkdir(exist_ok=True)
    tones, hz_of = [], {}
    for vib in (False, True):
        for kind in first.KINDS:
            for i, hz in enumerate(TONE_HZ):
                p = td / f"{kind}{'v' if vib else ''}_{i:02d}.f32"
                first.tone(kind, hz, 7000 + i, vib).tofile(p)
                tones.append(p)
                hz_of[p.stem] = hz
    got = {"base": first.track(base_bench, work, tones, "tones-base"),
           "cand": first.track(cand_bench, work, tones, "tones-cand")}
    wrong = {label: [s for s in got[label]
                     if (e := first.tone_error(got[label][s], hz_of[s])) is None or abs(e) > first.CENTS_OFF]
             for label in got}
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
    for name, rms, noise in SETS:
        nd = work / name
        nd.mkdir(exist_ok=True)
        subprocess.run(["node", str(ROOT / "tools/corpus-level/normalise-corpus.mjs"), "--src",
                        str(ROOT / "test-audio-corpus/instruments"), "--out", str(nd / "wav"), "--rms", rms],
                       check=True, stdout=subprocess.DEVNULL)
        inputs = []
        for i, wav in enumerate(corpus):
            x = heldout.wav_f32(nd / "wav" / wav.name)
            if noise:
                x = (x + noise * np.random.default_rng(5000 + i).standard_normal(x.size)).astype(np.float32)
            p = nd / (wav.stem + ".f32")
            x.tofile(p)
            inputs.append(p)
        got = {"base": first.track(base_bench, work, inputs, f"{name}-base"),
               "cand": first.track(cand_bench, work, inputs, f"{name}-cand")}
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
    unchanged, identical, cases, moved = 0, 0, 0, set()
    for wav in corpus:
        x = lock / (wav.stem + ".f32")
        heldout.wav_f32(work / "rms015" / "wav" / wav.name).tofile(x)
        for note in (52, 64):
            outs, dets = [], []
            for label, exe in (("base", base_render), ("cand", cand_render)):
                y = lock / f"{wav.stem}.{note}.{label}.out"
                subprocess.run([str(exe), str(x), str(note), str(y), str(y) + ".det"], check=True)
                outs.append(y.read_bytes())
                dets.append(pathlib.Path(str(y) + ".det").read_bytes())
            cases += 1
            if dets[0] == dets[1]:
                unchanged += 1
                identical += outs[0] == outs[1]
            else:
                moved.add(wav.stem)
    print("N6 lock renders", cases, "published pitch unchanged in", unchanged, "of which bit-identical", identical,
          "moved", sorted(moved))
    report["N6"] = [cases, unchanged, identical, sorted(moved)]
    if identical != unchanged:
        fails.append(f"N6: {unchanged - identical} renders differ with an unchanged published pitch")

    gate = work / "gate"
    if gate.exists():
        shutil.rmtree(gate)
    gate.mkdir()
    subprocess.run([str(cand_bench), "synth", str(gate)], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(cand_bench), str(gate), *[str(work / "rms015/wav" / w.name) for w in corpus],
                    str(gate / "synth_leaps.f32"), str(gate / "synth_vibrato.f32")], check=True, stdout=subprocess.DEVNULL)
    heldout.guard(str(cand_bench), gate, 0)
    run = subprocess.run([sys.executable, str(ROOT / "tools/pitch-tracker-bench/score.py"), "--traces", str(gate),
                          "--trackers", "legacy,new,newg", "--truth", str(gate / "synth_truth.f32"), "--assert",
                          "--reference", str(ROOT / "docs/witness/corpus-pitch-reference.md")],
                         capture_output=True, text=True)
    print("N7", run.stdout.strip().splitlines()[-1])
    if run.returncode:
        fails.append("N7: bench gate")

    cost = [(td / f"slope10_{i:02d}.f32", 60) for i in (8, 40, 56)]
    counts = {"base": first.instructions(base_render, work, cost), "cand": first.instructions(cand_render, work, cost)}
    print("N8 pre stage instructions", counts, "ratio", round(counts["cand"] / counts["base"], 5))
    if counts["cand"] > counts["base"] * first.BUDGET:
        fails.append(f"N8: instructions {counts}")

    report["fails"] = fails
    (work / "neverlater.json").write_text(json.dumps(report, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

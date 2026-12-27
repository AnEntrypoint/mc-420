import argparse
import json
import math
import pathlib
import sys

import numpy as np

import heldout
import score
import shortlag as v1

SEEDS = [11, 22, 33, 44, 55, 66, 77, 88]
TONE_HZ = np.geomspace(173.0, 2870.0, 64)


def lock_list(trace, truth):
    t = truth[score.BLOCK - 1::score.BLOCK][: trace.size]
    trace = trace[: t.size]
    changes = [i for i in range(1, t.size) if t[i] != t[i - 1] and t[i] > 0]
    hold = int(math.ceil(score.LOCK_HOLD_S * score.SR / score.BLOCK))
    locks, wrong, total = [], 0, 0
    for n, i in enumerate(changes):
        end = changes[n + 1] if n + 1 < len(changes) else t.size
        while end > i and t[end - 1] != t[i]:
            end -= 1
        seg = trace[i:end]
        ok = (seg > 0) & (np.abs(score.cents(np.maximum(seg, 1e-3), t[i])) <= score.LOCK_CENTS)
        found = next((j for j in range(max(0, seg.size - hold + 1)) if ok[j:j + hold].all()), None)
        locks.append(None if found is None else found * score.BLOCK / score.SR * 1000.0)
        voiced = seg > 0
        total += int(voiced.sum())
        if voiced.any():
            wrong += int(score.octave_error(score.cents(seg[voiced], t[i])).sum())
    return locks, wrong / max(total, 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--identity", action="store_true")
    args = ap.parse_args()
    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    base = v1.build(work, "base", None)
    patch = v1.ROOT / "docs/witness/pitch-short-lag/demote.patch"
    cand = v1.build(work, "cand", None if args.identity else patch)
    fails, report = [], {}

    tones, hz_of = [], {}
    d = work / "tones"
    d.mkdir(exist_ok=True)
    for vib in (False, True):
        for kind in ("slope08", "slope12", "formant", "random"):
            for i, hz in enumerate(TONE_HZ):
                p = d / f"{kind}{'v' if vib else ''}_{i:02d}.f32"
                v1.tone(kind, hz, 500 + i, vib).tofile(p)
                tones.append(p)
                hz_of[p.stem] = hz
    wrong = {}
    for label, exe in (("base", base), ("cand", cand)):
        got = v1.track(exe, work, tones, "tones-" + label)
        wrong[label] = [p.stem for p in tones
                        if (e := v1.tone_error(got[p.stem][0], hz_of[p.stem])) is None or abs(e) > v1.CENTS_OFF]
    newly = sorted(set(wrong["cand"]) - set(wrong["base"]))
    report["D1"] = wrong
    print("D1 wrong tones of", len(tones), "base", len(wrong["base"]), "cand", len(wrong["cand"]), "newly wrong", newly)
    if len(wrong["cand"]) * 4 > len(wrong["base"]) or newly:
        fails.append(f"D1: base {len(wrong['base'])} cand {len(wrong['cand'])} newly wrong {newly}")

    kinds = [("plain", "plain", 0.0, False), ("weak", "weak", 0.0, False), ("bright", "bright", 0.0, False),
             ("noisy", "plain", 0.012, False), ("tremolo", "plain", 0.0, True)]
    seqs = [(f"{n}{s}", heldout.sequence(s, k, noise, trem)) for n, k, noise, trem in kinds for s in SEEDS]
    seqs += [(f"high{s}", v1.high_sequence(s)) for s in SEEDS]
    sd = work / "seq"
    sd.mkdir(exist_ok=True)
    for tag, (x, truth) in seqs:
        p = sd / f"{tag}.f32"
        x.tofile(p)
        b_locks, b_wrong = lock_list(v1.track(base, work, [p], "seq-base")[tag][1], truth)
        c_locks, c_wrong = lock_list(v1.track(cand, work, [p], "seq-cand")[tag][1], truth)
        b_never = sum(v is None for v in b_locks)
        c_never = sum(v is None for v in c_locks)
        both = [(b, c) for b, c in zip(b_locks, c_locks) if b is not None and c is not None]
        b90 = float(np.percentile([b for b, _ in both], 90))
        c90 = float(np.percentile([c for _, c in both], 90))
        row = {"never": [b_never, c_never], "wrong_octave": [round(b_wrong, 4), round(c_wrong, 4)],
               "p90_paired_ms": [round(b90, 1), round(c90, 1)]}
        report[tag] = row
        print("D3", tag, row)
        if c_never > b_never or c_wrong > b_wrong + 5e-5 or c90 > b90 + 0.05:
            fails.append(f"D3 {tag}: {row}")

    report["fails"] = fails
    (work / "shortlag-v2.json").write_text(json.dumps(report, indent=1))
    for f in fails:
        print("FAIL", f)
    print("RESULT " + ("ADMIT" if not fails else f"REJECTED ({len(fails)})"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

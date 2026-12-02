import argparse
import json
import math
import pathlib
import sys

import numpy as np

SR = 48000
BLOCK = int(__import__("os").environ.get("BENCH_BLOCK", "64"))
SETTLE_S = 1.0
OCTAVE_TOL = 50.0
GLITCH_RETURN_S = 0.3
SAME_NOTE_CENTS = 100.0
LOCK_CENTS = 35.0
LOCK_HOLD_S = 0.03
MAX_MEDIAN_REGRESSION_CENTS = 8.6
MAX_OCTAVE_FRAC_REGRESSION = 0.005
MAX_MEDIAN_LOCK_MS = 40.0
PHRASE_FILES = {"vibraphone_mid_C5B5", "marimba_mid_C5B5"}


def read_reference(path):
    peaks = {}
    reliable = False
    for line in pathlib.Path(path).read_text().splitlines():
        if line.startswith("## "):
            reliable = line.startswith("## Reliable")
            continue
        if not reliable or not line.startswith("|") or "PHRASE" in line:
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if len(cells) < 3 or cells[0] in PHRASE_FILES:
            continue
        try:
            peaks[cells[0]] = float(cells[2])
        except ValueError:
            continue
    return peaks


def cents(a, b):
    return 1200.0 * np.log2(a / b)


def octave_error(c):
    k = np.round(c / 1200.0)
    return (k != 0) & (np.abs(c - 1200.0 * k) <= OCTAVE_TOL)


def accuracy(trace, ref_hz):
    start = int(SETTLE_S * SR / BLOCK)
    t = trace[start:]
    voiced = t > 0
    if not voiced.any():
        return None
    c = cents(t[voiced], ref_hz)
    a = np.abs(c)
    return {
        "voiced_frac": round(float(voiced.mean()), 3),
        "median_abs_cents": round(float(np.median(a)), 1),
        "p90_abs_cents": round(float(np.percentile(a, 90)), 1),
        "octave_error_frac": round(float(octave_error(c).mean()), 4),
    }


def near_octave(c, window):
    a = abs(c)
    return any(abs(a - m) <= window for m in (1200.0, 1901.955, 2400.0))


def flickers(trace):
    v = trace
    n = v.size
    limit_blocks = int(GLITCH_RETURN_S * SR / BLOCK)
    stable = None
    count = 0
    glitch_blocks = 0
    i = 0
    while i < n:
        if v[i] <= 0:
            stable = None
            i += 1
            continue
        if stable is None:
            stable = v[i]
            i += 1
            continue
        c = 1200.0 * math.log2(v[i] / stable)
        if abs(c) <= SAME_NOTE_CENTS:
            stable = v[i]
            i += 1
            continue
        if near_octave(c, SAME_NOTE_CENTS):
            j = i
            end = min(n, i + limit_blocks)
            while j < end and v[j] > 0 and abs(1200.0 * math.log2(v[j] / stable)) > SAME_NOTE_CENTS:
                j += 1
            if j < end and v[j] > 0:
                count += 1
                glitch_blocks += j - i
                i = j
                continue
        stable = v[i]
        i += 1
    voiced_s = float((v > 0).sum()) * BLOCK / SR
    return count, voiced_s, glitch_blocks * BLOCK / SR


def lock_times(trace, truth):
    t_blocks = truth[BLOCK - 1::BLOCK][: trace.size]
    trace = trace[: t_blocks.size]
    changes = [i for i in range(1, t_blocks.size) if t_blocks[i] != t_blocks[i - 1] and t_blocks[i] > 0]
    hold = int(math.ceil(LOCK_HOLD_S * SR / BLOCK))
    out = []
    wrong_octave = 0
    total = 0
    for idx, i in enumerate(changes):
        end = changes[idx + 1] if idx + 1 < len(changes) else t_blocks.size
        while end > i and t_blocks[end - 1] != t_blocks[i]:
            end -= 1
        target = t_blocks[i]
        seg = trace[i:end]
        ok = (seg > 0) & (np.abs(cents(np.maximum(seg, 1e-3), target)) <= LOCK_CENTS)
        locked = None
        for j in range(0, max(0, seg.size - hold + 1)):
            if ok[j:j + hold].all():
                locked = j
                break
        out.append(None if locked is None else locked * BLOCK / SR * 1000.0)
        voiced = seg > 0
        total += int(voiced.sum())
        if voiced.any():
            wrong_octave += int(octave_error(cents(seg[voiced], target)).sum())
    got = [x for x in out if x is not None]
    return {
        "notes": len(out),
        "never_locked": len(out) - len(got),
        "median_lock_ms": round(float(np.median(got)), 1) if got else None,
        "p90_lock_ms": round(float(np.percentile(got, 90)), 1) if got else None,
        "wrong_octave_frac": round(wrong_octave / total, 4) if total else None,
    }


def load(path):
    return np.fromfile(path, dtype=np.float32) if path.exists() else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--traces", required=True)
    ap.add_argument("--reference", default="docs/witness/corpus-pitch-reference.md")
    ap.add_argument("--ac-npz")
    ap.add_argument("--truth")
    ap.add_argument("--trackers", default="legacy,new")
    ap.add_argument("--out")
    ap.add_argument("--assert", dest="gate", action="store_true")
    args = ap.parse_args()
    tdir = pathlib.Path(args.traces)
    names = args.trackers.split(",")
    ac = dict(np.load(args.ac_npz)) if args.ac_npz else {}
    traces = {}
    for f in sorted(tdir.glob("*.legacy.f32")):
        stem = f.name[: -len(".legacy.f32")]
        traces[stem] = {n: load(tdir / f"{stem}.{n}.f32") for n in names}
        if stem in ac:
            traces[stem]["ac"] = ac[stem]
        for extra in tdir.glob(f"{stem}.ac.f32"):
            traces[stem]["ac"] = load(extra)
    all_names = names + (["ac"] if any("ac" in v for v in traces.values()) else [])
    ref = read_reference(args.reference)
    report = {"accuracy": {}, "flicker": {}, "lock": {}}
    print("accuracy vs measured peak (after 1 s settle): median|c| p90|c| octave-err voiced")
    for stem, hz in sorted(ref.items()):
        if stem not in traces:
            continue
        row = {}
        for n in all_names:
            tr = traces[stem].get(n)
            row[n] = accuracy(tr, hz) if tr is not None else None
        report["accuracy"][stem] = row
        print(f"  {stem:22s} " + "  ".join(
            f"{n}: {r['median_abs_cents']:6.1f} {r['p90_abs_cents']:7.1f} {r['octave_error_frac']:.3f} {r['voiced_frac']:.2f}"
            if r else f"{n}: none" for n, r in row.items()))
    print("octave glitches (octave-type excursion returning within 300 ms), whole corpus:")
    for n in all_names:
        count, secs, gsecs = 0, 0.0, 0.0
        for stem, tr in traces.items():
            if stem.startswith("synth") or tr.get(n) is None:
                continue
            c, s, g = flickers(tr[n])
            count += c
            secs += s
            gsecs += g
        report["flicker"][n] = {"glitches": count, "glitch_s": round(gsecs, 2), "voiced_s": round(secs, 1),
                                "per_voiced_min": round(count / secs * 60, 2) if secs else None}
        print(f"  {n:7s} {count:5d} glitches, {gsecs:6.2f} s in glitch, over {secs:7.1f} voiced s = {report['flicker'][n]['per_voiced_min']} /min")
    if args.truth:
        truth = np.fromfile(args.truth, dtype=np.float32)
        print("note-change lock (synthetic, within 35 c for 30 ms):")
        for stem in ("synth_leaps", "synth_vibrato"):
            if stem not in traces:
                continue
            for n in all_names:
                tr = traces[stem].get(n)
                if tr is None:
                    continue
                r = lock_times(tr, truth)
                report["lock"][f"{stem}.{n}"] = r
                print(f"  {stem:14s} {n:7s} {r}")
    if args.out:
        pathlib.Path(args.out).write_text(json.dumps(report, indent=1))
    if not args.gate:
        return 0
    failures = []
    for stem, row in report["accuracy"].items():
        old, new = row.get("legacy"), row.get("new")
        if not old or not new:
            continue
        if new["median_abs_cents"] > old["median_abs_cents"] + MAX_MEDIAN_REGRESSION_CENTS:
            failures.append(f"{stem}: median {new['median_abs_cents']} c vs legacy {old['median_abs_cents']} c")
        if new["octave_error_frac"] > old["octave_error_frac"] + MAX_OCTAVE_FRAC_REGRESSION:
            failures.append(f"{stem}: octave errors {new['octave_error_frac']} vs legacy {old['octave_error_frac']}")
    guarded = report["flicker"].get("newg")
    if guarded is None or guarded["glitches"] > 0:
        failures.append(f"guarded tracker octave glitches: {guarded}")
    lock = report["lock"].get("synth_leaps.newg")
    if lock is None or lock["never_locked"] > 0 or lock["median_lock_ms"] is None or lock["median_lock_ms"] > MAX_MEDIAN_LOCK_MS:
        failures.append(f"guarded note-change lock: {lock}")
    for f in failures:
        print(f"FAIL {f}")
    print("pitch-tracker-bench: " + ("PASS" if not failures else f"FAIL ({len(failures)})"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

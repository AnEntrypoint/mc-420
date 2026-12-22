import pathlib
import sys

import numpy as np

from ranks_common import SETTLE_S, Verdict, artifact, at_hz, block_times, cents, fmt, move, native, peaks, refuse, same_files, settled, traces

TARGET = "piano_low_A1"
FLOOR_HZ = 60.0
CANDIDATE = "floorgateprim"
GATE_HZ = np.float64(np.float32(60.001))
CODEGEN_LIMIT_S = 540.0
REQUIRED_LEGS = ("arm-base", "arm-corr-tau-0.02", "arm-coarse-gate", "arm-floor-50", "arm-corr-tau-0.02-thr-0.80", "arm-lv2", "x86-native")
CODEGEN_RATIO = 1.10
PAIRS = (("base-norm", CANDIDATE + "-norm"), ("base-norm-tau02", CANDIDATE + "-norm-tau02"))
FIELDS = ("settled_hz", "voiced_blocks", "pinned_blocks", "settled_raw_hz", "voiced_raw_blocks")
TAU_CENTS = 5.0
PEAK_SLACK_CENTS = 5.0
NOPEAK_CENTS = 5.0
NATIVE_CHECKS = ("timbre_shift", "steadystate")


def floor_blocks(trace):
    return int((at_hz(trace, FLOOR_HZ) & (block_times(trace.size) >= SETTLE_S)).sum())


def settle_ok(f, b, c, ref):
    bs, cs = b["settled_hz"], c["settled_hz"]
    if f in ref:
        if bs == 0.0 and cs == 0.0:
            return True, "both unvoiced"
        if bs == 0.0 or cs == 0.0:
            return False, "%.3f to %.3f Hz" % (bs, cs)
        db, dc = abs(cents(bs, ref[f])), abs(cents(cs, ref[f]))
        return dc <= db + PEAK_SLACK_CENTS, "%.3f to %.3f Hz, |cents vs peak| %.2f to %.2f" % (bs, cs, db, dc)
    d = move(cs, bs)
    return abs(d) <= NOPEAK_CENTS, "%.3f to %.3f Hz (%s)" % (bs, cs, fmt(d))


def leg_seconds(root):
    legs = {}
    for p in sorted(pathlib.Path(root).glob("leg-" + CANDIDATE + "*.txt")):
        for line in artifact(root, p.name).read_text().splitlines():
            leg, seconds, _, status = line.split()[:4]
            legs.setdefault(leg, []).append((float(seconds), int(status)))
    missing = [leg for leg in REQUIRED_LEGS if leg not in legs]
    if missing:
        refuse("codegen legs missing: " + ", ".join(missing))
    return legs


def gated(trace):
    return np.where(trace > GATE_HZ, trace, 0.0)


def main():
    if len(sys.argv) != 2:
        refuse("usage: judge_rank11.py <artifact root>")
    root = sys.argv[1]
    variants = [v for pair in PAIRS for v in pair]
    s = {v: settled(root, v) for v in variants}
    tr = {v: traces(root, v) for v in variants}
    names = same_files({**{"settled " + v: s[v] for v in variants}, **{"traces " + v: tr[v] for v in variants}})
    if TARGET not in names:
        refuse("no " + TARGET)
    rcs = native(root, CANDIDATE)
    times = {}
    for line in artifact(root, "codegen-" + CANDIDATE + ".txt").read_text().splitlines():
        arm, seconds = line.split()
        times.setdefault(arm, []).append(float(seconds))
    if sorted(times) != sorted(["base", CANDIDATE]) or any(len(v) < 2 for v in times.values()):
        refuse("codegen timing incomplete: " + repr(times))
    legs = leg_seconds(root)
    if any(rcs.get(n) not in (0, 1) for n in NATIVE_CHECKS):
        refuse("native checks did not run: " + repr(rcs))
    ref = peaks()
    v = Verdict()
    b01, b02 = s["base-norm"][TARGET], s["base-norm-tau02"][TARGET]
    v.control("T0", b01["voiced_raw_blocks"] > 0 and b02["voiced_raw_blocks"] == 0, "base %s raw voiced %d (pinned %d, floor blocks %d) at tau 0.01, %d at tau 0.02" % (TARGET, b01["voiced_raw_blocks"], b01["pinned_blocks"], floor_blocks(tr["base-norm"][TARGET]), b02["voiced_raw_blocks"]))
    c01, c02 = s[PAIRS[0][1]][TARGET], s[PAIRS[1][1]][TARGET]
    both_silent = c01["voiced_raw_blocks"] == 0 and c02["voiced_raw_blocks"] == 0
    both_voiced = c01["voiced_raw_blocks"] > 0 and c02["voiced_raw_blocks"] > 0
    tau_d = abs(cents(c01["settled_raw_hz"], c02["settled_raw_hz"])) if both_voiced else 0.0
    v.check("T1", both_silent or (both_voiced and tau_d <= TAU_CENTS), "candidate %s raw voiced %d at tau 0.01 (%.3f Hz), %d at tau 0.02 (%.3f Hz)" % (TARGET, c01["voiced_raw_blocks"], c01["settled_raw_hz"], c02["voiced_raw_blocks"], c02["settled_raw_hz"]))
    r1_bad, r2_bad, r2_rows = [], [], []
    for base, cand in PAIRS:
        for f in names:
            b, c = s[base][f], s[cand][f]
            nb = floor_blocks(tr[base][f])
            if nb == 0:
                diff = [k for k in FIELDS if b[k] != c[k]]
                if diff:
                    r1_bad.append("%s %s %s" % (cand, f, ",".join("%s %r to %r" % (k, b[k], c[k]) for k in diff)))
                continue
            nc = floor_blocks(tr[cand][f])
            ok_s, detail = settle_ok(f, b, c, ref)
            ok_v = c["voiced_blocks"] >= b["voiced_blocks"]
            row = "%s %s floor blocks %d to %d, voiced %d to %d, %s" % (cand, f, nb, nc, b["voiced_blocks"], c["voiced_blocks"], detail)
            r2_rows.append(row)
            if nc != 0 or not ok_s or not ok_v:
                r2_bad.append(row)
    v.check("R1", not r1_bad, "files with no 60.0 Hz block end in base are unchanged" + ("" if not r1_bad else ": " + "; ".join(r1_bad)))
    v.check("R2", not r2_bad, "files with 60.0 Hz block ends in base: " + ("; ".join(r2_bad) if r2_bad else "%d rows pass" % len(r2_rows)))
    v.check("R3", all(rcs[n] == 0 for n in NATIVE_CHECKS), "native checks on the candidate: " + ", ".join("%s rc %d" % (n, rcs[n]) for n in NATIVE_CHECKS))
    mean_base = sum(times["base"]) / len(times["base"])
    mean_cand = sum(times[CANDIDATE]) / len(times[CANDIDATE])
    v.check("R4", mean_cand <= CODEGEN_RATIO * mean_base, "codegen on one runner, alternated: base %s s, candidate %s s, ratio %.3f (limit %.2f)" % (times["base"], times[CANDIDATE], mean_cand / mean_base, CODEGEN_RATIO))
    slow = [leg for leg, runs in legs.items() if any(seconds >= CODEGEN_LIMIT_S or status != 0 for seconds, status in runs)]
    slow += ["alternated round %d" % (i + 1) for i, seconds in enumerate(times[CANDIDATE]) if seconds >= CODEGEN_LIMIT_S]
    v.check("R5", not slow, "every candidate codegen under %.0f s: " % CODEGEN_LIMIT_S + ", ".join("%s %s" % (leg, "/".join("%.1f" % seconds for seconds, _ in runs)) for leg, runs in legs.items()) + ("" if not slow else "; over: " + ", ".join(slow)))
    differing = ["%s %s" % (cand, f) for base, cand in PAIRS for f in names if not np.array_equal(gated(tr[base][f]), tr[cand][f])]
    v.check("R6", not differing, "every candidate block end equals the base block end with values at or under 60.001 Hz replaced by 0" + ("" if not differing else ": " + ", ".join(differing)))
    for row in r2_rows:
        print("REPORT R2 " + row)
    v.finish()


if __name__ == "__main__":
    main()

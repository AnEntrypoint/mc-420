import math
import sys

import numpy as np

from ranks_common import SETTLE_S, SR, Verdict, artifact, block_times, cents, corpus_wav, fmt, is_sine, move, native, peaks, pinned, refuse, same_files, settled, traces

TARGET = "vocal_tenor_operatic_PD"
ROW_HZ = 137.5
N1_CENTS = 50.0
REF_CENTS = 50.0
MIN_FRACTION = 0.5
MIN_VOICED_RATIO = 0.5
WINDOW_S = 0.5
HOP_S = 0.25
BAND_HZ = (200.0, 400.0)
FLOOR_TOP_HZ = 4000.0
FFT_SIZE = 524288
GRID_STEP = 0.005
PARTIALS = 8
WITHIN_DB = 3.0
MARGIN_DB = 12.0
PEAK_SLACK_CENTS = 5.0
NEW_VOICING_CENTS = 50.0
NOPEAK_CENTS = 5.0
OCTAVE_UP_CENTS = 1200.0
OCTAVE_TOL_CENTS = 50.0
VOICED_KEEP = 0.98
SINE_CENTS = 1.0
NATIVE_CHECKS = ("timbre_shift", "steadystate")
BASE, DIAG = "base-norm", "nodemote-norm"
BUILD_RULE_SECONDS = {"amdemote": 600.0}


def js_round(x):
    return int(math.floor(x + 0.5))


def comb_f0(seg):
    n = seg.size
    win = 0.5 - 0.5 * np.cos(2.0 * np.pi * np.arange(n) / (n - 1))
    power = np.abs(np.fft.rfft(seg * win, FFT_SIZE))[: FFT_SIZE // 2] ** 2
    bin_hz = SR / FFT_SIZE

    def at(hz):
        b = js_round(hz / bin_hz)
        return power[b] if 0 <= b < power.size else 0.0

    lo = js_round(BAND_HZ[0] / bin_hz)
    hi = min(power.size - 1, int(math.floor(FLOOR_TOP_HZ / bin_hz)))
    band = np.sort(power[lo:hi + 1])
    floor_gate = band[band.size // 2] * 10.0 ** (MARGIN_DB / 10.0)
    penalty = 10.0 ** (-MARGIN_DB / 10.0)
    cands = []
    hz = BAND_HZ[0]
    while hz <= BAND_HZ[1]:
        if at(hz) >= floor_gate:
            total, miss = 0.0, 0
            for k in range(1, PARTIALS + 1):
                if hz * k > 22000.0:
                    break
                p = at(hz * k)
                total += p
                miss += int(p < floor_gate)
            cands.append((hz, total * penalty ** miss))
        hz *= 1.0 + GRID_STEP
    if not cands:
        return 0.0, False
    gate = max(c[1] for c in cands) * 10.0 ** (-WITHIN_DB / 10.0)
    chosen = next(h for h, score in cands if score >= gate)
    low_missing = [k for k in range(1, 5) if at(chosen * k) < floor_gate]
    return chosen, not low_missing and chosen > BAND_HZ[0] * 1.01


def reference_windows():
    x = corpus_wav(TARGET)
    width, hop = int(WINDOW_S * SR), int(HOP_S * SR)
    rows = []
    start = 0
    while start + width <= x.size:
        f0, certified = comb_f0(x[start:start + width])
        rows.append(((start + width / 2) / SR, f0, certified))
        start += hop
    return rows


def scored(trace, windows, multiple):
    t = block_times(trace.size)
    centres = np.array([w[0] for w in windows])
    idx = np.abs(t[:, None] - centres[None, :]).argmin(axis=1)
    ref = np.array([w[1] for w in windows])[idx] * multiple
    ok = np.array([w[2] for w in windows])[idx]
    mask = (t >= SETTLE_S) & (trace > 0.0) & ~pinned(trace) & ok
    if not mask.any():
        return 0.0, 0
    hit = np.abs(1200.0 * np.log2(trace[mask] / ref[mask])) <= REF_CENTS
    return float(hit.mean()), int(mask.sum())


def main():
    if len(sys.argv) not in (2, 3):
        refuse("usage: judge_rank13.py <artifact root> [candidate]")
    root = sys.argv[1]
    candidate = sys.argv[2] if len(sys.argv) == 3 else "amdemote"
    cand_variant = candidate + "-norm"
    s = {k: settled(root, k) for k in (BASE, cand_variant, DIAG)}
    tr = {k: traces(root, k) for k in (BASE, cand_variant, DIAG)}
    names = same_files({**{"settled " + k: s[k] for k in s}, **{"traces " + k: tr[k] for k in tr}})
    if TARGET not in names:
        refuse("no " + TARGET)
    rcs = native(root, candidate)
    codegen = {}
    for line in artifact(root, "codegen-" + candidate + ".txt").read_text().splitlines():
        build, seconds = line.split()
        codegen[build] = float(seconds)
    if candidate not in codegen:
        refuse("no codegen time for " + candidate)
    if any(rcs.get(n) not in (0, 1) for n in NATIVE_CHECKS):
        refuse("native checks did not run: " + repr(rcs))
    windows = reference_windows()
    for centre, f0, certified in windows:
        print("REFERENCE %.2f s comb %.0f-%.0f Hz f0 %.2f Hz %s" % (centre, BAND_HZ[0], BAND_HZ[1], f0, "certified" if certified else "not certified"))
    ref = peaks()
    v = Verdict()
    if candidate in BUILD_RULE_SECONDS:
        v.check("B13", codegen[candidate] <= BUILD_RULE_SECONDS[candidate], "%s codegen %.0f s on the build leg (limit %.0f s)" % (candidate, codegen[candidate], BUILD_RULE_SECONDS[candidate]))
    else:
        print("REPORT %s codegen %.0f s on the build leg (no build rule)" % (candidate, codegen[candidate]))
    b = s[BASE][TARGET]
    v.control("N1", b["settled_hz"] > 0.0 and abs(cents(b["settled_hz"], ROW_HZ)) <= N1_CENTS, "base %s settled %.3f Hz, row %.1f Hz" % (TARGET, b["settled_hz"], ROW_HZ))
    frac_down, n_base = scored(tr[BASE][TARGET], windows, 0.5)
    v.control("N2", frac_down >= MIN_FRACTION, "base: %.3f of %d scored block ends within %.0f c of half the window reference" % (frac_down, n_base, REF_CENTS))
    c = s[cand_variant][TARGET]
    frac_on, n_cand = scored(tr[cand_variant][TARGET], windows, 1.0)
    keep = c["voiced_blocks"] >= MIN_VOICED_RATIO * b["voiced_blocks"]
    v.check("S13", frac_on >= MIN_FRACTION and keep, "candidate: %.3f of %d scored block ends within %.0f c of the window reference; voiced %d against base %d" % (frac_on, n_cand, REF_CENTS, c["voiced_blocks"], b["voiced_blocks"]))
    r1, r1b, r2, r5 = [], [], [], []
    for f in names:
        if f == TARGET:
            continue
        bs, cs = s[BASE][f]["settled_hz"], s[cand_variant][f]["settled_hz"]
        bv, cv = s[BASE][f]["voiced_blocks"], s[cand_variant][f]["voiced_blocks"]
        d = move(cs, bs)
        if is_sine(f):
            if abs(d) > SINE_CENTS or bv != cv:
                r5.append("%s %.3f to %.3f Hz (%s), voiced %d to %d" % (f, bs, cs, fmt(d), bv, cv))
            continue
        if cv < math.floor(VOICED_KEEP * bv):
            r2.append("%s voiced %d to %d" % (f, bv, cv))
        if f in ref:
            if bs == 0.0 and cs == 0.0:
                continue
            if bs == 0.0:
                if abs(cents(cs, ref[f])) > NEW_VOICING_CENTS:
                    r1.append("%s unvoiced to %.3f Hz" % (f, cs))
                continue
            if cs == 0.0:
                r1.append("%s %.3f Hz to unvoiced" % (f, bs))
                continue
            db, dc = abs(cents(bs, ref[f])), abs(cents(cs, ref[f]))
            if dc > db + PEAK_SLACK_CENTS:
                r1.append("%s %.3f to %.3f Hz, |cents vs peak %.2f| %.2f to %.2f" % (f, bs, cs, ref[f], db, dc))
            continue
        if math.isinf(d) or (abs(d) > NOPEAK_CENTS and abs(d - OCTAVE_UP_CENTS) > OCTAVE_TOL_CENTS):
            r1b.append("%s %.3f to %.3f Hz (%s)" % (f, bs, cs, fmt(d)))
    v.check("R1", not r1, "reliable-peak files: " + ("; ".join(r1) if r1 else "no move away from the peak"))
    v.check("R1b", not r1b, "other corpus files: " + ("; ".join(r1b) if r1b else "within 5 c or an octave up"))
    v.check("R2", not r2, "voiced blocks kept at %.2f: " % VOICED_KEEP + ("; ".join(r2) if r2 else "all files"))
    v.check("R5", not r5, "sines: " + ("; ".join(r5) if r5 else "within 1 c, voiced identical"))
    v.check("R3", all(rcs[n] == 0 for n in NATIVE_CHECKS), "native checks on the candidate: " + ", ".join("%s rc %d" % (n, rcs[n]) for n in NATIVE_CHECKS))
    for k in (BASE, cand_variant, DIAG):
        on, n_on = scored(tr[k][TARGET], windows, 1.0)
        down, _ = scored(tr[k][TARGET], windows, 0.5)
        print("REPORT %s %s settled %.3f Hz voiced %d: %.3f on the reference, %.3f an octave below, of %d scored" % (k, TARGET, s[k][TARGET]["settled_hz"], s[k][TARGET]["voiced_blocks"], on, down, n_on))
    for k in (cand_variant, DIAG):
        for f in names:
            d = move(s[k][f]["settled_hz"], s[BASE][f]["settled_hz"])
            if abs(d) > NOPEAK_CENTS or s[k][f]["voiced_blocks"] != s[BASE][f]["voiced_blocks"]:
                print("REPORT %s moves %s %.3f to %.3f Hz (%s), voiced %d to %d" % (k, f, s[BASE][f]["settled_hz"], s[k][f]["settled_hz"], fmt(d), s[BASE][f]["voiced_blocks"], s[k][f]["voiced_blocks"]))
    v.finish()


if __name__ == "__main__":
    main()

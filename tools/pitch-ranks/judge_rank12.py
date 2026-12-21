import sys

import numpy as np

from ranks_common import Verdict, block_times, cents, energy, peaks, pinned, refuse, settled, traces

TARGET = "marimba_low_C2B2"
SEGMENT = (3.6, 6.0)
TAIL = (3.6, 5.6)
ONSET = (5.6, 6.0)
ROW_HZ = 685.71
REPRO_CENTS = 5.0
ACCEPT_CENTS = 50.0
PARTIAL_HZ = 600.0
MAX_PARTIAL_FRACTION = 0.05
REPORT_BIN_S = 0.4


def window(trace, span):
    t = block_times(trace.size)
    return trace[(t >= span[0]) & (t < span[1])]


def non_pin(values):
    return values[(values > 0.0) & ~pinned(values)]


def median(values):
    return float(np.median(values)) if values.size else 0.0


def report(label, trace, ready):
    edges = np.arange(SEGMENT[0], SEGMENT[1] + 1e-9, REPORT_BIN_S)
    bin_s = ready["bin_s"]
    fractions = ready["ready_fraction_bins"]
    for a, b in zip(edges[:-1], edges[1:]):
        vals = window(trace, (a, b))
        voiced = vals[vals > 0.0]
        lo, hi = int(round(a / bin_s)), int(round(b / bin_s))
        gate = float(np.mean(fractions[lo:hi])) if hi > lo else 0.0
        print("REPORT %s %.1f-%.1f s voiced %d of %d, median %.2f Hz, above %.0f Hz %d, gate-ready %.3f" % (label, a, b, voiced.size, vals.size, median(non_pin(vals)), PARTIAL_HZ, int((voiced > PARTIAL_HZ).sum()), gate))
    onset = window(trace, ONSET)
    voiced = onset[onset > 0.0]
    print("REPORT %s onset %.1f-%.1f s median %.2f Hz, above %.0f Hz %d of %d voiced" % (label, ONSET[0], ONSET[1], median(non_pin(onset)), PARTIAL_HZ, int((voiced > PARTIAL_HZ).sum()), voiced.size))


def main():
    if len(sys.argv) != 2:
        refuse("usage: judge_rank12.py <artifact root>")
    root = sys.argv[1]
    ref = peaks()
    if TARGET not in ref:
        refuse(TARGET + " has no reliable peak in the reference")
    peak = ref[TARGET]
    tr_raw, tr_norm = traces(root, "base-raw"), traces(root, "base-norm")
    s_raw, s_norm = settled(root, "base-raw"), settled(root, "base-norm")
    e_raw, e_norm = energy(root, "base-raw"), energy(root, "base-norm")
    for table in (tr_raw, tr_norm, s_raw, s_norm, e_raw, e_norm):
        if TARGET not in table:
            refuse("no " + TARGET)
    raw_seg = non_pin(window(tr_raw[TARGET], SEGMENT))
    norm_seg = non_pin(window(tr_norm[TARGET], SEGMENT))
    v = Verdict()
    m_raw = median(raw_seg)
    v.control("M0", m_raw > 0.0 and abs(cents(m_raw, ROW_HZ)) <= REPRO_CENTS, "base-raw %.1f-%.1f s median %.3f Hz over %d blocks, row %.2f Hz" % (SEGMENT[0], SEGMENT[1], m_raw, raw_seg.size, ROW_HZ))
    m_norm = median(norm_seg)
    v.check("M2", m_norm > 0.0 and abs(cents(m_norm, peak)) <= ACCEPT_CENTS, "base-norm %.1f-%.1f s median %.3f Hz over %d blocks, reference %.2f Hz%s" % (SEGMENT[0], SEGMENT[1], m_norm, norm_seg.size, peak, "" if m_norm <= 0.0 else " (%.2f c)" % cents(m_norm, peak)))
    tail = window(tr_norm[TARGET], TAIL)
    tail_voiced = tail[tail > 0.0]
    partial = int((tail_voiced > PARTIAL_HZ).sum())
    limit = MAX_PARTIAL_FRACTION * tail_voiced.size
    v.check("M3", tail_voiced.size > 0 and partial <= limit, "base-norm %.1f-%.1f s block ends above %.0f Hz %d of %d voiced (limit %.1f)" % (TAIL[0], TAIL[1], PARTIAL_HZ, partial, tail_voiced.size, limit))
    print("REPORT settled base-raw %.3f Hz voiced %d, base-norm %.3f Hz voiced %d" % (s_raw[TARGET]["settled_hz"], s_raw[TARGET]["voiced_blocks"], s_norm[TARGET]["settled_hz"], s_norm[TARGET]["voiced_blocks"]))
    report("base-raw", tr_raw[TARGET], e_raw[TARGET])
    report("base-norm", tr_norm[TARGET], e_norm[TARGET])
    v.finish()


if __name__ == "__main__":
    main()

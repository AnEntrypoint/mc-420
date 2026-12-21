import sys

from ranks_common import Verdict, energy, is_sine, refuse, same_files, settled

CORPUS_FILES = 34
SINES = 6
SILENT_AT_CORPUS_GAIN = 20
MAX_SILENT_NORMALISED = 3


def main():
    if len(sys.argv) != 2:
        refuse("usage: judge_rank6.py <artifact root>")
    root = sys.argv[1]
    eg, en = energy(root, "base-gain"), energy(root, "base-norm")
    sg, sn = settled(root, "base-gain"), settled(root, "base-norm")
    names = same_files({"energy base-gain": eg, "energy base-norm": en, "settled base-gain": sg, "settled base-norm": sn})
    corpus = [f for f in names if not is_sine(f)]
    sines = [f for f in names if is_sine(f)]
    if len(corpus) != CORPUS_FILES or len(sines) != SINES:
        refuse("expected %d corpus files and %d sines, got %d and %d" % (CORPUS_FILES, SINES, len(corpus), len(sines)))
    v = Verdict()
    silent_gain = [f for f in corpus if not eg[f]["ready_any"]]
    v.control("E0", len(silent_gain) == SILENT_AT_CORPUS_GAIN, "%d of %d corpus files gate-silent at the corpus gain: %s" % (len(silent_gain), len(corpus), ", ".join(silent_gain)))
    leaks = [f for f in silent_gain if sg[f]["voiced_raw_blocks"] != 0]
    v.control("V0", not leaks, "gate-silent files with a voiced block end in base-gain: " + (", ".join(leaks) if leaks else "none"))
    not_ready = [f for f in names if not en[f]["ready_after_1s"]]
    v.check("E1", not not_ready, "inputs with no gate-ready sample after 1.0 s on the normalised gate: " + (", ".join(not_ready) if not_ready else "none"))
    silent_norm = [f for f in corpus if sn[f]["voiced_raw_blocks"] == 0]
    v.check("V1", len(silent_norm) <= MAX_SILENT_NORMALISED, "%d corpus files with no voiced block end on the normalised gate (limit %d): %s" % (len(silent_norm), MAX_SILENT_NORMALISED, ", ".join(silent_norm) if silent_norm else "none"))
    for label, table in (("base-gain", sg), ("base-norm", sn)):
        raw = [f for f in names if table[f]["voiced_raw_blocks"] == 0]
        pin = [f for f in names if table[f]["voiced_blocks"] == 0]
        print("REPORT %s silent inputs, raw rule %d of %d: %s" % (label, len(raw), len(names), ", ".join(raw)))
        print("REPORT %s silent inputs, pin rule %d of %d: %s" % (label, len(pin), len(names), ", ".join(pin)))
    ready_unvoiced = [f for f in corpus if eg[f]["ready_any"] and sg[f]["voiced_raw_blocks"] == 0]
    print("REPORT base-gain gate-ready but unvoiced corpus files: " + (", ".join(ready_unvoiced) if ready_unvoiced else "none"))
    v.finish()


if __name__ == "__main__":
    main()

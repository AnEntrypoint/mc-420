import hashlib
import json
import math
import pathlib
import sys

import numpy as np

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "pitchtracker-render"))

from render_corpus import BLOCK, PINNED_HZ, PIN_TOL_HZ, SR, read_reference, read_wav

REFERENCE = REPO / "docs" / "witness" / "corpus-pitch-reference.md"
CORPUS = REPO / "test-audio-corpus" / "instruments"
SETTLE_S = 1.0


def refuse(msg):
    print("RESULT: REFUSED " + msg)
    sys.exit(2)


def artifact(root, name):
    p = pathlib.Path(root) / name
    if not p.is_file():
        refuse("missing " + str(p))
    print("input " + p.name + " sha256 " + hashlib.sha256(p.read_bytes()).hexdigest())
    return p


def settled(root, variant):
    rows = json.loads(artifact(root, "settled-" + variant + ".json").read_text())["rows"]
    return {r["file"]: r for r in rows}


def traces(root, variant):
    with np.load(artifact(root, "traces-" + variant + ".npz")) as z:
        return {k: z[k].astype(np.float64) for k in z.files}


def energy(root, variant):
    return json.loads(artifact(root, "energy-" + variant + ".json").read_text())


def native(root, candidate):
    rcs = {}
    for line in artifact(root, "native-" + candidate + ".txt").read_text().splitlines():
        name, rc = line.split()
        rcs[name] = int(rc)
    return rcs


def peaks():
    return read_reference(REFERENCE)


def corpus_wav(name):
    return read_wav(CORPUS / (name + ".wav")).astype(np.float64)


def is_sine(name):
    return name.startswith("sine_")


def block_times(n):
    return (np.arange(n) * BLOCK + BLOCK) / SR


def pinned(values):
    return np.isclose(values[:, None], np.array(PINNED_HZ)[None, :], rtol=0.0, atol=PIN_TOL_HZ).any(axis=1)


def at_hz(values, hz):
    return np.abs(values - hz) <= PIN_TOL_HZ


def cents(a, b):
    return 1200.0 * math.log2(a / b)


def move(a, b):
    if a == 0.0 and b == 0.0:
        return 0.0
    if a == 0.0 or b == 0.0:
        return math.inf
    return cents(a, b)


def fmt(d):
    return "inf" if math.isinf(d) else "%.2f c" % d


def same_files(tables):
    names = None
    for label, table in tables.items():
        if names is None:
            names = sorted(table)
        elif sorted(table) != names:
            refuse(label + " file set differs")
    return names


class Verdict:
    def __init__(self):
        self.controls = []
        self.fails = []

    def control(self, label, ok, detail):
        print(label + " " + ("PASS" if ok else "FAIL") + " " + detail)
        if not ok:
            self.controls.append(label)

    def check(self, label, ok, detail):
        print(label + " " + ("PASS" if ok else "FAIL") + " " + detail)
        if not ok:
            self.fails.append(label)

    def finish(self):
        if self.controls:
            print("RESULT: NOT-REPRODUCED " + ",".join(self.controls) + ("" if not self.fails else " (also failing " + ",".join(self.fails) + ")"))
            sys.exit(1)
        if self.fails:
            print("RESULT: REJECTED " + ",".join(self.fails))
            sys.exit(1)
        print("RESULT: ADMIT")
        sys.exit(0)

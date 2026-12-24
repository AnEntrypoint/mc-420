#!/usr/bin/env python3
import json
import os
import sys

LARGEST_SHIFT_SAMPLES = 1
FIRST_CLOCK_WITHIN_SAMPLES = 48000
RUNS_END_WITHIN_SAMPLES = 9600
JOINS_AND_LOSSES = {'ready': (1, 0), 'never': (0, 0), 'after-5': (1, 0), 'after-30': (1, 0), 'after-70': (1, 0), 'dropped': (2, 2)}


def clock(render):
    with open(os.path.join(render, 'bytes.log')) as f:
        rows = [line.split() for line in f]
    return [(int(at), int(byte)) for kind, at, byte in (r for r in rows if len(r) == 3) if kind == 'K']


def tempos(render):
    found = []
    with open(os.path.join(render, 'jam.jsonl')) as f:
        for line in f:
            bpm = json.loads(line).get('bpm')
            if isinstance(bpm, float) and 'n' in json.loads(line) and (not found or found[-1] != bpm):
                found.append(bpm)
    return found


def network(render):
    with open(os.path.join(render, 'aloop.log'), errors='replace') as f:
        log = f.read()
    return log.count('joined the network'), log.count('left the network')


def judge(ready, other):
    faults = []
    a, b = clock(ready), clock(other)
    ends = [row[-1][0] if row else 0 for row in (a, b)]
    if abs(ends[0] - ends[1]) > RUNS_END_WITHIN_SAMPLES:
        faults.append('last clock byte at sample %d against %d' % (ends[1], ends[0]))
    a, b = ([event for event in row if event[0] <= min(ends) + LARGEST_SHIFT_SAMPLES] for row in (a, b))
    if [byte for _, byte in a] != [byte for _, byte in b]:
        first = next((i for i, (x, y) in enumerate(zip(a, b)) if x[1] != y[1]), min(len(a), len(b)))
        faults.append('bytes differ from byte %d (%d against %d bytes)' % (first, len(b), len(a)))
    shift = max((abs(x[0] - y[0]) for x, y in zip(a, b)), default=0)
    if shift > LARGEST_SHIFT_SAMPLES:
        faults.append('a byte moved by %d samples' % shift)
    if not b or b[0][0] > FIRST_CLOCK_WITHIN_SAMPLES:
        faults.append('first clock byte at sample %s' % (b[0][0] if b else 'none'))
    if tempos(ready) != tempos(other):
        faults.append('tempos %s against %s' % (tempos(other), tempos(ready)))
    starts = sum(1 for _, byte in b if byte == 0xFA)
    kind = os.path.basename(other).split('-', 3)[3]
    if network(other) != JOINS_AND_LOSSES[kind]:
        faults.append('joins and losses %s, expected %s' % (network(other), JOINS_AND_LOSSES[kind]))
    print('%-28s %6d clock bytes, first at sample %s, %d Start, tempos %s, largest shift %d samples: %s' % (
        os.path.basename(other), len(b), b[0][0] if b else 'none', starts, tempos(other), shift, '; '.join(faults) or 'same as Wi-Fi at boot'))
    return not faults


verdicts = [judge(sys.argv[1], render) for render in sys.argv[1:]]
sys.exit(0 if all(verdicts) else 1)

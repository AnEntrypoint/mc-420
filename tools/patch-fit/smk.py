import json
import os
import pathlib
import sys

import numpy as np

from sound import RATE, resampled

HOLDS = {'bass': 0.4, 'lead': 0.5, 'stab': 0.4, 'pad': 2.0}
LONGEST = 2.2


def passed(checkout):
    listed = json.loads((pathlib.Path(checkout) / 'instrument' / 'listen' / 'patch' / 'list.json').read_text())
    return {entry['name']: entry for entry in sorted(listed['sounds'], key=lambda e: e['number']) if entry['state'] == 'passed'}


def tools_of(checkout):
    return pathlib.Path(checkout) / 'instrument' / 'listen' / 'patch'


def clips_of(made):
    low, high = made['range']
    middle = made.get('note', (low + high) // 2)
    hold = min(LONGEST, max(0.12, made.get('hold') or HOLDS[made['kind']]))
    long = min(LONGEST, 2 * hold)
    tail = min(1.5, 0.45 + made['patch'].get('release', 0.3))
    clip = lambda keys, strength, held: (round(held + tail, 3), [(0, round(held, 3), key, strength) for key in keys])
    third = max(1, (high - low) // 3)
    searched = [clip((middle,), 100, hold), clip((middle,), 45, hold), clip((low + third // 2,), 112, long), clip((high - third // 2,), 78, hold)]
    held_out = [clip((low,), 90, hold), clip((high,), 104, hold), clip((middle + 2,), 66, long)]
    if made['kind'] in ('stab', 'pad'):
        held_out.append(clip((middle, middle + 3, middle + 7), 92, hold))
    return searched, held_out


def across_of(made):
    low, high = made['range']
    hold = min(LONGEST, max(0.12, made.get('hold') or HOLDS[made['kind']]))
    tail = min(1.5, 0.45 + made['patch'].get('release', 0.3))
    keys = sorted({round(k) for k in np.linspace(low, high, 7)})
    return [(round(hold + tail, 3), [(0, round(hold, 3), key, 100)]) for key in keys]


class Smk:
    def __init__(self, tools, work):
        at = pathlib.Path(tools).resolve()
        os.environ.setdefault('BENCH', str(work))
        sys.dont_write_bytecode = True
        sys.path[:0] = [str(at)]
        import gate
        self.gate = gate

    def render(self, name, made, clips, takes=2):
        gap, played, starts, beat = 1.5, [], [], 0.0
        for _ in range(takes):
            for seconds, notes in clips:
                starts.append((beat, seconds))
                played += [(beat + 2 * at, 2 * held, key, strength) for at, held, key, strength in notes]
                beat += np.ceil(2 * (seconds + gap))
        whole = self.gate.notes(name, made, played, beat).mean(1)
        rate = self.gate.RATE
        cut = []
        for beat, seconds in starts:
            count = -(-round(seconds * RATE) // 32) * 32
            x = resampled(whole[round(beat * rate / 2):][: round(seconds * rate)], rate, RATE)
            cut.append(np.pad(x, (0, max(0, count - len(x))))[:count].astype(np.float32))
        return [cut[k * len(clips):(k + 1) * len(clips)] for k in range(takes)]

    def apart(self, a, b):
        two = [np.repeat(resampled(x, RATE, self.gate.RATE)[:, None], 2, axis=1) for x in (a, b)]
        return self.gate.apart(*(self.gate.print_of(x) for x in two))

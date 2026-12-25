#!/usr/bin/env python3
import argparse
import concurrent.futures
import importlib
import json
import multiprocessing
import os
import pathlib
import sys
import time

for threads in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS'):
    os.environ[threads] = '1'
os.environ['ONE_HELD'] = '1'

import numpy as np

import sound
from search import Evolution, inside
from smk import Smk, clips_of

FAMILIES = ('psy', 'psydub', 'roots', 'deep')
KEPT = {'level', 'open', 'ratio', 'uneven', 'strum', 'width', 'mono', 'sync', 'restart', 'sub_down', 'wave', 'delay', 'full', 'glide', 'beats', 'vary'}
TIMES = {'attack', 'decay', 'release', 'open_attack', 'open_decay', 'bend_time', 'squelch_time', 'mouth_time', 'speed', 'wander_speed'}


def reach(patches):
    found = {}
    for name in sorted(set(patches[-1]) - KEPT):
        values = [float(p[name]) for p in patches if name in p]
        low, high = min(values), max(values)
        if high > low:
            found[name] = (max(low, 0.0005), high, True) if name in TIMES else (low, high, False)
    return found


def place(value, low, high, by_ratio):
    return float(np.clip(np.log(max(value, low) / low) / np.log(high / low) if by_ratio else (value - low) / (high - low), 0, 1))


def value(place, low, high, by_ratio):
    return round(float(low * (high / low) ** place if by_ratio else low + (high - low) * place), 5)


def given_clips(path):
    import soundfile
    clips, wanted = [], []
    for one in json.loads(path.read_text()):
        x, rate = soundfile.read(path.parent / one['file'], always_2d=True)
        x = sound.resampled(x.mean(1), rate, sound.RATE).astype(np.float32)
        count = len(x) // 32 * 32
        wanted.append(x[:count])
        clips.append((count / sound.RATE, [(0, one['hold'], one['note'], one['strength'])]))
    return clips, wanted


class Near:
    def __init__(self, name, made, smk, spans):
        self.name, self.made, self.smk, self.spans = name, made, smk, spans

    def patch(self, x):
        return self.made['patch'] | {n: value(v, *self.spans[n]) for n, v in zip(self.spans, x)}

    def played(self, patch, clips):
        return self.smk.render(self.name, self.made | {'patch': patch}, clips, 1)[0]

    def apart(self, patch, clips, marks):
        return sound.distance(marks, [sound.heard(x) for x in self.played(patch, clips)])[0]


def cost(x):
    return NEAR.apart(NEAR.patch(x), *GOAL)


def main():
    global NEAR, GOAL
    ask = argparse.ArgumentParser(description='moves a patch of SMK-420 towards given clips; runs in the patch bench of SMK-420, where TOOLS, PATCHES and OUT are set')
    ask.add_argument('module', help='the family file that holds the patch to begin with')
    ask.add_argument('sound')
    ask.add_argument('wanted', help='a json list of {file, note, strength, hold}, or MODULE:SOUND for another patch')
    ask.add_argument('--minutes', type=float, default=10.0)
    ask.add_argument('--seed', type=int, default=1)
    options = ask.parse_args()
    out = pathlib.Path(os.environ.get('OUT', 'out'))
    smk = Smk(os.environ['TOOLS'], out / 'work')
    sys.path.append(os.environ['TOOLS'] + '/families')
    made = importlib.import_module(options.module).SOUNDS[options.sound]
    if ':' in options.wanted:
        module, name = options.wanted.split(':', 1)
        other = importlib.import_module(module).SOUNDS[name]
        clips, held_out = clips_of(other)
        takes = smk.render('wanted', other, clips + held_out, 1)[0]
        wanted, unseen = takes[:len(clips)], takes[len(clips):]
    else:
        clips, wanted = given_clips(pathlib.Path(options.wanted))
        held_out, unseen = [], []
    spans = reach([s['patch'] for f in FAMILIES for s in importlib.import_module(f).SOUNDS.values()] + [made['patch']])
    NEAR, GOAL = Near(options.sound, made, smk, spans), (clips, [sound.heard(x) for x in wanted])
    start = np.array([place(float(made['patch'][n]), *spans[n]) for n in spans])
    found = made['patch']
    until = time.monotonic() + 60 * options.minutes
    began = best_cost = NEAR.apart(found, *GOAL)
    best, asked, turn = start, 1, 0
    with concurrent.futures.ProcessPoolExecutor(os.cpu_count(), multiprocessing.get_context('fork')) as pool:
        while time.monotonic() < until:
            search = Evolution(best, (0.12, 0.2, 0.06)[turn % 3], options.seed + turn)
            still = 0
            while time.monotonic() < until and still < 40 and search.step > 0.004:
                tried = search.ask()
                costs = np.array(list(pool.map(cost, map(inside, tried)))) + 20 * ((tried - inside(tried)) ** 2).sum(1)
                asked += len(tried)
                search.tell(costs)
                k = int(np.argmin(costs))
                still += 1
                if costs[k] < best_cost:
                    best, best_cost, still = inside(tried[k]), float(costs[k]), 0
                    found = NEAR.patch(best)
            turn += 1
    changed = {n: v for n, v in found.items() if v != made['patch'].get(n)}
    said = 'near %s: %.2f to %.2f dB, %d patches' % (options.sound, began, best_cost, asked)
    if held_out:
        marks = [sound.heard(x) for x in unseen]
        said += ', held out %.2f to %.2f' % tuple(NEAR.apart(p, held_out, marks) for p in (made['patch'], found))
    print(said)
    print(json.dumps(changed, indent=1))
    out.mkdir(parents=True, exist_ok=True)
    (out / ('near-%s.json' % options.sound.lower().replace(' ', '-'))).write_text(json.dumps({'said': said, 'patch': found}, indent=1) + '\n')
    for which, patch in (('before', made['patch']), ('after', found)):
        sound.saved(out / ('near-%s.wav' % which), np.concatenate(NEAR.played(patch, clips)))
    sound.saved(out / 'near-wanted.wav', np.concatenate(wanted))
    return 0


if __name__ == '__main__':
    sys.exit(main())

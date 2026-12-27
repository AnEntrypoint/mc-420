#!/usr/bin/env python3
import argparse
import concurrent.futures
import json
import os
import pathlib
import time
import zlib

for threads in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS'):
    os.environ[threads] = '1'

import numpy as np

import surge
import sound
from search import evolve
from smk import Smk, across_of, clips_of, passed, tools_of

MOVED = ('Motion', 'MotionRate', 'Envelope', 'Bite', 'SubNoise', 'Interval', 'Attack', 'Decay', 'Sustain', 'Release', 'Cutoff', 'Resonance', 'Drive',
         'ToFilter', 'ToShape', 'ToPitch', 'ToLevel', 'ToBite', 'Shape', 'Harmonics', 'Morph', 'Aux', 'FilterAttack', 'FilterDecay', 'FilterSustain', 'FilterRelease',
         'KeyFollow', 'Velocity', 'PitchEnvelope', 'StrengthToShape', 'StrengthToMorph', 'StrengthToDrive', 'MotionLate', 'MotionDies', 'StrikeShape', 'StrikePuff', 'Width')
AT_REST = {'Harmonics': 0.5, 'Shape': 0.5, 'Morph': 0.5, 'Aux': 0.0, 'PitchEnvelope': 0.5, 'StrengthToShape': 0.5, 'StrengthToMorph': 0.5, 'StrengthToDrive': 0.5, 'MotionRate': 0.4,
           'FilterType': 0.5 / 8, 'Engine': 0.5 / 16, 'Interval': 0.5}
SWITCHES = ('ToFilter', 'ToShape', 'ToPitch', 'ToLevel', 'ToBite')
ENGINES, FILTERS = 11, 8
MOST_WIDTH = 0.34
ROOM_DB = 5.5
AWAY = 0.6
STEADY_DB = 0.5
BETTER_PART, BETTER_DB, WORST_PART = 0.12, 0.4, 1.15
UNEVEN_DB, UNEVEN_AT_MOST_DB, UNEVEN_WEIGHT = 2.5, 4.0, 0.35


class Fit:
    def __init__(self, synth, kind, start, clips, wanted):
        self.synth, self.kind, self.clips = synth, kind, clips
        self.level = surge.level_clip(kind)
        self.wanted = [sound.heard(x) for x in wanted]
        self.fixed = {k: v for k, v in start.items() if k not in MOVED and k != 'Level'}
        for name in ('Engine', 'FilterType'):
            self.fixed.setdefault(name, AT_REST[name])
        self.start = np.array([(0.75 if start.get(n, 0) > 0.5 else 0.25) if n in SWITCHES else start.get(n, AT_REST.get(n, 0.0)) for n in MOVED])
        self.widest = max(MOST_WIDTH, start.get('Width', 0.0))
        self.asked = 0
        self.across, self.shape = None, None
        self.steady = max(STEADY_DB, self.swing({k: v for k, v in start.items() if k != 'Level'}))

    def dials(self, x, fixed=None):
        placed = dict(self.fixed if fixed is None else fixed)
        for name, v in zip(MOVED, x):
            placed[name] = (1.0 if v > 0.5 else 0.0) if name in SWITCHES else min(self.widest, float(v)) if name == 'Width' else float(v)
        return shortened(placed)

    def swing(self, dials):
        levels = [surge.level_wanted(x) for x in self.synth.play(dials | {'Level': 0.8}, [self.level] * 8)]
        return max(levels) - min(levels)

    def measure(self, dials, clips, wanted):
        found = self.synth.play(dials | {'Level': 0.8}, list(clips) + [self.level] * 3)
        self.asked += 1
        apart, said = sound.distance(wanted, [sound.heard(x) for x in found[:-3]])
        self.levels = [surge.level_wanted(x) for x in found[-3:]]
        return apart, said, float(np.mean(self.levels))

    def uneven(self, dials, takes=2):
        heard = self.synth.play(dials | {'Level': 0.8}, list(self.across) * takes)
        ours = np.array([surge.level_wanted(x) for x in heard]).reshape(takes, -1).mean(0)
        return float(np.ptp(-ours - self.shape))

    def tilted(self, dials):
        return UNEVEN_WEIGHT * max(0.0, self.uneven(dials) - UNEVEN_DB) if self.across else 0.0

    def cost(self, x, fixed=None):
        dials = self.dials(x, fixed)
        apart, _, gain = self.measure(dials, self.clips, self.wanted)
        return apart + max(0.0, gain - ROOM_DB) + max(0.0, max(self.levels) - min(self.levels) - 0.7 * self.steady) + AWAY * float(np.abs(x - self.start).mean()) + self.tilted(dials)


def shortened(dials):
    silent = {'Motion': ('MotionLate', 'MotionDies')}
    kept = dict(dials)
    if int(kept.get('MotionSpeed', 0) * 10) > 0:
        kept.pop('MotionRate', None)
    for dial, others in silent.items():
        if kept.get(dial, 0) <= 0:
            for other in others:
                kept.pop(other, None)
    for name in ('Aux', 'Bite', 'Width', 'MotionLate', 'MotionDies', 'StrikeShape', 'StrikePuff', 'ToPitch', 'ToLevel', 'ToBite', 'Velocity', 'KeyFollow', 'ToPan', 'ToWidth'):
        if kept.get(name, 1.0) <= 0.004:
            kept.pop(name, None)
    for name in ('StrengthToShape', 'StrengthToMorph', 'StrengthToDrive', 'PitchEnvelope', 'Interval', 'SubNoise'):
        if abs(kept.get(name, 0.0) - 0.5) <= 0.004:
            kept.pop(name, None)
    return kept


def search(fit, seconds, seed):
    until = time.monotonic() + seconds
    left = lambda: until - time.monotonic()
    random = np.random.default_rng(seed)
    at = {name: k for k, name in enumerate(MOVED)}
    colours = [None] + [dict(zip(('Harmonics', 'Shape', 'Morph'), c)) for c in ((0.5, 0.5, 0.5), (0.2, 0.3, 0.5), (0.5, 0.7, 0.2), (0.8, 0.4, 0.8))]
    tried = []
    for engine in range(ENGINES):
        for colour in colours:
            x = fit.start.copy()
            for name, v in (colour or {}).items():
                x[at[name]] = v
            fixed = fit.fixed | {'Engine': (engine + 0.5) / 16}
            tried.append((fit.cost(x, fixed), x, fixed))
    tried.sort(key=lambda t: t[0])
    for _, x, fixed in tried[:4]:
        for kind in range(FILTERS):
            both = fixed | {'FilterType': (kind + 0.5) / 8}
            tried.append((fit.cost(x, both), x, both))
    tried.sort(key=lambda t: t[0])
    chosen = [(fit.cost(fit.start), fit.start, dict(fit.fixed))]
    for each in tried:
        if all(each[2] != other[2] for other in chosen) and len(chosen) < 5:
            chosen.append(each)
    short = 0.45 * left() / len(chosen)
    grown = []
    for k, (_, x, fixed) in enumerate(chosen):
        best, cost, _ = evolve(lambda x: fit.cost(x, fixed), x, 0.12, short, seed + k)
        grown.append((cost, best, fixed))
    grown.sort(key=lambda t: t[0])
    finalists = list(grown[:3])
    cost, x, fixed = grown[0]
    while left() > 5:
        again, its, _ = evolve(lambda x: fit.cost(x, fixed), x + random.normal(0, 0.02, len(x)), 0.06 + 0.12 * random.random(), left(), int(random.integers(1 << 30)), int(random.choice((14, 24, 40))))
        if its < cost:
            cost, x = its, again
            finalists.append((cost, x, fixed))
    return finalists


def one(job):
    name, made, start, options, seconds, turn = job
    began = time.monotonic()
    out = pathlib.Path(options.out)
    seed = zlib.crc32(name.encode()) % 100000 + 7919 * turn
    synth = surge.Synth(options.bench)
    searched, held_out = clips_of(made)
    across = across_of(made) if options.across and not options.prove else []
    smk = None
    if options.checkout and not options.prove:
        smk = Smk(tools_of(options.checkout), out / ('work/%d' % turn))
        takes = smk.render(name, made, searched + held_out + across)
    else:
        random = np.random.default_rng(seed)
        hidden = Fit(synth, made['kind'], start, searched, [np.zeros(4800, np.float32) + 1e-6] * len(searched))
        turned = hidden.dials(np.clip(hidden.start + random.normal(0, 0.12, len(MOVED)) * np.array([n not in SWITCHES for n in MOVED]), 0, 1))
        takes = [synth.play(turned | {'Level': 0.8}, searched + held_out) for _ in range(2)]
    count = len(searched)
    fit = Fit(synth, made['kind'], start, searched, takes[0][:count])
    end = count + len(held_out)
    if across:
        fit.across = across
        fit.shape = -np.array([[surge.level_wanted(x) for x in take[end:]] for take in takes]).mean(0)
    takes = [take[:end] for take in takes]
    unseen = [sound.heard(x) for x in takes[0][count:]]
    floor = sound.distance(unseen, [sound.heard(x) for x in takes[1][count:]])[0]
    mean = lambda dials, clips, wanted: float(np.mean([fit.measure(dials, clips, wanted)[0] for _ in range(3)]))
    shipped = {k: v for k, v in start.items() if k != 'Level'}
    finalists = search(fit, seconds, seed)
    scored = sorted(((mean(fit.dials(x, fixed), searched, fit.wanted) + fit.tilted(fit.dials(x, fixed)), k) for k, (_, x, fixed) in enumerate(finalists)))
    _, x, fixed = finalists[scored[0][1]]
    dials = fit.dials(x, fixed)
    _, said, gain = fit.measure(dials, held_out, unseen)
    found = {'name': name, 'patch': surge.mark_of(made['patch']), 'kind': made['kind'], 'asked': fit.asked, 'seconds': round(time.monotonic() - began),
             'searched': [round(mean(shipped, searched, fit.wanted), 2), round(scored[0][0], 2)],
             'held_out': [round(mean(shipped, held_out, unseen), 2), round(mean(dials, held_out, unseen), 2)], 'floor': round(floor, 2),
             'parts': {k: [round(a, 2), round(said[k], 2)] for k, a in fit.measure(shipped, held_out, unseen)[1].items()}, 'gain': round(gain, 2),
             'dials': {k: round(float(v), 5) for k, v in dials.items()}}
    before, after = (synth.play(d | {'Level': 0.8}, held_out) for d in (shipped, dials))
    alone = lambda w, f: sound.distance([sound.heard(w)], [sound.heard(f)])[0]
    each = [[round(alone(w, b), 2), round(alone(w, a), 2)] for w, b, a in zip(takes[0][count:], before, after)]
    found['each'] = each
    found['swing'] = [round(fit.steady, 2), round(fit.swing(dials), 2)]
    if smk:
        found['print'] = [round(float(np.mean([smk.apart(w, x) for w, x in zip(takes[0][count:], heard)])), 2) for heard in (before, after)]
    was, now = found['held_out']
    found['lands'] = bool(was - now >= max(BETTER_DB, BETTER_PART * was) and gain <= ROOM_DB + 0.3 and found['swing'][1] <= 1.1 * found['swing'][0] and all(a <= WORST_PART * b + 0.2 for b, a in each)
                          and (not smk or found['print'][1] <= found['print'][0]))
    if across:
        found['uneven'] = [round(fit.uneven(d, 8), 2) for d in (shipped, dials)]
        found['lands'] = bool(found['uneven'][1] <= UNEVEN_AT_MOST_DB and found['uneven'][1] < found['uneven'][0] - 1.0 and now <= was and gain <= ROOM_DB + 0.3
                              and found['swing'][1] <= 1.1 * found['swing'][0] and all(a <= WORST_PART * b + 0.2 for b, a in each) and (not smk or found['print'][1] <= found['print'][0]))
    folder = out / 'clips'
    folder.mkdir(parents=True, exist_ok=True)
    even = lambda xs: np.concatenate(xs) * 0.1 / (np.sqrt(np.mean(np.concatenate(xs) ** 2)) + 1e-9)
    for which, xs in (('smk', takes[0][count:]), ('before', before), ('after', after)):
        sound.saved(folder / ('%s%s-%s.wav' % (name.lower().replace(' ', '-'), '-%d' % turn if turn else '', which)), even(xs))
    synth.server.stdin.close()
    return found


def starts(checkout, names, fitted):
    bank = surge.bank()
    kept = json.loads((surge.REPO / 'tools' / 'shelf-bank' / 'fits.json').read_text()) if fitted else {}
    levels = json.loads((surge.REPO / 'tools' / 'shelf-bank' / 'levels.json').read_text())
    for name, entry in passed(checkout).items():
        if names and name not in names:
            continue
        made = bank.family_module(pathlib.Path(checkout), entry['family']).SOUNDS[name]
        yield name, made, kept[name]['dials'] if name in kept else dict(bank.placements(made['patch'], levels.get(name, 0.0)))


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument('checkout', help='a checkout of SMK-420')
    ask.add_argument('bench', help='the patch_bench program')
    ask.add_argument('out')
    ask.add_argument('--sounds', default='', help='names with commas, empty for all')
    ask.add_argument('--part', default='0/1')
    ask.add_argument('--minutes', type=float, default=10.0, help='for each sound')
    ask.add_argument('--prove', action='store_true', help='the wanted sound is a patch of the synth itself, turned at random')
    ask.add_argument('--jobs', type=int, default=os.cpu_count())
    ask.add_argument('--across', action='store_true', help='starts from the fit that is kept and also holds the level from key to key to the SMK-420')
    ask.add_argument('--tries', type=int, default=1, help='searches for each sound, each from another seed')
    options = ask.parse_args()
    names = [n.strip().upper() for n in options.sounds.split(',') if n.strip()]
    part, parts = map(int, options.part.split('/'))
    jobs = [(name, made, start, options, 60 * options.minutes, turn) for turn in range(options.tries) for name, made, start in starts(options.checkout, names, options.across)][part::parts]
    out = pathlib.Path(options.out)
    (out / 'work').mkdir(parents=True, exist_ok=True)
    fits, every, wrong = {}, [], 0
    with concurrent.futures.ProcessPoolExecutor(options.jobs) as pool:
        for job in concurrent.futures.as_completed([pool.submit(one, job) for job in jobs]):
            f = job.result()
            every.append(f)
            if f['name'] not in fits or (f['lands'], -f['held_out'][1]) > (fits[f['name']]['lands'], -fits[f['name']]['held_out'][1]):
                fits[f['name']] = f
            print('fit %-12s %s searched %5.2f to %5.2f dB, held out %5.2f to %5.2f, two takes %5.2f%s, unsteady by %.1f of %.1f dB, %d patches' % (
                f['name'], 'lands ' if f['lands'] else 'stays ', *f['searched'], *f['held_out'], f['floor'], ', print %.1f to %.1f' % tuple(f['print']) if 'print' in f else '', f['swing'][1], f['swing'][0], f['asked']), flush=True)
            if 'uneven' in f:
                print('across the range %-12s %.1f to %.1f dB from the SMK-420' % (f['name'], *f['uneven']), flush=True)
            wrong += options.prove and not f['held_out'][1] < 0.6 * f['held_out'][0] and not f['held_out'][1] < 1.35 * f['floor']
    (out / ('fits-%d.json' % part)).write_text(json.dumps(fits, indent=1, sort_keys=True) + '\n')
    for f in every:
        print('FIT', json.dumps(f, separators=(',', ':')))
    print('fit: %d sounds, %d land%s' % (len(fits), sum(f['lands'] for f in fits.values()), ', %d not found again' % wrong if options.prove else ''))
    return 1 if wrong else 0


if __name__ == '__main__':
    raise SystemExit(main())

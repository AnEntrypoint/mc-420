#!/usr/bin/env python3
import argparse
import concurrent.futures
import json
import os
import re
import time
import zlib

import numpy as np

import fit as fits
import sound
import surge
from search import evolve

FILE = surge.REPO / 'src' / 'dsp' / 'catalog_sounds.h'
ONE_NOTE = ('MODAL', 'SQUELCH', 'PERC', 'BASS')
WANTED_DB, QUIETEST_DB, LOUDEST_DB, MOST_PEAK = -16.0, -30.0, -15.0, 1.5
SECONDS, NOTES, TAKES = 0.5, (48, 60, 67), 3


def sounds():
    for family, name, placed in re.findall(r'^    \{"([^"]+)", "([^"]+)", \{(.*?)\}, \d+, Bank', FILE.read_text(), re.M):
        yield family, name, {dial: float(v) for dial, v in re.findall(r'\{(\w+), (-?[\d.]+)f\}', placed)}


def clips_of(family):
    keys = [(48,), (60,)] if family in ONE_NOTE else [NOTES, (60,)]
    return [(1.6, [(0, 0.9, key, 100) for key in held]) for held in keys]


def heard_level(x):
    fifth = len(x) // 5
    loudest = max(10 * np.log10(float((x[k * fifth:(k + 1) * fifth] ** 2).mean()) + 1e-12) for k in range(5))
    return loudest, 10 * np.log10(float((x ** 2).mean()) + 1e-12), 20 * np.log10(float(np.abs(x).max()) + 1e-9)


class Even:
    def __init__(self, synth, family, start):
        self.synth, self.start = synth, {k: v for k, v in start.items() if k != 'Level'}
        keys = (48,) if family in ONE_NOTE else NOTES
        self.level = (SECONDS, [(0, SECONDS, key, 100) for key in keys])
        self.clips = clips_of(family)
        self.wanted = [sound.heard(x) for x in synth.play(self.start | {'Level': 0.8}, self.clips)]
        self.names = [n for n in fits.MOVED if n not in fits.SWITCHES and n in self.start and n not in ('Interval', 'Attack', 'FilterAttack', 'Width', 'MotionRate')]
        self.x = np.array([self.start[n] for n in self.names])

    def dials(self, x):
        return self.start | {n: round(float(v), 6) for n, v in zip(self.names, x)}

    def measure(self, dials, level=0.8, takes=TAKES):
        return np.mean([heard_level(x) for x in self.synth.play(dials | {'Level': level}, [self.level] * takes)], axis=0)

    def gain(self, dials):
        fifth, whole, peak = self.measure(dials)
        by = min(WANTED_DB - fifth, 20 * np.log10(MOST_PEAK) - peak)
        by = min(by, LOUDEST_DB - whole)
        return by, whole, peak

    def missing(self, dials):
        by, whole, peak = self.gain(dials)
        short = max(0.0, WANTED_DB - self.measure(dials)[0] - by)
        return max(0.0, by - fits.ROOM_DB) + max(0.0, QUIETEST_DB - whole - min(by, fits.ROOM_DB)) + 0.3 * short

    def apart(self, dials):
        found = [sound.heard(x) for x in self.synth.play(dials | {'Level': 0.8}, self.clips)]
        return sound.distance(self.wanted, found)[0]

    def cost(self, x):
        dials = self.dials(x)
        return self.apart(dials) + 1.5 * self.missing(dials) + 2.0 * float(np.abs(x - self.x).mean())


def one(job):
    family, name, start, options = job
    began = time.monotonic()
    even = Even(surge.Synth(options.bench), family, start)
    dials, before, asked = dict(even.start), even.measure(start, start.get('Level', 0.8)), 0
    if even.missing(dials) > 1.0:
        best, cost = even.x, even.cost(even.x)
        turn = 0
        while time.monotonic() - began < 60 * options.minutes:
            left = 60 * options.minutes - (time.monotonic() - began)
            x, its, more = evolve(even.cost, best, 0.08 if turn else 0.15, left, zlib.crc32(name.encode()) % 100000 + turn, still=25)
            asked += more
            turn += 1
            if its < cost:
                best, cost = x, its
        dials = even.dials(best)
    by, _, _ = even.gain(dials)
    level = float(min(1.0, 0.8 * 10 ** (by / 60)))
    after, apart = even.measure(dials, level, 6), even.apart(dials)
    even.synth.server.stdin.close()
    return {'family': family, 'name': name, 'asked': asked, 'apart': round(apart, 2), 'before': [round(float(v), 1) for v in before], 'after': [round(float(v), 1) for v in after],
            'moved': {k: [start[k], v] for k, v in dials.items() if v != start[k]}, 'level': round(level, 6)}


def keep(found):
    text = FILE.read_text()
    for f in found:
        line = next(l for l in text.split('\n') if l.startswith('    {"%s", "%s", ' % (f['family'], f['name'])))
        new = line
        for dial, v in [(k, v[1]) for k, v in f['moved'].items()] + [('Level', f['level'])]:
            new, times = re.subn(r'\{%s, -?[\d.]+f\}' % dial, '{%s, %.6ff}' % (dial, v), new)
            assert times == 1, (f['name'], dial)
        text = text.replace(line, new)
    FILE.write_text(text)


def main():
    ask = argparse.ArgumentParser(description='brings every catalog sound to the level of the others, and changes a sound only where LEVEL alone cannot')
    ask.add_argument('bench', help='the patch_bench program, or a file of EVEN lines with --keep')
    ask.add_argument('--sounds', default='', help='names with commas, empty for all')
    ask.add_argument('--part', default='0/1')
    ask.add_argument('--minutes', type=float, default=5.0, help='for each sound that LEVEL alone cannot bring there')
    ask.add_argument('--jobs', type=int, default=os.cpu_count())
    ask.add_argument('--keep', action='store_true')
    options = ask.parse_args()
    if options.keep:
        keep([json.loads(line.split('EVEN ', 1)[1]) for line in open(options.bench) if 'EVEN {' in line])
        return
    names = [n.strip().upper() for n in options.sounds.split(',') if n.strip()]
    part, parts = map(int, options.part.split('/'))
    jobs = [(family, name, start, options) for family, name, start in sounds() if not names or name in names][part::parts]
    with concurrent.futures.ProcessPoolExecutor(options.jobs) as pool:
        for job in concurrent.futures.as_completed([pool.submit(one, job) for job in jobs]):
            print('EVEN', json.dumps(job.result(), separators=(',', ':')), flush=True)


if __name__ == '__main__':
    main()

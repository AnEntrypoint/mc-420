#!/usr/bin/env python3
import glob
import json
import math
import os
import random
import sys

import numpy as np

import places
import spots
import lesson
import listen
from felt import clip_of, start_of, turned
from measure import Heard, STEPPED

TRIES = 40
KEPT = STEPPED + ("glide", "level", "length", "late", "dies", "sinks", "hit_shape", "vel_shape", "vel_drive", "aux")
ONLY_NEAR = {"harmonic": 0.12, "sub_noise": 0.15, "pitch_env": 0.04, "morph": 0.35, "width": 0.3, "reverb": 0.25, "delay": 0.25, "release": 0.3, "filt_att": 0.25, "bite": 0.3}
STEP = spots.AS_IT_CAME - 1
IN_TUNE = 0.6
LEAST, MOST = 3.0, 15.0
NEARER = (1.5, 0.3)
EVEN = (3.0, 4.5)
EVEN_AT_LAST = (4.5, 7.0)
INAUDIBLE = -48.0
LOUDEST_PEAK = 0.9
TONELESS = ("HITS", "FX")


def key_clips(place):
    low = 36 if place.row == 0 and place.shelf < 3 else 48
    held, whole = (1.8, 2.0) if place.row == 3 and place.shelf < 3 else (0.7, 0.8)
    return [(whole, [(0.0, held, low + up, 100)]) for up in (0, 12, 24)]


class Shaped(Heard):
    def __init__(self, clips):
        x = clips[0]
        super().__init__(x)
        self.keys = [float(listen.loudest_400(k)) for k in clips[1:]]
        self.moves = float(np.abs(np.diff(self.tone[self.tone.max(axis=1) > -25.0], axis=0)).mean()) if (self.tone.max(axis=1) > -25.0).sum() > 1 else 0.0
        part = x[int(0.1 * lesson.RATE):int(0.9 * lesson.RATE)]
        s = np.abs(np.fft.rfft(part * np.hanning(len(part)), 65536)) ** 2
        f = np.fft.rfftfreq(65536, 1.0 / lesson.RATE)
        keep = (f > 60.0) & (f < 4000.0)
        classes = np.round(24.0 * np.log2(f[keep] / 440.0)).astype(int) % 24
        chroma = np.bincount(classes, weights=s[keep], minlength=24)
        self.chroma = chroma / (np.linalg.norm(chroma) + 1e-30)


def louder(one, base):
    by = [one.level - base.level] + [k - b for k, b in zip(one.keys, base.keys) if b > INAUDIBLE]
    middle = (max(by) + min(by)) / 2.0
    return middle, max(by) - middle


def levelled(level, by_db):
    return min(1.0, max(0.3, level * 10.0 ** (by_db / 60.0)))


def tries_of(sound, sweet, seed=""):
    rng, out = random.Random(sound.name + seed), []
    movable = [(d, low, high) for d, low, high in sweet if d not in KEPT]
    while movable and len(out) < TRIES:
        at, moved = {}, 0
        for dial, low, high in movable:
            base = start_of(sound, dial)
            if dial == "motion":
                low, high = math.sqrt(low), math.sqrt(high)
            near = ONLY_NEAR.get(dial, 1.0)
            low, high = max(low, base - near), min(high, base + near)
            if rng.random() < 0.65 and high > low:
                at[dial] = round(rng.uniform(low, high) * STEP) / STEP
                moved += 1
        if moved:
            out.append(at)
    return out


def with_shape(sound, at):
    placed = sound.placed
    for dial, to in at.items():
        placed = [p for p in placed if p[0] != dial] + [(dial, to)]
    return placed


def chosen(base, heard, toneless, room_above, least=LEAST, in_tune=IN_TUNE, even=EVEN[0]):
    def far(a, b):
        return listen.far(a.tone, b.tone)
    fit = []
    for at, one in heard:
        distance, (by, uneven) = far(base, one), louder(one, base)
        by = -by
        if uneven <= even and least <= distance <= MOST and -10.0 < by < room_above and one.peak * 10.0 ** (by / 20.0) < LOUDEST_PEAK + 0.05 and (toneless or float(one.chroma @ base.chroma) > in_tune):
            fit.append((at, one, distance, math.log2(one.bright / base.bright), one.moves - base.moves))
    found = []
    for score in (lambda c: 4.0 * c[3] + 0.3 * min(c[2], 9.0), lambda c: -4.0 * c[3] + 0.3 * min(c[2], 9.0), lambda c: 3.0 * c[4] + 0.5 * c[2] - 1.5 * abs(c[3])):
        room = [c for c in fit if all(far(c[1], other[1]) >= least for other in found)]
        if not room:
            return None
        found.append(max(room, key=score))
    return found


def main():
    part, parts = (int(v) for v in sys.argv[2].split("/"))
    sounds, rows = spots.read()
    family = {p.sound.name: p for p in places.read()[2]}
    names = places.read()[1]
    path = "%s.%d.json" % (sys.argv[1], part)
    shaped = json.load(open(path)) if os.path.exists(path) else {}
    for s in sounds[part::parts]:
        if s.name in shaped:
            continue
        place = family[s.name]
        sweet = [(d, l / 255, h / 255) for d, l, h in rows[s.name][0]]
        clips, tries, heard = clip_of(place) + key_clips(place), [], [Shaped(lesson.render([(s.placed, clip_of(place) + key_clips(place), 120)], 1)[0])]
        base = heard[0]
        level = start_of(s, "level") if dict(s.placed).get("level") else 0.8
        room, toneless, found = 60.0 * math.log10(1.0 / level) + 0.3, names[place.family] in TONELESS, None
        for more in ("", " again", " once more", " wider"):
            tries += tries_of(s, [(d, 0.0, 1.0) for d, _, _ in sweet] if more == " wider" else sweet, more)
            heard += [Shaped(x) for x in lesson.render([(with_shape(s, at), clips, 120) for at in tries[len(heard) - 1:]], 1)]
            ways = [(LEAST, IN_TUNE, even) for even in EVEN] + ([NEARER + (even,) for even in EVEN_AT_LAST] if more else [])
            found = next(filter(None, (chosen(base, list(zip(tries, heard[1:])), toneless, room, *way) for way in ways)), None)
            if found:
                break
        if not found:
            print(s.name, "has no three shapes", flush=True)
            continue
        levels = [levelled(level, -louder(one, base)[0]) for _, one, *_ in found]
        for turn in range(2):
            again = [Shaped(x) for x in lesson.render([(with_shape(s, dict(at, level=level)), clips, 120) for (at, *_), level in zip(found, levels)], 1)]
            levels = [levelled(level, min(-louder(one, base)[0], 20.0 * math.log10(LOUDEST_PEAK / max(one.peak, 1e-6)))) for level, one in zip(levels, again)]
        shaped[s.name] = {
            "shapes": [[round(at[d] * STEP) if d in at else spots.AS_IT_CAME for d in s.bank] + [round(level * STEP)] for (at, *_), level in zip(found, levels)],
            "heard": [[round(float(v), 2) for v in (far, bright, moves, *louder(one, base), one.peak)] for (_, _, far, bright, moves), one in zip(found, again)],
        }
        json.dump(shaped, open(path, "w"))


def gather():
    _, rows = spots.read()
    shaped = {}
    for path in glob.glob(sys.argv[2] + ".*.json"):
        shaped.update(json.load(open(path)))
    for name, one in shaped.items():
        rows[name] = rows[name][0], one["shapes"]
    spots.write(rows)
    print("%d sounds have their shapes" % len(shaped))


if __name__ == "__main__":
    gather() if sys.argv[1] == "--gather" else main()

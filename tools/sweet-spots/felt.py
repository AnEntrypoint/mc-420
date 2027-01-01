#!/usr/bin/env python3
import json
import os
import sys

import places
import lesson
import listen

CANDIDATES = ("cutoff resonance envelope drive decay release attack motion speed free_rate width sub_noise shape morph harmonic interval bite aux glide "
              "filt_att filt_dec pitch_env hit_shape hit_puff delay reverb sinks length").split()
STEP = 0.25
BASE = {"motion": 0.0, "glide": 0.0, "bite": 0.0, "width": 0.0, "late": 0.0, "dies": 0.0, "aux": 0.0, "delay": 0.0, "reverb": 0.0, "sinks": 0.0, "hit_shape": 0.0, "hit_puff": 0.0}
OUT = os.path.join(places.HERE, "felt.json")


def start_of(sound, dial):
    return dict(sound.placed).get(dial, BASE.get(dial, 0.5))


def clip_of(place, dial=None):
    low, high = getattr(place.sound, "keys", (36, 72))
    if place.index < 91:
        low, high = (29, 48) if place.row == 0 else (43, 79)
    middle = (low + high) // 2
    if dial == "glide":
        return [(2.4, [(0.0, 0.8, middle, 100), (0.6, 0.6, middle + 7, 100), (1.1, 0.8, middle - 5, 100)])]
    if place.row == 3 and place.shelf < 3:
        return [(3.2, [(0.0, 2.2, middle, 100)])]
    return [(2.4, [(0.0, 0.9, middle, 100), (1.0, 0.25, middle + 3, 60), (1.3, 0.5, middle, 115)])]


def turned(sound, dial, to):
    return [p for p in sound.placed if p[0] != dial] + [(dial, to)]


def main():
    _, _, all_places = places.read()
    part, parts = (int(x) for x in sys.argv[1].split("/")) if len(sys.argv) > 1 else (0, 1)
    found = {}
    for p in all_places[part::parts]:
        jobs, whose = [], []
        for dial in dict.fromkeys([None, "glide"] + p.sound.bank + CANDIDATES):
            clip = clip_of(p, dial)
            if dial in (None, "glide"):
                jobs.append((p.sound.placed, clip, 120))
                whose.append((dial, 0))
            if dial is None:
                continue
            at = start_of(p.sound, dial)
            for to in (max(0.0, at - STEP), min(1.0, at + STEP)):
                if to != at:
                    jobs.append((turned(p.sound, dial, to), clip, 120))
                    whose.append((dial, to - at))
        plain = {}
        felt = {}
        for (dial, by), x in zip(whose, lesson.render(jobs, 1)):
            here = (listen.tones(x[0]), listen.loudest_400(x[0]))
            if by == 0:
                plain[dial] = here
                continue
            tone, level = plain["glide" if dial == "glide" else None]
            felt.setdefault(dial, []).append([round(by, 3), round(float(listen.far(tone, here[0])), 2), round(float(here[1] - level), 2)])
        found[p.sound.name] = felt
    json.dump(found, open(OUT.replace(".json", ".%d.json" % part), "w"))


if __name__ == "__main__":
    sys.exit(main())

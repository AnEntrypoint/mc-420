#!/usr/bin/env python3
import json
import os
import sys

import numpy as np

import places
import lesson
import listen
from felt import clip_of, start_of, turned

CANONICAL = 64
STEPPED = ("engine", "speed", "free_rate", "octave", "pitch", "interval", "dly_time", "space", "contour", "key_track", "velocity", "glide")
GRID = [k / 10 for k in range(11)]


class Heard:
    def __init__(self, x):
        self.level, self.peak = float(listen.loudest_400(x)), float(np.abs(x).max())
        s, f = listen.spectra(x.astype(np.float32), hop=960)
        power = s.astype(np.float32) ** 2
        loud = power.sum(axis=1)
        self.bright = float((listen.centres_of(s, f) * loud).sum() / (loud.sum() + 1e-30))
        bands = power @ listen.bands().T.astype(np.float32)
        n = len(bands) // 4
        bands = bands[:n * 4].reshape(n, 4, -1).mean(axis=1)
        self.tone = np.maximum(10.0 * np.log10(bands / (bands.sum(axis=1).max() + 1e-30) + 1e-12), -50.0)

    def against(self, base, before):
        return [round(float(v), 3) for v in (listen.far(base.tone, self.tone), listen.far(before.tone, self.tone) if before else 0.0, self.level, self.peak, self.bright)]


def main():
    part, parts = (int(v) for v in sys.argv[2].split("/"))
    path = "%s.%d.json" % (sys.argv[1], part)
    found = json.load(open(path)) if os.path.exists(path) else {}
    for p in places.read()[2][part::parts]:
        if p.sound.name in found:
            continue
        jobs, whose = [(p.sound.placed, clip_of(p), 120)], [None]
        for dial in p.sound.bank:
            if dial in STEPPED:
                continue
            clip = clip_of(p, dial)
            for to in GRID:
                jobs.append((turned(p.sound, dial, to), clip, 120))
                whose.append(dial)
        curves, base, before, last = {}, None, None, None
        for dial, clips in zip(whose, lesson.render(jobs, 1)):
            one = Heard(clips[0])
            if dial is None:
                base = one
                continue
            curves.setdefault(dial, []).append(one.against(base, before if dial == last else None))
            before, last = one, dial
        found[p.sound.name] = {"base": base.against(base, None), "at": {d: start_of(p.sound, d) for d in curves}, "curves": curves}
        json.dump(found, open(path, "w"))


if __name__ == "__main__":
    main()

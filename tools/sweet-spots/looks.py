#!/usr/bin/env python3
import json
import os
import sys

import numpy as np

import places
import lesson
import listen

PAGE = os.path.join(os.path.dirname(os.path.dirname(places.HERE)), "web", "shelf.json")
NUMBERED = 64
HELD = (0.5, 1.0, 0.5, 6.0)


def share(value, low, high):
    return round(float(np.clip(np.log(max(value, 1e-9) / low) / np.log(high / low), 0, 1)), 2)


def look(x):
    s, f = listen.spectra(x)
    power = s ** 2
    loud = 10 * np.log10(power.sum(axis=1) + 1e-14)
    sounding = np.flatnonzero(loud > loud.max() - 20)
    lasts = (sounding[-1] - sounding[0] + 1) * 480 / lesson.RATE
    square = f ** 2
    ear = (12194 ** 2 * square ** 2 / ((square + 20.6 ** 2) * np.sqrt((square + 107.7 ** 2) * (square + 737.9 ** 2)) * (square + 12194 ** 2) + 1e-9)) ** 2
    part = power[sounding] * ear
    centre = np.exp((np.log(f[1:]) * part[:, 1:]).sum(axis=1) / (part[:, 1:].sum(axis=1) + 1e-14))
    weight = part.sum(axis=1)
    bright = np.exp((np.log(centre) * weight).sum() / weight.sum())
    bands = part @ listen.bands().T + 1e-12
    shape = np.maximum(10 * np.log10(bands / bands.sum(axis=1, keepdims=True)), -35)[:: max(1, len(sounding) // 24)]
    heavy = 10 ** (shape.mean(axis=0) / 20)
    moving = float(np.sqrt((np.diff(shape, axis=0) ** 2 * heavy).sum() / (heavy.sum() * max(1, len(shape) - 1)))) if len(shape) > 2 else 0.0
    return [share(bright, 80, 4000), share(lasts, 0.03, 8.5), share(moving, 0.5, 8)]


def main():
    all_places = places.read()[2][NUMBERED:]
    jobs = []
    for p in all_places:
        low, high = getattr(p.sound, "keys", (48, 60))
        held = HELD[p.row]
        jobs.append((p.sound.placed, [(held + 3.0, [(0.0, held, (low + high) // 2, 100)])], 120))
    more = [{"place": NUMBERED + k, "name": p.sound.name, "look": look(out[0])} for k, (p, out) in enumerate(zip(all_places, lesson.render(jobs, int(sys.argv[1]) if len(sys.argv) > 1 else None)))]
    page = json.load(open(PAGE))

    def lines(every):
        return ",".join("\n" + json.dumps(one, separators=(",", ":")) for one in every)

    with open(PAGE, "w") as f:
        f.write('{"sounds":[%s],"kits":[%s],"more":[%s]}\n' % (lines(page["sounds"]), lines(page["kits"]), lines(more)))
    print("%d sounds have their look" % len(more))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
import glob
import json
import sys

import places
import spots
from measure import GRID, STEPPED

QUIETER, LOUDER, CLIPS = 12.0, 6.0, 0.98
SAME_TONE, SAME_LEVEL = 0.9, 0.4
NARROWEST = 0.3


def sweet_of(curve, at, base):
    far, step, level, peak = ([one[k] for one in curve] for k in range(4))
    here = min(range(len(GRID)), key=lambda k: abs(GRID[k] - at))

    def works(k):
        return level[k] > base[2] - QUIETER and level[k] < base[2] + LOUDER and peak[k] < max(CLIPS, base[3] * 1.05)

    def hardly_moves(a, b):
        return step[max(a, b)] < SAME_TONE and abs(level[a] - level[b]) < SAME_LEVEL

    low = high = here
    while low > 0 and works(low - 1):
        low -= 1
    while high < len(GRID) - 1 and works(high + 1):
        high += 1
    while low < here and hardly_moves(low, low + 1):
        low += 1
    while high > here and hardly_moves(high - 1, high):
        high -= 1
    low, high = min(GRID[low], at), max(GRID[high], at)
    while high - low < NARROWEST:
        low, high = max(0.0, low - 0.05), min(1.0, high + 0.05)
    return (0.0 if low < 0.06 else low), (1.0 if high > 0.94 else high)


def main():
    curves = {}
    for path in glob.glob(sys.argv[1] + ".*.json"):
        curves.update(json.load(open(path)))
    sounds, rows = {s.name: s for s in places.every_sound()}, {}
    for name, sound in sounds.items():
        known, spans = curves.get(name), []
        for dial in sound.bank:
            if not known or dial in STEPPED or dial not in known["curves"]:
                spans.append((dial,) + spots.WIDEST)
                continue
            low, high = sweet_of(known["curves"][dial], known["at"][dial], known["base"])
            if dial == "motion":
                low, high = low * low, high * high
            spans.append((dial, round(low * 255), round(high * 255)))
        rows[name] = spans, [[spots.AS_IT_CAME] * 9] * 3
    if "--write" in sys.argv:
        spots.write(rows)
    narrowed = [(h - l) / 255 for s, _ in rows.values() for _, l, h in s if (l, h) != spots.WIDEST]
    print("%d of %d knobs narrowed, to %.2f of their way on average" % (len(narrowed), 8 * len(rows), sum(narrowed) / max(1, len(narrowed))))
    for name in list(curves)[:: max(1, len(curves) // 12)]:
        print("%-10s" % name, " ".join("%s=%.2f-%.2f" % (d, l / 255, h / 255) for d, l, h in rows[name][0]))


if __name__ == "__main__":
    main()

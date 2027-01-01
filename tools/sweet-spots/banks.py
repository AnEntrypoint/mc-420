#!/usr/bin/env python3
import json
import os
import re
import sys

import places
import lesson

CANONICAL = 64
FAR = 40
ROLE = {
    "cutoff": {4: 0}, "resonance": {5: 0, 4: 12}, "drive": {6: 0}, "reverb": {7: 0}, "space": {7: 0}, "delay": {7: 3, 6: 5},
    "shape": {0: 0, 1: 1}, "morph": {0: 0, 1: 1}, "harmonic": {1: 0, 0: 1}, "bite": {1: 1, 0: 3}, "sub_noise": {1: 2, 0: 5, 3: 9},
    "interval": {1: 2, 0: 2, 3: 9}, "octave": {0: 3, 1: 4}, "pitch": {0: 3, 1: 4, 3: 9}, "pitch_env": {0: 3, 1: 3, 3: 6}, "engine": {0: 2},
    "hit_shape": {0: 4, 1: 4, 2: 7}, "hit_puff": {1: 4, 0: 5, 2: 7, 6: 9},
    "attack": {2: 0, 3: 8}, "filt_att": {2: 1, 4: 7, 3: 7}, "glide": {2: 2, 3: 6, 1: 9}, "release": {2: 3, 3: 2}, "length": {3: 2, 2: 4}, "decay": {3: 0, 2: 5}, "filt_dec": {3: 1, 2: 5, 4: 9},
    "motion": {3: 3, 1: 4, 2: 7, 0: 8}, "speed": {6: 3, 2: 8, 3: 8, 1: 10}, "free_rate": {6: 3, 2: 8, 3: 8, 1: 10}, "late": {2: 6, 3: 7}, "dies": {3: 5, 2: 7}, "sinks": {3: 5, 2: 7},
    "width": {1: 5, 3: 6, 7: 8, 6: 7, 5: 9, 0: 9, 2: 9}, "envelope": {5: 2, 4: 5, 3: 6}, "key_track": {5: 5, 4: 8}, "aux": {1: 3, 0: 4},
    "vel_shape": {1: 7, 6: 7, 0: 9, 5: 9}, "vel_drive": {6: 2}, "velocity": {6: 7}, "dly_time": {6: 4}, "level": {6: 5}, "contour": {3: 1},
}
WORTH = {"interval": 0.4, "pitch_env": 0.5, "glide": 0.5, "hit_shape": 0.6, "filt_att": 0.8, "sub_noise": 0.8, "speed": 0.7, "free_rate": 0.7, "length": 0.8, "width": 0.7}
SPACES = ("reverb", "delay", "space")
SILENT, FAINT, TIMES = 1.0, 2.0, 3.0


def strength(moves):
    return max((max(abs(tone), 1.5 * abs(level)) for _, tone, level in moves), default=0.0)


def laid_out(bank):
    best = {0: (0, ())}
    for dial in bank:
        after = {}
        for taken, (cost, order) in best.items():
            for slot in range(8):
                if taken >> slot & 1:
                    continue
                now = (cost + ROLE[dial].get(slot, FAR), order + ((slot, dial),))
                key = taken | 1 << slot
                if key not in after or now[0] < after[key][0]:
                    after[key] = now
        best = after
    return [dial for _, dial in sorted(best[255][1])]


def with_dials_that_are_felt(sound, felt):
    bank, changed = list(sound.bank), []
    while True:
        ranked = sorted((strength(felt.get(d, [])), d) for d in bank if d in felt)
        others = sorted(((strength(m) * WORTH.get(d, 1.0), d) for d, m in felt.items() if d not in bank and d in ROLE), reverse=True)
        for weak, dial in ranked:
            if dial in SPACES and weak > 0.5:
                continue
            if others and (weak < SILENT or (weak < FAINT and others[0][0] > TIMES * weak)) and others[0][0] > FAINT:
                bank[bank.index(dial)] = others[0][1]
                changed.append((dial, round(weak, 1), others[0][1], round(others[0][0], 1)))
                break
        else:
            return bank, changed


def rewritten(banks):
    path = os.path.join(os.path.dirname(places.HERE), "lesson-sounds", "sounds.txt")
    lines, name = open(path).read().split("\n"), None
    for k, line in enumerate(lines):
        if line.startswith("sound "):
            name = line[6:].strip()
        elif line.startswith("bank ") and name in banks:
            lines[k] = "bank " + " ".join(banks[name])
    open(path, "w").write("\n".join(lines))
    header = os.path.join(os.path.dirname(places.HEADER), "catalog_sounds.h")
    text = open(header).read()
    for name, bank in banks.items():
        text = re.sub(r'(\{"[^"]+", "%s", .*Bank\{)[^}]*(\}\})' % re.escape(name), lambda m: m.group(1) + ", ".join(lesson.CODE_OF[d] for d in bank) + m.group(2), text)
    open(header, "w").write(text)


def main():
    felt = json.load(open(sys.argv[1]))
    banks = {}
    for s in places.every_sound()[CANONICAL:]:
        bank, changed = with_dials_that_are_felt(s, felt[s.name])
        banks[s.name] = laid_out(bank)
        for was, weak, now, strong in changed:
            print("%-10s %-9s %4.1f -> %-9s %4.1f" % (s.name, was, weak, now, strong))
    if "--write" in sys.argv:
        rewritten(banks)
    print("cutoff on knob 5 in %d of %d" % (sum(b[4] == "cutoff" for b in banks.values()), len(banks)))
    for name in list(banks)[:: 12]:
        print("%-10s" % name, " ".join("%-9s" % d for d in banks[name]))


if __name__ == "__main__":
    main()

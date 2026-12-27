#!/usr/bin/env python3
import argparse
import math
import os
import re
import sys

import build
import lesson
import listen

WANTED_DB = -16.0
LEVEL_SLACK_DB = 1.5
HIGHEST_PEAK_DB = -1.0
PEAK_ROOM_DB = 0.4
SILENT_DB = -60.0
MOST_DC_DB = -50.0
MOST_CLICK_DB = 8.0
LEAST_STRENGTH_TONE_DB = 1.0
MEASURED = os.path.join(lesson.HERE, "measured.tsv")
SHOWN = ("level", "peak", "attack_ms", "drop_ms", "tail_s", "bright_start", "bright_early", "bright_late", "bright_end", "bright_move", "ring_hz",
         "ring_move", "ring_share", "tone_start", "tone_200ms", "tone_late", "tone_move", "off_harmonic", "noisy", "ground_db", "low_db",
         "level_move", "level_hz", "step_hz", "soft_ground_db", "hard_ground_db", "strength_tone", "dc")


def measured(sounds, phrases):
    asked = [(s.placed, listen.clips_of(s, phrases[s.plays]), phrases[s.plays].tempo) for s in sounds]
    out = []
    for at in range(0, len(asked), 32):
        clips = lesson.render(asked[at:at + 32])
        out += [listen.measure(s, phrases[s.plays], c) for s, c in zip(sounds[at:at + 32], clips)]
    return out


def prints_of(sounds):
    return [listen.print_of(c) for c in lesson.render([(s.placed, listen.PRINT_CLIPS, 140) for s in sounds])]


def nearest(old, old_prints, new, new_prints):
    floor = min((listen.far(old_prints[i], old_prints[j]), old[i].name, old[j].name) for i in range(len(old)) for j in range(i))
    found = []
    for i, sound in enumerate(new):
        others = [(listen.far(new_prints[i], p), s.name) for s, p in zip(old, old_prints)]
        others += [(listen.far(new_prints[i], new_prints[j]), new[j].name) for j in range(len(new)) if j != i]
        found.append(min(others))
    return floor, found


def faults_of(sound, r):
    faults = []
    if not r["finite"]:
        faults.append("it is no longer a number")
    if r["quietest"] < SILENT_DB:
        faults.append("silent at one of its keys: %.0f dBFS" % r["quietest"])
    if abs(r["level"] - WANTED_DB) > LEVEL_SLACK_DB:
        faults.append("its phrase stands at %.1f dBFS" % r["level"])
    if r["peak"] > HIGHEST_PEAK_DB:
        faults.append("peak %.1f dBFS" % r["peak"])
    if r["dc"] > MOST_DC_DB:
        faults.append("DC %.0f dB" % r["dc"])
    if r["click"] > MOST_CLICK_DB:
        faults.append("a click %.0f dB over its surroundings when a key is let go" % r["click"])
    if r["tail_s"] > listen.LONGEST_TAIL:
        faults.append("a tail of %.1f s" % r["tail_s"])
    if r["strength_tone"] < LEAST_STRENGTH_TONE_DB:
        faults.append("soft and hard sound alike: %.2f dB" % r["strength_tone"])
    for name, low, high, why in sound.wants:
        if not low <= r[name] <= high:
            faults.append("%s is %.3g, wanted %g to %g (%s)" % (name, r[name], low, high, why))
    return faults


def level_all(sounds, phrases):
    for _ in range(4):
        results = measured(sounds, phrases)
        off = 0
        for s, r in zip(sounds, results):
            miss = min(WANTED_DB - r["level"], HIGHEST_PEAK_DB - PEAK_ROOM_DB - r["peak"])
            if abs(miss) < 0.15:
                continue
            place = dict(s.placed)["level"]
            db = max(-60.0, min(5.8, 60.0 * math.log10(place / 0.8) + miss))
            s.placed = [(d, lesson.place("level", "%.1fdb" % db) if d == "level" else v) for d, v in s.placed]
            s.said["level"] = "%.1fdb" % db
            off += 1
        if not off:
            break
    text = open(lesson.TEXT).read()
    for s in sounds:
        start = text.index("\nsound %s\n" % s.name) + 1
        end = text.find("\n\n", start)
        end = len(text) if end < 0 else end
        block = text[start:end].rstrip("\n")
        lines = [re.sub(r"(^| )level \S+", "", line) if line.split()[0] not in build.WORDS else line for line in block.split("\n")]
        lines = [line.strip() for line in lines if line.strip()]
        if "level" in s.said:
            lines.append("level " + s.said["level"])
        text = text[:start] + "\n".join(lines) + ("\n" if end == len(text) else "") + text[end:]
    open(lesson.TEXT, "w").write(text)


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument("names", nargs="*")
    ask.add_argument("--level", action="store_true")
    ask.add_argument("--write", action="store_true")
    ask = ask.parse_args()
    sounds, phrases = lesson.read()
    chosen = [s for s in sounds if not ask.names or s.name in ask.names or s.family in ask.names]
    old = lesson.old_sounds()
    faults = build.faults(sounds, phrases, old)
    if faults:
        print("\n".join(faults))
        return 1
    if ask.level:
        level_all(chosen, phrases)
        print("levels set for %d sounds" % len(chosen))
        return 0
    results = measured(chosen, phrases)
    old_prints, prints = prints_of(old), prints_of(sounds)
    floor, near = nearest(old, old_prints, sounds, prints)
    near = dict(zip([s.name for s in sounds], near))
    bad = 0
    rows = ["\t".join(("family", "name", "phrase", "target", "found", "nearest", "distance") + SHOWN + ("partials",))]
    for s, r in zip(chosen, results):
        distance, other = near[s.name]
        here = faults_of(s, r)
        if distance < floor[0]:
            here.append("%.2f dB from %s, the floor is %.2f" % (distance, other, floor[0]))
        bad += bool(here)
        for fault in here:
            print("FAIL %-10s %s" % (s.name, fault))
        target = "; ".join("%s %g to %g: %s" % w for w in s.wants)
        found = "; ".join("%s %.3g" % (w[0], r[w[0]]) for w in s.wants)
        rows.append("\t".join([s.family, s.name, s.plays, target, found, other, "%.2f" % distance] + ["%.4g" % r[k] for k in SHOWN] + [r["partials"]]))
    if not build.fresh(sounds, phrases):
        print("FAIL src/dsp/lesson_sounds.h is not what sounds.txt says; run tools/lesson-sounds/build.py")
        bad += 1
    if ask.write and not ask.names:
        open(MEASURED, "w").write("\n".join(rows) + "\n")
    close = min((near[s.name][0], s.name, near[s.name][1]) for s in chosen)
    print("%d sounds in %d families, %d with faults" % (len(chosen), len({s.family for s in chosen}), bad))
    print("nearest pair %s and %s at %.2f dB; the 91 before them come as near as %.2f dB (%s and %s)" % (close[1], close[2], close[0], *floor))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

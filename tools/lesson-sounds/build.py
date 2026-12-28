#!/usr/bin/env python3
import argparse
import os
import sys

import lesson

HEADER = os.path.join(lesson.ROOT, "src/dsp/lesson_sounds.h")
WORDS = ("sound", "job", "plays", "keys", "bank", "want", "clicks")
LONGEST_NAME, LONGEST_FAMILY = 10, 8
FAMILY_SIZE = (4, 12)


def faults(sounds, phrases, old):
    found = []
    names = [s.name for s in old] + [s.name for s in sounds]
    families = []
    for s in sounds:
        if len(s.name) > LONGEST_NAME or not s.name:
            found.append("%s is longer than %d letters" % (s.name, LONGEST_NAME))
        if names.count(s.name) > 1:
            found.append(s.name + " is named twice")
        if len(s.family) > LONGEST_FAMILY or s.family in {o.family for o in old}:
            found.append("family %s is too long or taken" % s.family)
        if not families or families[-1] != s.family:
            if s.family in families:
                found.append("family %s does not stand together" % s.family)
            families.append(s.family)
        if len(s.bank) != 8 or len(set(s.bank)) != 8 or any(b not in lesson.CODE_OF for b in s.bank):
            found.append(s.name + " needs a bank of eight different dials")
        if s.bank[:2] == ["engine", "harmonic"]:
            found.append(s.name + " needs a bank of its own")
        if s.plays not in phrases:
            found.append("%s plays no phrase: %s" % (s.name, s.plays))
        if not s.job:
            found.append(s.name + " has no job")
        if not s.wants:
            found.append(s.name + " has no target")
        if len(s.placed) > lesson.MOST_PLACED:
            found.append(s.name + " places too many dials")
        if not 0 <= s.keys[0] < s.keys[1] <= 127:
            found.append(s.name + " has no play range")
    for f in families:
        size = sum(s.family == f for s in sounds)
        if not FAMILY_SIZE[0] <= size <= FAMILY_SIZE[1]:
            found.append("family %s holds %d sounds" % (f, size))
    return found


def together(phrase):
    return max(sum(at <= start < at + length for at, length, _, _ in phrase.notes) if chord > 1 else 1
               for start, chord in ((n[0], sum(m[0] == n[0] for m in phrase.notes)) for n in phrase.notes))


def text_of(sounds, phrases):
    rows = []
    for s in sounds:
        placed = ", ".join("{%s, %.6ff}" % (lesson.CODE_OF[d], v) for d, v in s.placed)
        bank = ", ".join(lesson.CODE_OF[b] for b in s.bank)
        rows.append('    {"%s", "%s", {%s}, %d, Bank{%s}},' % (s.family, s.name, placed, len(s.placed), bank))
    ranges = ["    {%d, %d, %d}," % (*s.keys, together(phrases[s.plays])) for s in sounds]
    return """#ifndef ALOOP_LESSON_SOUNDS_H
#define ALOOP_LESSON_SOUNDS_H

#include "synth_patch.h"

namespace aloop {
namespace synthpatch {

inline constexpr Sound kLessonSounds[] = {
%s
};

struct Played { int low, high, together; };
inline constexpr Played kLessonPlayed[] = {
%s
};

}
}

#endif
""" % ("\n".join(rows), "\n".join(ranges))


def fresh(sounds, phrases):
    return os.path.exists(HEADER) and open(HEADER).read() == text_of(sounds, phrases)


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument("--check", action="store_true")
    ask.add_argument("--bench", metavar="FILE")
    ask = ask.parse_args()
    sounds, phrases = lesson.read()
    wrong = faults(sounds, phrases, lesson.old_sounds())
    if wrong:
        print("\n".join(wrong))
        return 1
    if ask.bench:
        with open(ask.bench, "w") as out:
            for p in phrases.values():
                out.write("figure %s\n" % p.name + "".join("note %g %g %d %d\n" % n for n in p.notes) + "\n")
            for s in sounds:
                name = s.name.replace(" ", "_")
                out.write("patch %s\n" % name + "".join("%s %.6f\n" % p for p in s.placed) + "\n")
                out.write("tempo %g\nplay %s %s %s\n\n" % (phrases[s.plays].tempo, name, s.plays, name))
        return 0
    if ask.check:
        return 0 if fresh(sounds, phrases) else 1
    open(HEADER, "w").write(text_of(sounds, phrases))
    print("%d sounds in %d families" % (len(sounds), len({s.family for s in sounds})))
    return 0


if __name__ == "__main__":
    sys.exit(main())

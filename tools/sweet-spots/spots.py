#!/usr/bin/env python3
import os
import sys

import places

TABLE = os.path.join(places.HERE, "spots.tsv")
HEADER = os.path.join(os.path.dirname(places.HEADER), "sweet_spots.h")
SHAPES = ("PLAIN", "BRIGHT", "SOFT", "WILD")
AS_IT_CAME = 255
WIDEST = (0, 255)


def read():
    sounds = places.every_sound()
    rows = {}
    for number, line in enumerate(open(TABLE), 1):
        words = line.rstrip("\n").split("\t")
        if len(words) != 1 + len(SHAPES):
            raise SystemExit("spots.tsv:%d: %d columns" % (number, len(words)))
        sweet = []
        for word in words[1].split():
            dial, span = word.split("=")
            low, high = (int(v) for v in span.split(".."))
            sweet.append((dial, low, high))
        shapes = [[int(v) for v in word.split()] for word in words[2:]]
        rows[words[0]] = sweet, shapes
    for s in sounds:
        if s.name not in rows or [d for d, _, _ in rows[s.name][0]] != list(s.bank) or any(len(shape) != 9 for shape in rows[s.name][1]):
            raise SystemExit("spots.tsv does not know %s as it is: run tools/sweet-spots/measure.py and shapes.py for it" % s.name)
    return sounds, rows


def write(rows):
    with open(TABLE, "w") as f:
        for name, (sweet, shapes) in rows.items():
            f.write("\t".join([name, " ".join("%s=%d..%d" % one for one in sweet)] + [" ".join(str(v) for v in shape) for shape in shapes]) + "\n")


def header(sounds, rows):
    def braced(values):
        return "{ " + ", ".join(str(v) for v in values) + " }"
    sweet = ",\n".join("    { %s, %s }" % (braced(low for _, low, _ in rows[s.name][0]), braced(high for _, _, high in rows[s.name][0])) for s in sounds)
    shapes = ",\n".join("    { { %s } }" % ", ".join("{ %s, %d }" % (braced(shape[:8]), shape[8]) for shape in rows[s.name][1]) for s in sounds)
    return """#pragma once

#include <cstdint>

namespace aloop {

inline constexpr int kSoundShapes = %d;
inline constexpr const char* kSoundShapeNames[kSoundShapes] = { %s };

struct SweetSpots { uint8_t low[8]; uint8_t high[8]; };
struct ShapePlaces {
    static constexpr uint8_t kAsItCame = 255;
    static constexpr float place(uint8_t stored) { return stored == kAsItCame ? -1.0f : (float)stored / (float)(kAsItCame - 1); }
    uint8_t dial[8];
    uint8_t level;
};
struct ShapesOfASound { ShapePlaces shape[kSoundShapes - 1]; };

inline constexpr SweetSpots kSweetSpots[%d] = {
%s
};

inline constexpr ShapesOfASound kShapesOfSounds[%d] = {
%s
};

}
""" % (len(SHAPES), ", ".join('"%s"' % s for s in SHAPES), len(sounds), sweet, len(sounds), shapes)


def main():
    text = header(*read())
    if "--write" in sys.argv:
        open(HEADER, "w").write(text)
    elif open(HEADER).read() != text:
        print("sweet_spots.h is not what spots.tsv says: run tools/sweet-spots/spots.py --write")
        return 1
    print("sweet ranges and %d shapes of %d sounds" % (len(SHAPES), len(read()[0])))
    return 0


if __name__ == "__main__":
    sys.exit(main())

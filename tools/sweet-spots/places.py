import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "lesson-sounds"))
import lesson

SHELVES, FAMILIES, ROWS, COLUMNS = 4, 4, 4, 4
IN_A_FAMILY = ROWS * COLUMNS
TEXT = os.path.join(HERE, "places.txt")


class Place:
    def __init__(self, shelf, family, at, sound, index):
        self.shelf, self.family, self.at, self.sound, self.index = shelf, family, at, sound, index
        self.row = at // COLUMNS


def every_sound():
    return lesson.old_sounds() + lesson.read()[0]


def read(sounds=None):
    sounds = sounds or every_sound()
    index_of = {s.name: k for k, s in enumerate(sounds)}
    if len(index_of) != len(sounds):
        raise lesson.Wrong("two sounds share a name")
    shelves, families, places = [], [], []
    for number, line in enumerate(open(TEXT), 1):
        words = line.split()
        if not words:
            continue
        if words[0] == "shelf":
            shelves.append(words[1])
        elif words[0] == "family":
            families.append(words[1])
            if len(words) > 2:
                first = int(words[3]) - 1
                places += [Place(len(shelves) - 1, len(families) - 1, k, sounds[first + k], first + k) for k in range(IN_A_FAMILY)]
        else:
            for name in (n.strip() for n in line.split(",")):
                if name not in index_of:
                    raise lesson.Wrong("places.txt:%d: no sound %s" % (number, name))
                at = sum(p.family == len(families) - 1 for p in places)
                places.append(Place(len(shelves) - 1, len(families) - 1, at, sounds[index_of[name]], index_of[name]))
    if len(shelves) != SHELVES or len(families) != SHELVES * FAMILIES or len(places) != len(families) * IN_A_FAMILY:
        raise lesson.Wrong("%d shelves, %d families, %d places" % (len(shelves), len(families), len(places)))
    for k, p in enumerate(places):
        if (p.family, p.at) != divmod(k, IN_A_FAMILY):
            raise lesson.Wrong("family %s does not hold %d sounds" % (families[p.family], IN_A_FAMILY))
    missing = set(range(len(sounds))) - {p.index for p in places}
    if missing or len({p.index for p in places}) != len(places):
        raise lesson.Wrong("without a place or twice: " + ", ".join(sounds[k].name for k in missing))
    return shelves, families, places


HEADER = os.path.join(os.path.dirname(os.path.dirname(HERE)), "src", "dsp", "sound_places.h")


def written(shelves, families, places):
    rows = [places[k:k + IN_A_FAMILY] for k in range(0, len(places), IN_A_FAMILY)]
    numbers = ",\n".join("    " + ", ".join(str(p.index) for p in row) for row in rows)
    return """#pragma once

#include <array>
#include <cstdint>

namespace aloop {

inline constexpr int kSoundShelves = %d;
inline constexpr int kFamiliesOnAShelf = %d;
inline constexpr int kSoundFamilies = kSoundShelves * kFamiliesOnAShelf;
inline constexpr int kSoundPlaces = %d;
inline constexpr int kSoundPlacesInAFamily = kSoundPlaces / kSoundFamilies;
inline constexpr const char* kSoundShelfNames[kSoundShelves] = { %s };
inline constexpr const char* kSoundFamilyNames[kSoundFamilies] = { %s };
inline constexpr uint8_t kSoundAtPlace[kSoundPlaces] = {
%s
};

inline constexpr std::array<uint8_t, kSoundPlaces> kPlaceOfSound = [] {
    std::array<uint8_t, kSoundPlaces> places{};
    for (int p = 0; p < kSoundPlaces; p++) places[kSoundAtPlace[p]] = (uint8_t)p;
    return places;
}();

constexpr bool everySoundHasItsPlace() {
    for (int p = 0; p < kSoundPlaces; p++) if (kPlaceOfSound[kSoundAtPlace[p]] != p) return false;
    return true;
}
static_assert(everySoundHasItsPlace(), "two places hold one sound: run tools/sweet-spots/places.py --write");

}
""" % (SHELVES, FAMILIES, len(places), ", ".join('"%s"' % s for s in shelves), ", ".join('"%s"' % f for f in families), numbers)


def main():
    text = written(*read())
    if "--write" in sys.argv:
        open(HEADER, "w").write(text)
    elif open(HEADER).read() != text:
        print("sound_places.h is not what places.txt says: run tools/sweet-spots/places.py --write")
        return 1
    print("256 places, every sound once")
    return 0


if __name__ == "__main__":
    sys.exit(main())

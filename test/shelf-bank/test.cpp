#include "control/sound_shelf.h"
#include "dsp/synth_patch.h"
#include "storage/performance_files.h"

#include <cstdio>
#include <set>
#include <string>

using namespace aloop;

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "web/shelf.json";
    std::string text;
    JsonValue shelf;
    if (!readTextFile(path, text) || !JsonValue::parse(text, shelf)) return 1;
    std::set<int> passed;
    soundShelf().clear();
    bool ok = synthpatch::Patch::soundCount() == kShelfFamilies * kSoundsInAFamily;
    for (const JsonValue& sound : shelf["sounds"].items) {
        const int number = (int)sound["number"].number();
        const int index = number - kFirstSoundNumber;
        const ShelfPlace p = soundOfNumber(number);
        passed.insert(number);
        ok = ok && offerCanonicalSound(number) && p.there() && soundShelf().synthSound(p) == index;
        ok = ok && synthpatch::Patch::baseOf(index).sound == index;
    }
    int count = 0;
    const synthpatch::Sound* all = synthpatch::sounds(count);
    ok = ok && count == kShelfFamilies * kSoundsInAFamily;
    ok = ok && std::string(all[synthpatch::Patch::kStartSound].name).rfind("EMPTY", 0) != 0;
    for (int number = kFirstSoundNumber; number < kFirstSoundNumber + kShelfFamilies * kSoundsInAFamily; number++) {
        const ShelfPlace p = soundOfNumber(number);
        const int sound = soundShelf().synthSound(p);
        const bool offered = passed.count(number) != 0;
        ok = ok && (offered ? sound == number - kFirstSoundNumber : sound < 0);
        if (offered) ok = ok && std::string(all[sound].name).rfind("EMPTY", 0) != 0;
        else ok = ok && std::string(all[number - kFirstSoundNumber].name).rfind("EMPTY", 0) == 0;
    }
    std::printf("shelf-bank: %zu canonical offers, %s\n", passed.size(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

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
    std::set<int> kits;
    soundShelf().clear();
    bool ok = synthpatch::Patch::soundCount() == synthpatch::kCanonicalSoundCount + synthpatch::kCatalogSoundCount + synthpatch::kLessonSoundCount
           && synthpatch::kCanonicalSoundCount == kShelfFamilies * kSoundsInAFamily;
    for (const JsonValue& sound : shelf["sounds"].items) {
        const int number = (int)sound["number"].number();
        const int index = number - kFirstSoundNumber;
        const ShelfPlace p = soundOfNumber(number);
        passed.insert(number);
        ok = ok && offerCanonicalSound(number) && p.there() && soundShelf().synthSound(p) == index;
        ok = ok && synthpatch::Patch::baseOf(index).sound == index;
    }
    for (const JsonValue& kit : shelf["kits"].items) {
        const int number = (int)kit["number"].number();
        const ShelfPlace p = kitOfNumber(number);
        kits.insert(number);
        offerShelfKit(number);
        ok = ok && p.there() && soundShelf().hasKit(p);
    }
    for (int number = kFirstKitNumber; number < kFirstKitNumber + kShelfFamilies * kKitsInAFamily; number++)
        ok = ok && soundShelf().hasKit(kitOfNumber(number)) == (kits.count(number) != 0);
    int count = 0;
    const synthpatch::Sound* all = synthpatch::sounds(count);
    ok = ok && count == synthpatch::kCanonicalSoundCount + synthpatch::kCatalogSoundCount + synthpatch::kLessonSoundCount;
    ok = ok && synthpatch::kCatalogSoundCount > 0;
    ok = ok && std::string(all[synthpatch::Patch::kStartSound].name).rfind("EMPTY", 0) != 0;
    for (int number = kFirstSoundNumber; number < kFirstSoundNumber + kShelfFamilies * kSoundsInAFamily; number++) {
        const ShelfPlace p = soundOfNumber(number);
        const int sound = soundShelf().synthSound(p);
        const bool offered = passed.count(number) != 0;
        ok = ok && (offered ? sound == number - kFirstSoundNumber : sound < 0);
        if (offered) ok = ok && std::string(all[sound].name).rfind("EMPTY", 0) != 0;
        else ok = ok && std::string(all[number - kFirstSoundNumber].name).rfind("EMPTY", 0) == 0;
    }
    offerTheOtherShelves();
    std::set<int> others;
    for (int at = kNumberedSounds; at < kSoundPlaces; at++) {
        const ShelfPlace p{ at / kSoundsInAFamily, at % kSoundsInAFamily };
        const int sound = soundShelf().synthSound(p);
        others.insert(sound);
        ok = ok && sound >= synthpatch::kCanonicalSoundCount && sound < count && soundNumberOf(p) == kNothingChosen && soundShelf().placeOfSynthSound(sound).family == p.family;
    }
    for (int at = 0; at < kNumberedSounds; at++) ok = ok && kSoundAtPlace[at] == at;
    ok = ok && others.size() == (size_t)(count - synthpatch::kCanonicalSoundCount);
    std::printf("shelf-bank: %zu sound offers, %zu kit offers, %s\n", passed.size(), kits.size(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

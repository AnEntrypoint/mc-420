#include "../automation/desk.h"

#include <set>

namespace {
constexpr int kLive = kApcLiveLedNote;
constexpr int kDrum = 66;
using Light = ApcGrid::ShelfLight;

constexpr int padOf(int kind, int place) { return (kApcRows - 1 - kind) * kApcCols + 2 + place; }

struct Player : Desk {
    SurgeSynth synth;
    uint32_t kitsSeen = 0;

    Player() {
        soundShelf().clear();
        grid->attachSynth(&synth);
    }
    int sound() const { return synth.patchState().sound; }
    int askedKit() {
        ShelfPlace kit;
        return soundShelf().takeAskedKit(kitsSeen, kit) ? kitNumberOf(kit) : -1;
    }
    void forgetAsked() { askedKit(); }
};

struct StockedPlayer : Player {
    StockedPlayer() {
        for (int k = 0; k < 16; k++) {
            soundShelf().offerSound({ 0, k }, k);
            if (k != 7) soundShelf().offerSound({ 1, k }, 16 + k);
        }
        for (int k = 0; k < 3; k++) soundShelf().offerKit({ 2, k });
        soundShelf().offerKit({ 3, 0 });
        forgetAsked();
    }
};

void anEmptyShelfChangesNothing() {
    Player d;
    d.record(0, 2000);
    d.down(kLive);
    d.wait(20);
    check(d.grid->shelfLight(padOf(0, 0)) == Light::NotOfTheShelf && !d.grid->shelfInHand(), "without sounds LIVE held leaves the pads their lights");
    d.tap(kApcLooperNote(0));
    d.up(kLive);
    check(!d.grid->looperPlaying(0), "and their job");
}

void aPadChoosesASound() {
    StockedPlayer d;
    d.record(0, 2000);
    const int before = d.sound();
    const bool live = d.grid->liveEngaged();
    d.down(kLive);
    check(d.grid->shelfFamily() == 0 && d.grid->shelfLight(39) == Light::Chosen && d.grid->shelfLight(31) == Light::There && d.grid->shelfLight(kApcLooperNote(0)) == Light::Chosen && d.grid->shelfLight(kApcLooperNote(1)) == Light::There, "LIVE held: a family is lit, and a shelf in the lowest row");
    d.tap(31);
    check(d.sound() == before && d.grid->shelfFamily() == 1, "a family pad only looks");
    check(d.grid->shelfLight(padOf(1, 3)) == Light::Dark && d.grid->shelfLight(padOf(1, 2)) == Light::There, "a place without a sound is dark");
    d.tap(padOf(1, 3));
    check(d.sound() == before, "and does nothing");
    d.tap(padOf(2, 1));
    check(d.sound() == 16 + 9 && d.grid->shelfLight(padOf(2, 1)) == Light::Chosen && soundNumberOf(d.grid->chosenSound()) == 25 + 16 + 9, "third row, second pad: the family's second stab, by its number");
    check(d.grid->synthEngaged(), "the synth switches itself on");
    d.up(kLive);
    check(d.grid->liveEngaged() == live && d.grid->looperPlaying(0) && d.loops() == 1u, "LIVE stays as it was, the loops too");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.sound() == before && d.loops() == 1u, "SHIFT + PLAY brings the sound before back");
}

void theLowestRowChoosesAShelf() {
    Player d;
    for (int number = kFirstSoundNumber; number < kFirstSoundNumber + kNumberedSounds; number++) offerCanonicalSound(number);
    offerTheOtherShelves();
    d.record(0, 2000);
    const int before = d.sound();
    d.down(kLive);
    d.tap(kApcLooperNote(2));
    check(d.sound() == before && d.grid->looperPlaying(0) && d.grid->shelfFamily() == 8, "a shelf pad only looks, and opens on its first family");
    d.tap(23);
    check(d.grid->shelfFamily() == 10 && std::string(kSoundFamilyNames[10]) == "LOFI", "the right column chooses among the shelf's own four families");
    d.tap(padOf(2, 1));
    check(d.sound() == kSoundAtPlace[10 * 16 + 9] && std::string(d.synth.familyName()) == "LOFI" && d.grid->shelfLight(padOf(2, 1)) == Light::Chosen, "a pad plays the sound of that place");
    d.tap(kApcLooperNote(0));
    check(d.grid->shelfFamily() == 0 && d.grid->shelfLight(padOf(2, 1)) == Light::There, "another shelf shows its own sounds, none of them chosen");
    d.tap(kApcLooperNote(2));
    check(d.grid->shelfFamily() == 10, "a shelf opens where it was left");
    d.up(kLive);
    std::set<int> reached;
    for (int shelf = 0; shelf < kSoundShelves; shelf++)
        for (int family = 0; family < kShelfFamilies; family++)
            for (int place = 0; place < kSoundsInAFamily; place++) {
                d.down(kLive);
                d.tap(kApcLooperNote(shelf));
                d.tap(kApcBeatPadNotes[kShelfFamilies - 1 - family]);
                d.tap(padOf(place / 4, place % 4));
                d.up(kLive);
                reached.insert(d.sound());
            }
    check((int)reached.size() == SurgeSynth::soundCount(), "every sound of the synth is on a pad");
}

void theLitSoundHasFourShapes() {
    StockedPlayer d;
    d.down(kLive);
    d.tap(padOf(1, 1));
    check(d.grid->soundShape() == 0 && d.sound() == 5, "a sound opens plain");
    d.tap(padOf(1, 1));
    check(d.grid->soundShape() == 1 && d.sound() == 5 && std::string(d.grid->soundShapeName()) == "BRIGHT" && d.grid->shapeOnThePad(padOf(1, 1)) == 1, "its lit pad pressed again gives the same sound in its next shape");
    const synthpatch::State bright = d.synth.patchState();
    d.tap(padOf(1, 1));
    d.tap(padOf(1, 1));
    check(d.grid->soundShape() == 3, "and the next");
    d.up(kLive);
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.grid->soundShape() < 3 && d.sound() == 5, "SHIFT + PLAY takes a shape back");
    d.synth.recallPatch(bright);
    d.down(kLive);
    d.tap(padOf(1, 2));
    check(d.grid->soundShape() == 0 && d.sound() == 6, "another sound opens plain again");
    d.up(kLive);
}

void aPadKeepsWhatItWasPressedAs() {
    StockedPlayer d;
    d.record(12, 2000);
    const int pad = kApcLooperNote(12);
    d.down(kLive);
    d.down(pad);
    d.up(kLive);
    d.wait(3000);
    check(d.loops() == 1u << 12 && d.grid->looperPlaying(12), "LIVE let go before the pad: the pad does not mute and does not erase, however long it is held");
    d.up(pad);
    check(d.grid->looperPlaying(12), "nor when it is let go");
    d.tap(pad);
    check(!d.grid->looperPlaying(12), "the next press is the loop's again");
    d.tap(pad);
    d.down(pad);
    d.down(kLive);
    d.up(pad);
    d.up(kLive);
    check(!d.grid->looperPlaying(12), "a pad pressed before LIVE keeps its own job");
}

void theFamilyChangesUnderAHeldPad() {
    StockedPlayer d;
    d.down(kLive);
    d.down(padOf(0, 0));
    const int first = d.sound();
    d.tap(31);
    check(d.sound() == first && first == 0, "a pad held while the family changes keeps its sound");
    d.up(padOf(0, 0));
    check(d.sound() == first, "also when it is let go");
    d.tap(padOf(0, 0));
    check(d.sound() == 16, "pressed again it is the other family's");
    d.up(kLive);
}

void theFirstMomentCounts() {
    StockedPlayer d;
    const bool live = d.grid->liveEngaged();
    d.down(kLive);
    d.down(padOf(0, 1));
    d.up(padOf(0, 1));
    d.up(kLive);
    check(d.sound() == 1 && d.grid->liveEngaged() == live && d.loops() == 0u, "both pressed within a moment: the sound, no take, no switch");
}

void choosingWhileATakeRuns() {
    StockedPlayer d;
    d.down(kApcLooperNote(5));
    d.up(kApcLooperNote(5));
    d.wait(500);
    check(d.grid->looperRecording(5), "a take runs");
    d.down(kLive);
    d.tap(padOf(3, 1));
    d.tap(23);
    d.up(kLive);
    d.down(kDrum);
    d.tap(padOf(0, 0));
    d.up(kDrum);
    check(d.grid->looperRecording(5) && d.sound() == 13, "a sound and a kit change, the take runs on");
    d.wait(1300);
    d.tap(kApcLooperNote(5));
    d.wait(200);
    check(d.grid->looperPlaying(5), "and ends with its own pad");
}

void drumChoosesAKit() {
    StockedPlayer d;
    d.down(kDrum);
    d.tap(23);
    check(d.grid->kitFamily() == 2 && d.grid->shelfLight(padOf(0, 0)) == Light::There && d.grid->shelfLight(padOf(0, 3)) == Light::Dark && d.grid->shelfLight(padOf(1, 0)) == Light::Dark, "DRUM held: the family's kits are in the top row");
    check(d.askedKit() == -1, "the family pad only looks");
    d.tap(padOf(0, 2));
    check(d.askedKit() == 17 && d.loops() == 0u, "the third kit of ROOTS is asked for by its number");
    soundShelf().kitPlays({ 2, 2 });
    check(d.grid->shelfLight(padOf(0, 2)) == Light::Chosen, "and lit once it plays");
    d.tap(padOf(1, 1));
    check(d.askedKit() == -1, "the rows below do nothing");
    d.up(kDrum);
}

void theKeyboardChoosesByNumber() {
    StockedPlayer d;
    d.grid->followTheMap(true);
    const auto cc = [&](int number, int value) { dispatchGridMessage(*d.grid, MidiMsg{ kControlChange, kMapSynthChannel, (uint8_t)number, (uint8_t)value }, d.ms(), d.ps, nullptr, nullptr, nullptr); };
    cc(kSoundNumberCc, 25 + 16 + 4);
    check(d.sound() == 20, "a sound by its number");
    cc(kSoundNumberCc, 25 + 40);
    cc(kSoundNumberCc, 3);
    cc(kSoundNumberCc, 127);
    check(d.sound() == 20, "a number that is not there does nothing");
    cc(kKitNumberCc, 19);
    check(d.askedKit() == 19, "a kit by its number");
    cc(kKitNumberCc, 22);
    check(d.askedKit() == -1, "one that is not there is not asked for");
    d.grid->followTheMap(false);
}

void everyNumberHasOnePlace() {
    std::set<int> sounds, kits;
    for (int f = 0; f < kShelfFamilies; f++) {
        for (int p = 0; p < kSoundsInAFamily; p++) {
            const int n = soundNumberOf({ f, p });
            check(soundOfNumber(n).family == f && soundOfNumber(n).place == p, "sound " + std::to_string(n) + " and back");
            sounds.insert(n);
        }
        for (int p = 0; p < kKitsInAFamily; p++) kits.insert(kitNumberOf({ f, p }));
    }
    check(sounds.size() == 64 && *sounds.begin() == 25 && *sounds.rbegin() == 88 && kits.size() == 16 && *kits.begin() == 7 && *kits.rbegin() == 22, "64 sounds from 25 to 88, 16 kits from 7 to 22");
}

void liveKeepsItsDials() {
    StockedPlayer d;
    d.down(kLive);
    d.tap(padOf(0, 3));
    const HoldRow* const row = d.grid->heldRow();
    check(row && row->held == Hold::Live, "after a sound is chosen the dials are still LIVE's");
    d.up(kLive);}
}

void aCuratedIndexOpensOnlyItsPlace() {
    Player d;
    check(!offerShelfSound(kFirstSoundNumber, kNothingChosen) && !soundShelf().hasSounds(), "a canonical number without an explicit synth index leaves LIVE dark");
    check(offerShelfSound(kFirstSoundNumber + 1, 1) && !offerShelfSound(kFirstSoundNumber + 64, 1), "one explicit index offers its place and a number outside the shelf does nothing");
    d.down(kLive);
    check(d.grid->shelfLight(padOf(0, 1)) == Light::There, "and the offered place lights on the panel");
    check(d.grid->shelfLight(padOf(0, 0)) != Light::There, "and no other place does");
    d.up(kLive);
}

int main() {
    everyNumberHasOnePlace();
    anEmptyShelfChangesNothing();
    aPadChoosesASound();
    theLowestRowChoosesAShelf();
    theLitSoundHasFourShapes();
    aPadKeepsWhatItWasPressedAs();
    theFamilyChangesUnderAHeldPad();
    theFirstMomentCounts();
    choosingWhileATakeRuns();
    drumChoosesAKit();
    theKeyboardChoosesByNumber();
    liveKeepsItsDials();
    aCuratedIndexOpensOnlyItsPlace();
    std::printf("%s\n", failures ? "sound-shelf: FAILED" : "sound-shelf: ALL PASSED");
    return failures ? 1 : 0;
}

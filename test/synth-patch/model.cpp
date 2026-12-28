#include "dsp/surge_synth.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using aloop::SurgeSynth;
namespace dial = aloop::synthpatch;

namespace {

int failures = 0;

void expect(bool holds, const std::string& what) {
    if (holds) return;
    failures++;
    printf("synth-patch: FAIL %s\n", what.c_str());
}

constexpr size_t kScreenCharacters = 10;

void everySoundFitsTheScreenAndItsRanges() {
    std::set<std::string> names;
    for (int k = 0; k < SurgeSynth::soundCount(); k++) {
        SurgeSynth s;
        s.recallSound(k);
        const std::string name = s.soundName();
        expect(!name.empty() && name.size() <= kScreenCharacters, name + " fits ten characters");
        expect(names.insert(name).second, name + " is named once");
        for (int n = 0; n < SurgeSynth::kPatchDials; n++) {
            const float v = s.patchDial(n);
            expect(v >= 0.0f && v <= 1.0f && v == s.patchDialBase(n), name + " " + SurgeSynth::patchDialName(n) + " starts at its own value");
        }
        int waves = 0;
        for (int w = dial::WaveSine; w <= dial::WaveRandom; w++) waves += s.patchDial(w) > 0.5f;
        expect(waves == 1, name + " has one wave");
    }
}

void everyValueReadsInTenCharacters() {
    SurgeSynth s;
    for (int n = 0; n < SurgeSynth::kPatchDials; n++) {
        expect(std::strlen(SurgeSynth::patchDialName(n)) <= kScreenCharacters, "a dial's name fits");
        if (!SurgeSynth::hasPatchDial(n)) continue;
        for (int step = 0; step <= 1024; step++) {
            char text[32];
            s.setPatchDial(n, (float)step / 1024.0f);
            const int length = s.patchDialText(n, text, sizeof text);
            expect(length > 0 && (size_t)length <= kScreenCharacters, std::string(SurgeSynth::patchDialName(n)) + " reads " + text);
        }
    }
}

void theOldDialsAreTheSameDials() {
    SurgeSynth s;
    const int start = dial::Patch::kStartSound;
    const dial::State starting = dial::Patch::baseOf(start);
    for (int d = 0; d < SurgeSynth::kDials; d++) {
        const int n = dial::kDialOfLayer[1][d];
        expect(s.knobDial(1, d) == n, "the second layer keeps its own dial");
        expect(std::fabs(s.dial(1, d) - dial::Patch::toLayer(n, starting.values[n])) < 1e-6f, "the second layer starts on its own explicit slot");
        s.setDial(1, d, 0.37f);
        expect(std::fabs(s.dial(1, d) - 0.37f) < 1e-6f, "a second-layer dial reads back");
        s.setPatchDial(n, 0.81f);
        expect(std::fabs(s.dial(1, d) - dial::Patch::toLayer(n, 0.81f)) < 1e-6f, "a patch dial moves the second layer behind it");
    }
    for (int d = 0; d < SurgeSynth::kDials; d++) {
        const int n = dial::bankDialAt(start, d);
        expect(s.knobDial(0, d) == n, "a plain knob follows the sound's bank");
        expect(std::fabs(s.dial(0, d) - dial::Patch::toDial(n, starting.values[n])) < 1e-6f, "the bank starts on the sound's own value");
        s.setDial(0, d, 0.37f);
        expect(std::fabs(s.dial(0, d) - 0.37f) < 1e-6f, "a banked knob reads back");
        expect(std::fabs(s.patchDial(n) - dial::Patch::fromDial(n, 0.37f)) < 1e-6f, "a banked knob turns its mapped dial");
        s.setPatchDial(n, 0.81f);
        expect(std::fabs(s.dial(0, d) - dial::Patch::toDial(n, 0.81f)) < 1e-6f, "a patch dial moves its banked knob behind it");
    }
}

void banksFollowTheSoundAndCatalogFits() {
    expect(SurgeSynth::soundCount() == dial::kCanonicalSoundCount + dial::kCatalogSoundCount + dial::kLessonSoundCount, "canonical, catalog and lesson sounds are all present");
    expect(dial::kCanonicalSoundCount == 64 && dial::kCatalogSoundCount > 0, "the canonical shelf stays whole and catalog sounds are appended");
    int count = 0;
    const dial::Sound* const all = dial::sounds(count);
    SurgeSynth s;
    int catalog = 0;
    for (int k = dial::kCanonicalSoundCount; k < count; k++) {
        const dial::Sound& sound = all[k];
        catalog++;
        expect(std::string(sound.family) != "PSY" && std::string(sound.family) != "PSYDUB" && std::string(sound.family) != "ROOTS" && std::string(sound.family) != "DEEP", std::string(sound.name) + " sits in a catalog family");
        expect(sound.bank.dial[0] != dial::kDialOfLayer[0][0] || sound.bank.dial[1] != dial::kDialOfLayer[0][1], std::string(sound.name) + " has a bank of its own");
        std::set<int> dials;
        for (int d = 0; d < dial::kLayerDials; d++) {
            const int n = sound.bank.dial[d];
            expect(n >= 0 && n < dial::kDials && dials.insert(n).second, std::string(sound.name) + " names eight distinct dials in its bank");
        }
        s.recallSound(k);
        expect(s.soundName() == std::string(sound.name), std::string(sound.name) + " is recalled");
        for (int d = 0; d < dial::kLayerDials; d++) {
            const int n = sound.bank.dial[d];
            expect(s.knobDial(0, d) == n, std::string(sound.name) + " bank knob maps to its dial");
            expect(std::fabs(s.dial(0, d) - dial::Patch::toDial(n, s.patchDialBase(n))) < 1e-6f, std::string(sound.name) + " starts on its sweetspot");
        }
        expect(s.knobDial(1, 0) == dial::kDialOfLayer[1][0] && s.knobDial(1, 7) == dial::kDialOfLayer[1][7], std::string(sound.name) + " keeps the second layer as ordinary dials");
    }
    expect(catalog == dial::kCatalogSoundCount + dial::kLessonSoundCount && dial::kCatalogSoundCount == 27, "all catalog and lesson patches are here");
    expect(std::string(all[91].name) == dial::kLessonSounds[0].name && std::string(all[90].name) == "SH101 BASS", "the lesson sounds start at 91 and move nothing before them");
    expect((int)(sizeof dial::kLessonPlayed / sizeof *dial::kLessonPlayed) == dial::kLessonSoundCount, "every lesson sound has its keys");
    const int modal = [] { for (int k = 0; k < dial::kCanonicalSoundCount; k++) { int count = 0; const dial::Sound* all = dial::sounds(count); if (std::string(all[k].name) == "OFF BEAT") return k; } return -1; }();
    s.recallSound(modal);
    const float engine = s.patchDial(dial::Engine);
    s.setDial(0, 1, 0.73f);
    expect(s.patchDial(dial::Engine) == engine && std::fabs(s.patchDial(dial::Morph) - 0.73f) < 1e-5f, "OFF BEAT's second knob changes its morph and leaves its engine");
    for (int k = dial::kCanonicalSoundCount; k < count; k++) if (std::string(all[k].name) == "MODAL PLK") {
        s.recallSound(k);
        const float before = s.patchDial(dial::Cutoff);
        s.setDial(0, 0, 0.23f);
        expect(std::fabs(s.patchDial(dial::Cutoff) - 0.23f) < 1e-5f && before != 0.23f, "MODAL PLK's first knob is its cutoff");
        break;
    }
}

void movesStayTogetherAndComeBack() {
    SurgeSynth s;
    const float filterDecay = s.patchDial(dial::FilterDecay), decay = s.patchDial(dial::Decay);
    s.setPatchDial(dial::Decay, decay - 0.2f);
    expect(std::fabs(s.patchDial(dial::FilterDecay) - (filterDecay - 0.2f)) < 1e-5f, "DECAY takes the filter's decay along");
    s.setPatchDial(dial::FilterDecay, 0.9f);
    expect(std::fabs(s.patchDial(dial::Decay) - (decay - 0.2f)) < 1e-5f, "the filter's decay moves alone");
    s.setPatchDial(dial::WaveSquare, 1.0f);
    expect(s.patchDial(dial::WaveSine) < 0.5f && s.patchDial(dial::WaveSquare) > 0.5f, "one wave replaces the other");
    s.setPatchDial(dial::WaveSquare, 0.0f);
    expect(s.patchDial(dial::WaveSine) > 0.5f, "a wave let go is a sine");
    expect(SurgeSynth::hasPatchDial(dial::ToPan) && !SurgeSynth::hasPatchDial(-1) && !SurgeSynth::hasPatchDial(SurgeSynth::kPatchDials), "every destination says so, out of range does not");
    const unsigned before = s.patchChanges();
    const dial::State kept = s.patchState();
    s.soundAsItCame();
    expect(s.patchChanges() != before, "a change is counted");
    for (int n = 0; n < SurgeSynth::kPatchDials; n++) expect(s.patchDial(n) == s.patchDialBase(n), "the sound is as it came");
    s.recallPatch(kept);
    for (int n = 0; n < SurgeSynth::kPatchDials; n++) expect(s.patchDial(n) == kept.values[n], "undo brings the moves back");
}

void steppingGoesRound() {
    SurgeSynth s;
    const std::string start = s.soundName();
    for (int k = 0; k < SurgeSynth::soundCount(); k++) s.stepSound(1);
    expect(start == s.soundName(), "stepping through every sound ends where it began");
    int count = 0;
    const dial::Sound* const all = dial::sounds(count);
    std::set<std::string> expected;
    for (int k = 0; k < count; k++) expected.insert(all[k].family);
    std::set<std::string> families;
    for (int guard = 0; guard < count && families.size() < expected.size(); guard++) {
        families.insert(s.familyName());
        s.stepFamily(1);
    }
    expect(families.size() == expected.size() && families == expected, "every family, catalog included, opens in turn");
    expect(families.size() > 4, "catalog families join the shelf families");
    s.stepFamily(-1);
    const std::string family = s.familyName(), first = s.soundName();
    s.stepSound(-1);
    expect(family != s.familyName(), "a family opens on its first sound");
    s.stepSound(1);
    expect(first == s.soundName(), "back on it");
}

}

int main() {
    everySoundFitsTheScreenAndItsRanges();
    everyValueReadsInTenCharacters();
    theOldDialsAreTheSameDials();
    banksFollowTheSoundAndCatalogFits();
    movesStayTogetherAndComeBack();
    steppingGoesRound();
    printf("synth-patch: %d sounds, %d dials, %s\n", SurgeSynth::soundCount(), SurgeSynth::kPatchDials, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

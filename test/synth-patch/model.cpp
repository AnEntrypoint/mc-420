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
    const dial::State starting = dial::Patch::baseOf(dial::Patch::kStartSound);
    for (int l = 0; l < SurgeSynth::kLayers; l++)
        for (int d = 0; d < SurgeSynth::kDials; d++) {
            const int n = dial::kDialOfLayer[l][d];
            expect(std::fabs(s.dial(l, d) - dial::Patch::toLayer(n, starting.values[n])) < 1e-6f, "the bank starts on its own explicit slot");
            s.setDial(l, d, 0.37f);
            expect(std::fabs(s.dial(l, d) - 0.37f) < 1e-6f, "an old dial reads back");
            s.setPatchDial(dial::kDialOfLayer[l][d], 0.81f);
            expect(std::fabs(s.dial(l, d) - dial::Patch::toLayer(dial::kDialOfLayer[l][d], 0.81f)) < 1e-6f, "a patch dial moves the old dial behind it");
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
    std::set<std::string> families;
    for (int k = 0; k < 4; k++) {
        families.insert(s.familyName());
        s.stepFamily(1);
    }
    expect(families.size() == 4, "four families");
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
    movesStayTogetherAndComeBack();
    steppingGoesRound();
    printf("synth-patch: %d sounds, %d dials, %s\n", SurgeSynth::soundCount(), SurgeSynth::kPatchDials, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

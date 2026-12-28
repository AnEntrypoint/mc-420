#include "control/sound_shelf.h"
#include "dsp/rt_arena.h"
#include "dsp/surge_synth.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using aloop::SurgeSynth;
namespace dial = aloop::synthpatch;

namespace {

constexpr int kBlock = 64;
constexpr float kRate = 48000.0f;
constexpr int kHeld[] = {48, 60, 67};
constexpr double kLoudestPeak = 2.0;
constexpr double kQuietestSoundDb = -32.0;
constexpr double kLoudestSoundDb = -14.0;
constexpr double kSoundsAlikeDb = 0.1;
constexpr double kAnotherColourDb = 0.5;

int failures = 0;

void expect(bool holds, const std::string& what) {
    if (holds) return;
    failures++;
    printf("synth-patch: FAIL %s\n", what.c_str());
}

struct Heard {
    double sum = 0.0;
    double peak = 0.0;
    long samples = 0;
    bool finite = true;
    double db() const { return 10.0 * std::log10(sum / (double)std::max(1L, samples) + 1e-12); }
};

std::unique_ptr<SurgeSynth> playing() {
    auto s = std::make_unique<SurgeSynth>();
    s->setRandomSeed(7570);
    s->setInlineProbe(false);
    s->keepEveryVoice();
    if (!s->init(kRate, 4)) return nullptr;
    s->setEngaged(true);
    return s;
}

dial::State plain() { return dial::Patch::stateOf({ "", "", {}, 0 }); }

Heard listen(SurgeSynth& s, int blocks) {
    float out[kBlock];
    Heard h;
    for (int b = 0; b < blocks; b++) {
        s.render(out, kBlock);
        for (float x : out) {
            h.finite = h.finite && std::isfinite(x);
            h.sum += (double)x * x;
            h.peak = std::max(h.peak, (double)std::fabs(x));
            h.samples++;
        }
    }
    return h;
}

double asItCame(bool calledUp) {
    auto s = playing();
    if (calledUp) {
        const dial::State start = s->patchState();
        s->recallPatch(plain());
        s->recallPatch(start);
    }
    for (int note : kHeld) s->noteOn(note, 100);
    listen(*s, 700);
    for (int note : kHeld) s->noteOff(note);
    listen(*s, 6000);
    s->noteOn(kHeld[0], 100);
    return listen(*s, 750).db();
}

void everyDialTurnsUnderHeldNotes() {
    const double came = asItCame(false), called = asItCame(true);
    expect(std::fabs(called - came) < kSoundsAlikeDb, "the synth switches on with the sound it names: " + std::to_string(came) + " against " + std::to_string(called) + " dB when that sound is called up");
    for (int n = 0; n < SurgeSynth::kPatchDials; n++) {
        if (!SurgeSynth::hasPatchDial(n)) continue;
        auto s = playing();
        if (dial::isSwitch(n) || n == dial::MotionSpeed) s->setPatchDial(dial::Motion, 0.7f);
        if (n == dial::DelayTime) s->setPatchDial(dial::Delay, 0.5f);
        for (int note : kHeld) s->noteOn(note, 100);
        listen(*s, 100);
        const uint64_t before = aloop::rtarena::fallbacks();
        const std::string name = SurgeSynth::patchDialName(n);
        for (float v : {0.0f, 0.5f, 1.0f, 0.25f, 0.75f}) {
            s->setPatchDial(n, v);
            const Heard h = listen(*s, 40);
            expect(h.finite && h.peak < kLoudestPeak, name + " stays a sound at " + std::to_string(v) + ", peak " + std::to_string(h.peak));
        }
        expect(aloop::rtarena::fallbacks() == before, name + " turns without the heap");
        s->soundAsItCame();
        listen(*s, 400);
        for (int note : kHeld) s->noteOff(note);
        listen(*s, 6000);
        s->noteOn(kHeld[0], 100);
        const double back = listen(*s, 750).db();
        expect(std::fabs(back - came) < kSoundsAlikeDb, name + " back at its base sounds as it came: " + std::to_string(back) + " against " + std::to_string(came) + " dB");
    }
}

struct Loudness {
    Heard all;
    double fifth = -120.0;
};

bool playsOneNote(int k) {
    if (k < dial::kCanonicalSoundCount) return k % aloop::kSoundsInAFamily < aloop::kShelfPlacesInAKind;
    const int lesson = k - dial::kCanonicalSoundCount - dial::kCatalogSoundCount;
    if (lesson >= 0) return dial::kLessonPlayed[lesson].together == 1;
    int count = 0;
    const std::string family = dial::sounds(count)[k].family;
    return family == "MODAL" || family == "SQUELCH" || family == "PERC" || family == "BASS";
}

Loudness loudnessOf(SurgeSynth& s, int k) {
    s.recallSound(k);
    if (playsOneNote(k)) s.noteOn(kHeld[0], 100);
    else for (int note : kHeld) s.noteOn(note, 100);
    Loudness l;
    for (int part = 0; part < 5; part++) {
        const Heard h = listen(s, 150);
        l.fifth = std::max(l.fifth, h.db());
        l.all.sum += h.sum;
        l.all.samples += h.samples;
        l.all.peak = std::max(l.all.peak, h.peak);
        l.all.finite = l.all.finite && h.finite;
    }
    return l;
}

bool isEmpty(int k) {
    int count = 0;
    return std::string(dial::sounds(count)[k].name).rfind("EMPTY", 0) == 0;
}

double levelOf(int k) {
    double power = 0.0;
    int strikes = 0;
    for (int before = 0; before < SurgeSynth::soundCount(); before += aloop::kSoundsInAFamily + 5) {
        if (isEmpty(before)) continue;
        auto s = playing();
        s->recallSound(before);
        listen(*s, 100);
        s->recallSound(k);
        listen(*s, 900);
        power += std::pow(10.0, loudnessOf(*s, k).fifth / 10.0);
        strikes++;
    }
    return 10.0 * std::log10(power / std::max(1, strikes));
}

void sayTheLevels() {
    for (int k = 0; k < SurgeSynth::soundCount(); k++) if (!isEmpty(k)) printf("level %d %.3f\n", k, levelOf(k));
}

void everySoundIsLevelledAndHeldNotesOutliveIt() {
    for (int k = 0; k < SurgeSynth::soundCount(); k++) {
        if (isEmpty(k)) continue;
        auto s = playing();
        const uint64_t before = aloop::rtarena::fallbacks();
        const Loudness l = loudnessOf(*s, k);
        const Heard& h = l.all;
        expect(h.finite && h.db() > kQuietestSoundDb && h.db() < kLoudestSoundDb, std::string(s->soundName()) + " is as loud as the others: " + std::to_string(h.db()) + " dBFS");
        expect(h.peak < kLoudestPeak, std::string(s->soundName()) + " peaks at " + std::to_string(h.peak));
        expect(s->shedVoices() == 0, std::string(s->soundName()) + " is judged with all its voices");
        expect(aloop::rtarena::fallbacks() == before, std::string(s->soundName()) + " plays without the heap");
        printf("synth-patch: %-6s %-10s RMS %6.1f dBFS, loudest fifth of a second %6.2f, peak %5.2f\n", s->familyName(), s->soundName(), h.db(), l.fifth, h.peak);
    }
    auto s = playing();
    s->noteOn(kHeld[0], 100);
    listen(*s, 100);
    for (int k = 0; k < SurgeSynth::soundCount(); k++) {
        s->stepSound(1);
        const Heard h = listen(*s, 20);
        expect(h.finite && h.peak < kLoudestPeak && s->activeVoices() >= 1, std::string("a held note sounds on into ") + s->soundName());
    }
}

double brightnessDb(int dialOfStrength, float amount, int strength) {
    auto s = playing();
    s->recallPatch(plain());
    const float start = amount < 0.5f ? 0.8f : 0.1f;
    s->setPatchDial(dial::Engine, 2.5f / dial::kEngines);
    s->setPatchDial(dial::Velocity, 0.0f);
    s->setPatchDial(dial::Cutoff, 1.0f);
    s->setPatchDial(dial::Envelope, 0.5f);
    s->setPatchDial(dial::Motion, 0.0f);
    s->setPatchDial(dial::Space, 0.0f);
    s->setPatchDial(dial::Contour, 0.45f);
    s->setPatchDial(dial::Shape, dialOfStrength == dial::StrengthToMorph ? 0.5f : start);
    s->setPatchDial(dial::Morph, start);
    s->setPatchDial(dial::Drive, start);
    s->setPatchDial(dialOfStrength, amount);
    listen(*s, 400);
    s->noteOn(48, strength);
    listen(*s, 100);
    double steps = 0.0, sum = 0.0;
    float before = 0.0f, out[kBlock];
    for (int b = 0; b < 400; b++) {
        s->render(out, kBlock);
        for (const float x : out) {
            steps += (double)(x - before) * (x - before);
            sum += (double)x * x;
            before = x;
        }
    }
    return 10.0 * std::log10(steps / std::max(sum, 1e-12) + 1e-12);
}

void strengthIsAnotherColourOnlyWhereAPatchAsksForIt() {
    for (int n : { (int)dial::StrengthToShape, (int)dial::StrengthToMorph, (int)dial::StrengthToDrive }) {
        const std::string name = SurgeSynth::patchDialName(n);
        const auto apart = [n](float amount) { return brightnessDb(n, amount, 120) - brightnessDb(n, amount, 15); };
        const double rest = apart(0.5f), up = apart(0.9f), down = apart(0.1f);
        printf("synth-patch: %s, hard against soft: at rest %+.2f dB of brightness, up %+.2f, down %+.2f\n", name.c_str(), rest, up, down);
        expect(std::fabs(rest) < kSoundsAlikeDb, name + " at rest leaves the colour alone");
        expect(std::fabs(up) > kAnotherColourDb && std::fabs(down) > kAnotherColourDb, name + " makes a hard note another colour, both ways");
    }
}

std::vector<double> loudnessOfHeldNote(const std::vector<std::pair<int, float>>& dials, int notesBefore) {
    auto s = playing();
    s->recallPatch(plain());
    for (const std::pair<int, float>& d : std::vector<std::pair<int, float>>{ { dial::Velocity, 0.0f }, { dial::Space, 0.0f }, { dial::Contour, 0.45f }, { dial::ToFilter, 0.0f }, { dial::ToShape, 0.0f }, { dial::ToLevel, 1.0f },
             { dial::Motion, 0.7f }, { dial::MotionSpeed, 0.0f }, { dial::MotionRate, 0.65f } }) s->setPatchDial(d.first, d.second);
    for (const auto& d : dials) s->setPatchDial(d.first, d.second);
    listen(*s, 400);
    for (int k = 0; k < notesBefore; k++) {
        s->noteOn(57, 90);
        listen(*s, 60);
        s->noteOff(57);
        listen(*s, 3000);
    }
    s->noteOn(57, 90);
    std::vector<double> parts;
    float out[kBlock];
    for (int part = 0; part < 60; part++) {
        double sum = 0.0;
        for (int b = 0; b < 32; b++) {
            s->render(out, kBlock);
            for (const float x : out) sum += (double)x * x;
        }
        parts.push_back(10.0 * std::log10(sum / (32.0 * kBlock) + 1e-12));
    }
    return parts;
}

double swing(const std::vector<double>& parts, size_t from, size_t to) {
    const auto [low, high] = std::minmax_element(parts.begin() + (long)from, parts.begin() + (long)to);
    return *high - *low;
}

void motionWaitsGrowsDiesAndStartsAnywhereOnlyWhereAPatchAsksForIt() {
    const std::vector<double> plain = loudnessOfHeldNote({}, 0);
    const std::vector<double> late = loudnessOfHeldNote({ { dial::MotionLate, 0.75f } }, 0);
    const std::vector<double> dies = loudnessOfHeldNote({ { dial::MotionDies, 0.35f } }, 0);
    printf("synth-patch: swing of a held note early and late, plain %.1f %.1f dB, LATE %.1f %.1f, DIES %.1f %.1f\n",
           swing(plain, 3, 18), swing(plain, 42, 60), swing(late, 3, 18), swing(late, 42, 60), swing(dies, 3, 18), swing(dies, 42, 60));
    expect(swing(plain, 3, 18) > 6.0 && swing(plain, 42, 60) > 6.0, "a movement moves from the start to the end");
    expect(swing(late, 3, 18) < 2.0 && swing(late, 42, 60) > 6.0, "a late movement waits and then comes");
    expect(swing(dies, 3, 18) > 6.0 && swing(dies, 42, 60) < 2.0, "a dying movement fades away");
    double same = 0.0, other = 0.0;
    const std::vector<double> anywhere = loudnessOfHeldNote({ { dial::MotionAnyStart, 1.0f } }, 0);
    for (int before = 1; before <= 4; before++) {
        const std::vector<double> again = loudnessOfHeldNote({}, before), elsewhere = loudnessOfHeldNote({ { dial::MotionAnyStart, 1.0f } }, before);
        for (size_t k = 3; k < 30; k++) {
            same = std::max(same, std::fabs(again[k] - plain[k]));
            other = std::max(other, std::fabs(elsewhere[k] - anywhere[k]));
        }
    }
    printf("synth-patch: notes one after another, same start %.2f dB apart at most, ANY START %.2f\n", same, other);
    expect(same < 1.0, "without ANY START every note moves alike");
    expect(other > 3.0, "with ANY START notes begin at other points of the movement");
}

std::vector<double> brightnessOverASlide(float closes, bool slides) {
    auto s = playing();
    s->recallPatch(plain());
    for (const std::pair<int, float>& d : std::vector<std::pair<int, float>>{ { dial::Engine, 0.5f / dial::kEngines }, { dial::Shape, 0.6f }, { dial::Velocity, 0.0f }, { dial::Space, 0.0f }, { dial::Contour, 0.45f }, { dial::Motion, 0.0f },
             { dial::Envelope, 0.5f }, { dial::Cutoff, 0.45f }, { dial::Glide, 0.75f }, { dial::SlideCloses, closes } }) s->setPatchDial(d.first, d.second);
    listen(*s, 400);
    s->noteOn(slides ? 38 : 50, 90);
    listen(*s, 600);
    if (slides) s->noteOn(50, 90);
    std::vector<double> parts;
    float before = 0.0f, out[kBlock];
    for (int part = 0; part < 40; part++) {
        double steps = 0.0, sum = 0.0;
        for (int b = 0; b < 30; b++) {
            s->render(out, kBlock);
            for (const float x : out) {
                steps += (double)(x - before) * (x - before);
                sum += (double)x * x;
                before = x;
            }
        }
        parts.push_back(10.0 * std::log10(steps / std::max(sum, 1e-12) + 1e-12));
    }
    return parts;
}

void aSlideClosesTheFilterAndItOpensAgainSlowly() {
    const std::vector<double> open = brightnessOverASlide(0.0f, true), closing = brightnessOverASlide(1.0f, true);
    const std::vector<double> still = brightnessOverASlide(0.0f, false), stillAsked = brightnessOverASlide(1.0f, false);
    const auto darker = [&](size_t part) { return open[part] - closing[part]; };
    printf("synth-patch: SLIDE CLOSES darkens by %.1f dB 80 to 120 ms after the slide began, %.1f at 0.3 s, %.1f at 1.5 s\n", darker(2), darker(7), darker(37));
    expect(darker(2) > 2.0, "a slide closes the filter");
    expect(darker(7) > 0.3 && darker(7) < darker(2), "it opens again slowly after the slide");
    expect(std::fabs(darker(37)) < 0.3, "and is as open as before in the end");
    double apart = 0.0;
    for (size_t k = 0; k < still.size(); k++) apart = std::max(apart, std::fabs(still[k] - stillAsked[k]));
    expect(apart < kSoundsAlikeDb, "without a slide nothing changes");
}

std::vector<double> pitchlessStartOfNote(float tied, bool overlapping) {
    auto s = playing();
    s->recallPatch(plain());
    for (const std::pair<int, float>& d : std::vector<std::pair<int, float>>{ { dial::Engine, 0.5f / dial::kEngines }, { dial::Velocity, 0.0f }, { dial::Space, 0.0f }, { dial::Contour, 0.45f }, { dial::Motion, 0.0f },
             { dial::Envelope, 0.5f }, { dial::Cutoff, 1.0f }, { dial::Glide, 0.9f }, { dial::TiedGlide, tied } }) s->setPatchDial(d.first, d.second);
    listen(*s, 400);
    s->noteOn(36, 90);
    listen(*s, 600);
    if (!overlapping) {
        s->noteOff(36);
        listen(*s, 1500);
    }
    s->noteOn(72, 90);
    std::vector<double> crossings;
    float before = 0.0f, out[kBlock];
    for (int part = 0; part < 8; part++) {
        int count = 0;
        for (int b = 0; b < 30; b++) {
            s->render(out, kBlock);
            for (const float x : out) {
                count += before <= 0.0f && x > 0.0f;
                before = x;
            }
        }
        crossings.push_back(count);
    }
    return crossings;
}

void aTiedGlideSlidesOnlyBetweenNotesThatOverlap() {
    const std::vector<double> apartSliding = pitchlessStartOfNote(0.0f, false), apartTied = pitchlessStartOfNote(1.0f, false), heldTied = pitchlessStartOfNote(1.0f, true);
    printf("synth-patch: upward crossings in the first 40 ms of a note after a rest, sliding %.0f, TIED GLIDE %.0f, overlapping with TIED GLIDE %.0f\n", apartSliding[0], apartTied[0], heldTied[0]);
    expect(apartTied[0] > 1.5 * apartSliding[0], "with TIED GLIDE a note after a rest starts at its own pitch");
    expect(apartTied[0] > 1.5 * heldTied[0], "with TIED GLIDE overlapping notes still slide");
}

void motionFollowsTheTempo() {
    double fastest = 0.0;
    for (float bpm : {60.0f, 120.0f}) {
        auto s = playing();
        s->recallPatch(plain());
        s->setTempo(bpm);
        s->setPatchDial(dial::Contour, 0.45f);
        s->setPatchDial(dial::Motion, 1.0f);
        s->setPatchDial(dial::ToShape, 0.0f);
        s->setPatchDial(dial::ToFilter, 0.0f);
        s->setPatchDial(dial::ToLevel, 1.0f);
        s->setPatchDial(dial::Space, 0.0f);
        s->setPatchDial(dial::MotionSpeed, 0.65f);
        s->noteOn(60, 100);
        listen(*s, 200);
        std::vector<double> loud;
        for (int k = 0; k < 1500; k++) loud.push_back(std::sqrt(listen(*s, 1).sum / kBlock));
        std::vector<double> smooth;
        for (size_t k = 20; k + 20 < loud.size(); k++) {
            double mean = 0.0;
            for (size_t j = k - 20; j <= k + 20; j++) mean += loud[j] / 41.0;
            smooth.push_back(mean);
        }
        const double middle = 0.5 * (*std::max_element(smooth.begin(), smooth.end()) + *std::min_element(smooth.begin(), smooth.end()));
        int swings = 0;
        for (size_t k = 1; k < smooth.size(); k++) swings += smooth[k - 1] < middle && smooth[k] >= middle;
        const double heardSeconds = 1500.0 * kBlock / kRate;
        const double wanted = heardSeconds * bpm / 60.0;
        expect(std::fabs(swings - wanted) <= 1.0, "a motion of 1/4 swings " + std::to_string(wanted) + " times, heard " + std::to_string(swings));
        expect(swings > fastest, "a faster tempo swings faster");
        fastest = swings;
    }
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "levels") {
        sayTheLevels();
        return 0;
    }
    aloop::rtarena::init(8u << 20);
    if (!playing()) {
        printf("synth-patch: no engine\n");
        return 1;
    }
    everyDialTurnsUnderHeldNotes();
    everySoundIsLevelledAndHeldNotesOutliveIt();
    strengthIsAnotherColourOnlyWhereAPatchAsksForIt();
    motionWaitsGrowsDiesAndStartsAnywhereOnlyWhereAPatchAsksForIt();
    aSlideClosesTheFilterAndItOpensAgainSlowly();
    aTiedGlideSlidesOnlyBetweenNotesThatOverlap();
    motionFollowsTheTempo();
    printf("synth-patch: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

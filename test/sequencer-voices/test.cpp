#include "sequencer_voices.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace aloop;

static int failures = 0;
static void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

constexpr int kFrames = 64;
constexpr double kPi = 3.14159265358979323846;
constexpr int kKick = Sampler::BASE_NOTE;
constexpr int kKeyC5 = 84;

static void render(Sampler& s, std::vector<int>& out, int blocks) {
    for (int b = 0; b < blocks; b++) {
        out.resize(out.size() + kFrames, 0);
        s.renderInto(out.data() + out.size() - kFrames, kFrames);
    }
}

static void record(Sampler& s, int target, double hz, int frames, double phase) {
    std::vector<int> scratch, in(kFrames);
    s.pushEvent(Sampler::EV_REC_START, target, 0);
    render(s, scratch, 1);
    for (int done = 0; done < frames; done += kFrames) {
        for (int i = 0; i < kFrames; i++) in[(size_t)i] = (int)(8000.0 * std::cos(phase + 2.0 * kPi * hz * (done + i) / Sampler::SR));
        s.captureBlock(in.data(), kFrames);
    }
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    render(s, scratch, 1);
}

static int firstSound(const std::vector<int>& x) {
    for (size_t i = 0; i < x.size(); i++) if (x[i] != 0) return (int)i;
    return -1;
}

static int largestStep(const std::vector<int>& x) {
    int step = 0;
    for (size_t i = 1; i < x.size(); i++) step = std::max(step, std::abs(x[i] - x[i - 1]));
    return step;
}

static void aTimedNoteStartsAtItsSample() {
    auto s = std::make_unique<Sampler>();
    record(*s, 0, 300.0, 9000, 0.0);
    std::vector<int> reference;
    s->pushEvent(Sampler::EV_NOTE_ON, kKick, 100);
    render(*s, reference, 200);
    const int start = firstSound(reference);
    bool exact = start >= 0;
    for (int offset = 0; offset < kFrames; offset++) {
        std::vector<int> out(kFrames, 0);
        const Sampler::TimedNote note{ offset, true, (uint8_t)kKick, 100 };
        s->renderInto(out.data(), kFrames, &note, 1);
        render(*s, out, 200);
        exact = exact && firstSound(out) == start + offset;
        for (size_t i = 0; i + (size_t)offset < reference.size() && exact; i++) exact = std::abs(out[i + (size_t)offset] - reference[i]) <= 1;
    }
    expect(exact, "a drum placed at each of the 64 offsets in a block sounds there, sample for sample");
}

static void clearingDrumsUnderGrainsIsSafe() {
    auto s = std::make_unique<Sampler>();
    record(*s, -1, 220.0, 48000, 0.0);
    for (int k = 0; k < 4; k++) record(*s, k, 200.0 + 10.0 * k, 9000, 0.0);
    s->setGranulatorEnabled(true);
    std::vector<int> out;
    s->pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 100);
    s->pushEvent(Sampler::EV_NOTE_ON, kKick, 100);
    render(*s, out, 100);
    s->pushEvent(Sampler::EV_CLEAR_DRUMS, 0, 0);
    render(*s, out, 40);
    out.clear();
    render(*s, out, 400);
    int peak = 0;
    for (int v : out) peak = std::max(peak, std::abs(v));
    expect(peak > 500, "a granular key keeps sounding through the clear");
}

static void clearingDrumsKeepsTheKeys() {
    const uint32_t atStart = samplePool().freeChunks();
    {
        auto s = std::make_unique<Sampler>();
        record(*s, -1, 220.0, 48000, 0.0);
        const uint32_t keysOnly = samplePool().freeChunks();
        for (int k = 0; k < Sampler::NUM_DRUM; k++) record(*s, k, 200.0 + 10.0 * k, 9000, 0.0);
        expect(s->drumLoadedCount() == Sampler::NUM_DRUM, "setup: all 25 drums are loaded");
        std::vector<int> keysBefore, scratch;
        s->pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 100);
        render(*s, keysBefore, 100);
        s->pushEvent(Sampler::EV_NOTE_OFF, kKeyC5, 0);
        render(*s, scratch, 100);

        std::vector<int> held;
        s->pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 100);
        render(*s, held, 50);
        s->pushEvent(Sampler::EV_CLEAR_DRUMS, 0, 0);
        render(*s, held, 50);
        expect(held == keysBefore, "a held key plays on through the clear, sample for sample");
        expect(s->drumLoadedCount() == 0 && s->chromaticLoaded(), "a clear empties all 25 drums and leaves the keys sample");
        expect(samplePool().freeChunks() == keysOnly, "every drum chunk returns to the pool while the key is still held");
        s->pushEvent(Sampler::EV_NOTE_OFF, kKeyC5, 0);
        render(*s, scratch, 100);

        record(*s, 0, 100.0, 48000, 0.0);
        std::vector<int> ringing;
        s->pushEvent(Sampler::EV_NOTE_ON, kKick, 127);
        render(*s, ringing, 20);
        const int natural = largestStep(ringing);
        s->pushEvent(Sampler::EV_CLEAR_DRUMS, 0, 0);
        render(*s, ringing, 40);
        expect(largestStep(ringing) <= natural + 20 && ringing.back() == 0, "a sounding drum fades out without a click");
    }
    expect(samplePool().freeChunks() == atStart, "no chunk is lost");
}

struct FakeSynth {
    struct Event { int offset; bool on; int note; };
    bool on = true;
    std::vector<Event> events;
    bool engaged() const { return on; }
    int scheduleLeadSamples(int frames) const { return 3 * frames - 16; }
    void scheduleNoteOn(int offset, int note, int) { events.push_back({ offset, true, note }); }
    void scheduleNoteOff(int offset, int note) { events.push_back({ offset, false, note }); }
};

static BeatSource loopAt(double beat, double perSample, bool created) {
    BeatSource src;
    src.haveLoop = true;
    src.loopJustCreated = created;
    src.loopBeats = 4.0;
    src.loopPhaseBeats = std::fmod(beat, 4.0);
    src.loopBeatsPerSample = perSample;
    return src;
}

static void synthNotesLeadByTheLookAhead() {
    auto s = std::make_unique<Sampler>();
    auto voices = std::make_unique<SequencerVoices>();
    FakeSynth synth;
    const double perSample = 120.0 / 60.0 / 48000.0;
    voices->sequencer().setMode(PlayMode::Repeat);
    voices->sequencer().keyDown(60, 100);
    double worst = 0.0;
    int onsets = 0;
    for (long long sample = 0; sample < 48000LL * 60; sample += kFrames) {
        synth.events.clear();
        voices->run(loopAt((double)sample * perSample, perSample, sample == 0), kFrames, *s, &synth);
        for (const auto& e : synth.events) {
            if (!e.on) continue;
            const int applied = e.offset / 32 * 32;
            const double heard = (double)(sample + 3 * kFrames + applied) * perSample / 0.25;
            if (sample > 48000) worst = std::max(worst, std::fabs(heard - std::round(heard)) * 0.25 / perSample);
            onsets++;
        }
    }
    std::printf("INFO %d synth onsets, at most %.1f samples from the grid after the look-ahead\n", onsets, worst);
    expect(onsets >= 478 && worst <= 17.0, "synth notes land within half a synth block of the grid");

    synth.events.clear();
    synth.on = false;
    voices->sequencer().keyUp(60);
    for (int b = 0; b < 100; b++) voices->run(loopAt(120.0 + b * kFrames * perSample, perSample, false), kFrames, *s, &synth);
    const bool released = synth.events.size() == 1 && !synth.events[0].on && voices->noteCount() == 0;
    expect(released, "a note begun on the synth ends on the synth after it is released");
}

static void freePlayRunsNothing() {
    auto s = std::make_unique<Sampler>();
    auto voices = std::make_unique<SequencerVoices>();
    voices->run(loopAt(0.0, 0.0001, true), kFrames, *s, (FakeSynth*)nullptr);
    expect(!voices->sequencer().needsRun() && voices->noteCount() == 0, "free play with no pattern runs nothing");
}

int main() {
    aTimedNoteStartsAtItsSample();
    clearingDrumsKeepsTheKeys();
    clearingDrumsUnderGrainsIsSafe();
    synthNotesLeadByTheLookAhead();
    freePlayRunsNothing();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

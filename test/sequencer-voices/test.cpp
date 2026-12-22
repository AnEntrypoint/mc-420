#include "sequencer_voices.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace aloop;

static int failures = 0;
static void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

constexpr int kFrames = 64;

struct RenderDigest {
    uint64_t hash = 1469598103934665603ull;
    unsigned long long samples = 0;

    void add(const float* block, int n) {
        for (int i = 0; i < n; i++) {
            uint32_t bits;
            std::memcpy(&bits, &block[i], sizeof bits);
            for (int b = 0; b < 4; b++) {
                hash ^= (bits >> (8 * b)) & 0xFFu;
                hash *= 1099511628211ull;
            }
        }
        samples += (unsigned long long)n;
    }

    void print() const { std::printf("DIGEST %016llx over %llu rendered samples\n", (unsigned long long)hash, samples); }
};

static RenderDigest rendered;

constexpr double kPi = 3.14159265358979323846;
constexpr int kKick = Sampler::BASE_NOTE;
constexpr int kKeyC5 = 84;

static void renderBlock(Sampler& s, std::vector<int>& out, const Sampler::TimedNote* notes, int count) {
    float block[kFrames] = {};
    s.renderInto(block, kFrames, notes, count);
    rendered.add(block, kFrames);
    for (const float v : block) out.push_back((int)std::lround(v * 32768.0f));
}

static void render(Sampler& s, std::vector<int>& out, int blocks) {
    for (int b = 0; b < blocks; b++) renderBlock(s, out, nullptr, 0);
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
        std::vector<int> out;
        const Sampler::TimedNote note{ offset, true, (uint8_t)kKick, 100 };
        renderBlock(*s, out, &note, 1);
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

static void repeatsOfALongDrumKeepTwoVoices() {
    auto s = std::make_unique<Sampler>();
    auto voices = std::make_unique<SequencerVoices>();
    const int crash = Sampler::BASE_NOTE + 12;
    record(*s, 12, 440.0, Sampler::DRUM_MAX, 0.0);
    std::vector<int> alone;
    s->pushEvent(Sampler::EV_NOTE_ON, crash, 127);
    render(*s, alone, Sampler::DRUM_MAX / kFrames + 100);
    const int natural = largestStep(alone);
    int peak = 0;
    for (const int v : alone) peak = std::max(peak, std::abs(v));

    const double perSample = 140.0 / 60.0 / 48000.0;
    voices->sequencer().setMode(PlayMode::Repeat);
    voices->sequencer().moveDial(playLane(kArpPage, kArpRate), choiceCentre(8, kArpRates));
    voices->sequencer().keyDown(crash, 127);
    std::vector<int> out;
    int most = 0, strikes = 0;
    for (long long sample = 0; sample < 48000LL * 10; sample += kFrames) {
        voices->run(loopAt((double)sample * perSample, perSample, sample == 0), kFrames, *s, (FakeSynth*)nullptr);
        for (int i = 0; i < voices->noteCount(); i++) strikes += voices->notes()[i].on ? 1 : 0;
        renderBlock(*s, out, voices->notes(), voices->noteCount());
        most = std::max(most, s->activeVoices());
    }
    const int bound = 2 * natural + peak / Sampler::RETRIGGER_FADE + 2;
    const int step = largestStep(out);
    std::printf("INFO 1/32 repeats of a 2 s drum at 140 bpm for 10 s: %d strikes, at most %d voices, largest step %d (one hit alone %d, fade bound %d), %u steals\n",
                strikes, most, step, natural, bound, s->voiceSteals());
    expect(strikes >= 180 && most <= 2, "1/32 repeats of a 2 s drum for 10 s keep at most 2 voices");
    expect(step <= bound, "the largest step at a retrigger stays within the 48-sample fade");
}

static void hatsChokeEachOther() {
    auto s = std::make_unique<Sampler>();
    record(*s, 10, 3000.0, 48000, 0.0);
    record(*s, 6, 5000.0, 4800, 0.0);
    std::vector<int> out;
    s->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + 10, 127);
    render(*s, out, 20);
    s->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + 6, 127);
    render(*s, out, 2);
    const int both = s->activeVoices();
    render(*s, out, 120);
    expect(both == 1 && s->activeVoices() == 0, "a closed hat chokes the open hat within 48 samples");

    s->setChokeKeys(0);
    s->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + 10, 127);
    render(*s, out, 20);
    s->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + 6, 127);
    render(*s, out, 2);
    expect(s->activeVoices() == 2, "with the choke group off both hats ring");
}

static void heldKeysAreNeverStolen() {
    auto s = std::make_unique<Sampler>();
    record(*s, -1, 220.0, 96000, 0.0);
    record(*s, 0, 300.0, 9000, 0.0);
    std::vector<int> out;
    for (int k = 0; k < Sampler::VOICES; k++) s->pushEvent(Sampler::EV_NOTE_ON, 60 + k, 100);
    render(*s, out, 4);
    const int held = s->activeVoices();
    s->pushEvent(Sampler::EV_NOTE_ON, kKick, 100);
    render(*s, out, 4);
    expect(held == Sampler::VOICES && s->activeVoices() == Sampler::VOICES && s->refusedNotes() == 1,
           "with every voice a held key a new note is refused, not stolen");
    s->pushEvent(Sampler::EV_NOTE_OFF, 60, 0);
    render(*s, out, 1);
    s->pushEvent(Sampler::EV_NOTE_ON, kKick, 100);
    render(*s, out, 1);
    expect(s->voiceSteals() == 1 && s->voiceCuts() == 0 && s->activeVoices() == Sampler::VOICES,
           "a released key is stolen first and fades out in a tail slot");
    for (int k = 1; k < Sampler::VOICES; k++) s->pushEvent(Sampler::EV_NOTE_OFF, 60 + k, 0);
    render(*s, out, 400);
    expect(s->activeVoices() == 0, "every voice ends after its release");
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
    repeatsOfALongDrumKeepTwoVoices();
    hatsChokeEachOther();
    heldKeysAreNeverStolen();
    rendered.print();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

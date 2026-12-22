#include "sampler/sampler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

namespace {

using aloop::Sampler;
using aloop::samplePool;

constexpr int kFrames = 64;
constexpr int kStates = 4;
constexpr int kKick = Sampler::BASE_NOTE;
constexpr int kSnare = Sampler::BASE_NOTE + 2;
constexpr int kKeyC5 = 84;
constexpr int kSwitchFadeFrames = 480;
constexpr double kPi = 3.14159265358979323846;

int failures = 0;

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

RenderDigest rendered;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

double toneHz(int state, int voice) { return 110.0 * (state + 1) + 37.0 * voice; }

void render(Sampler& s, std::vector<int>& out, int blocks) {
    for (int b = 0; b < blocks; b++) {
        float block[kFrames] = {};
        s.renderInto(block, kFrames);
        rendered.add(block, kFrames);
        for (const float v : block) out.push_back((int)std::lround(v * 32768.0f));
    }
}

void recordTone(Sampler& s, int target, double hz, int frames) {
    std::vector<int> scratch, in(kFrames);
    s.pushEvent(Sampler::EV_REC_START, target, 0);
    render(s, scratch, 1);
    for (int done = 0; done < frames; done += kFrames) {
        for (int i = 0; i < kFrames; i++) in[(size_t)i] = (int)(8000.0 * std::sin(2.0 * kPi * hz * (done + i) / Sampler::SR));
        s.captureBlock(in.data(), kFrames);
    }
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    render(s, scratch, 1);
}

void loadState(Sampler& s, int state) {
    recordTone(s, -1, toneHz(state, 0), 48000);
    recordTone(s, 0, toneHz(state, 1), 9000);
    recordTone(s, 2, toneHz(state, 2), 14000);
}

std::vector<int> playPhrase(Sampler& s) {
    std::vector<int> out;
    s.pushEvent(Sampler::EV_NOTE_ON, kKick, 127);
    render(s, out, 40);
    s.pushEvent(Sampler::EV_NOTE_ON, kSnare, 90);
    s.pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 100);
    render(s, out, 120);
    s.pushEvent(Sampler::EV_NOTE_OFF, kKeyC5, 0);
    render(s, out, 200);
    return out;
}

void send(Sampler& s, Sampler::EvType type, int slot) {
    std::vector<int> scratch;
    s.pushEvent(type, slot, 0);
    render(s, scratch, 1);
}

void switchedStatesSoundLikeTheirOriginals() {
    auto s = std::make_unique<Sampler>();
    std::vector<std::vector<int>> original;
    for (int state = 0; state < kStates; state++) {
        loadState(*s, state);
        original.push_back(playPhrase(*s));
        const uint32_t freeBefore = samplePool().freeChunks();
        send(*s, Sampler::EV_STATE_STORE, state);
        expect(samplePool().freeChunks() == freeBefore, "storing a state takes no chunk from the pool");
        expect(s->stateFilled(state), "a stored state fills its slot");
    }
    bool same = true;
    for (int pass = 0; pass < 25; pass++)
        for (int state = 0; state < kStates; state++) {
            const int slot = (state * 3 + pass) % kStates;
            send(*s, Sampler::EV_STATE_APPLY, slot);
            same = same && playPhrase(*s) == original[(size_t)slot];
        }
    expect(same, "100 switches between 4 states: each one plays sample for sample as when it was recorded");
    recordTone(*s, 0, 990.0, 9000);
    expect(playPhrase(*s) != original[(size_t)((24 + 9) % kStates)], "the live drum changed");
    send(*s, Sampler::EV_STATE_APPLY, (24 + 9) % kStates);
    expect(playPhrase(*s) == original[(size_t)((24 + 9) % kStates)], "re-recording the live drum leaves the stored state alone");
    std::printf("INFO longest store or switch %u us\n", s->stateMaxUs());
}

int largestStep(const std::vector<int>& x, size_t from, size_t to) {
    int step = 0;
    for (size_t i = from + 1; i < to; i++) step = std::max(step, std::abs(x[i] - x[i - 1]));
    return step;
}

void aSwitchUnderHeldKeysFadesWithoutAClick() {
    auto s = std::make_unique<Sampler>();
    for (int state = 0; state < 2; state++) {
        loadState(*s, state);
        send(*s, Sampler::EV_STATE_STORE, state);
    }
    int worst = 0, allowed = 0;
    bool sounds = true;
    for (int offset = 0; offset < 24; offset++) {
        std::vector<int> out;
        s->pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 127);
        s->pushEvent(Sampler::EV_NOTE_ON, kKick, 127);
        render(*s, out, 30 + offset);
        const size_t at = out.size();
        s->pushEvent(Sampler::EV_STATE_APPLY, offset & 1, 0);
        render(*s, out, 40);
        const int before = largestStep(out, 256, at);
        worst = std::max(worst, largestStep(out, at - 1, at + 2 * kSwitchFadeFrames));
        std::vector<int> onset;
        s->pushEvent(Sampler::EV_NOTE_OFF, kKeyC5, 0);
        render(*s, onset, 200);
        onset.clear();
        s->pushEvent(Sampler::EV_NOTE_ON, kKeyC5, 127);
        render(*s, onset, 20);
        const int after = largestStep(onset, 0, onset.size());
        allowed = std::max(allowed, before + after + 16000 / kSwitchFadeFrames);
        for (size_t i = at; i + 200 < out.size(); i += 200)
            sounds = sounds && *std::max_element(out.begin() + (long)i, out.begin() + (long)i + 200) > 1500;
        s->pushEvent(Sampler::EV_NOTE_OFF, kKeyC5, 0);
        render(*s, out, 200);
    }
    std::printf("INFO largest step across a switch %d, two tones and the fade allow %d\n", worst, allowed);
    expect(worst <= allowed, "a switch steps no further than the two sounds themselves");
    expect(sounds, "a held key keeps sounding through every switch");
}

void heldKeysNeverFireADrumOfTheNewState() {
    auto s = std::make_unique<Sampler>();
    recordTone(*s, 0, 200.0, 9000);
    send(*s, Sampler::EV_STATE_STORE, 0);
    send(*s, Sampler::EV_CLEAR_DRUMS, 0);
    recordTone(*s, -1, 300.0, 48000);
    std::vector<int> out;
    s->pushEvent(Sampler::EV_NOTE_ON, kKick, 127);
    render(*s, out, 20);
    expect(s->activeVoices() == 1, "setup: the key plays the keys sample");
    s->pushEvent(Sampler::EV_STATE_APPLY, 0, 0);
    render(*s, out, 20);
    expect(s->activeVoices() == 0, "a held key does not fire the drum the new state has on it");
}

void storedDrumsOutliveASwitch() {
    auto s = std::make_unique<Sampler>();
    loadState(*s, 0);
    send(*s, Sampler::EV_STATE_STORE, 0);
    s->pushEvent(Sampler::EV_PRESET_STORE, 3, 2);
    std::vector<int> alone, across;
    render(*s, alone, 1);
    alone.clear();
    s->pushEvent(Sampler::EV_PRESET_PLAY, 3, 0);
    render(*s, alone, 260);
    s->pushEvent(Sampler::EV_PRESET_PLAY, 3, 0);
    render(*s, across, 20);
    s->pushEvent(Sampler::EV_STATE_APPLY, 0, 0);
    render(*s, across, 240);
    expect(alone == across, "a drum played from the arrangement bank rings through a switch unchanged");
}

struct EmptyPerformance {
    Sampler::Bank live;
    Sampler::Bank states[Sampler::STATE_SLOTS];
    Sampler::Clip drums[Sampler::PRESET_COPIES];

    EmptyPerformance() {
        live.reserve(&samplePool());
        for (Sampler::Bank& b : states) b.reserve(&samplePool());
        for (Sampler::Clip& d : drums) d.track.reserve(&samplePool(), Sampler::DRUM_MAX);
    }
};

void randomPlayLeaksNothing() {
    const uint32_t freeAtStart = samplePool().freeChunks();
    {
        auto s = std::make_unique<Sampler>();
        std::mt19937 rng(20261222);
        std::vector<float> out(kFrames);
        std::vector<int> in(kFrames);
        for (int b = 0; b < 200000; b++) {
            const int slot = (int)(rng() % Sampler::STATE_SLOTS);
            const int note = Sampler::BASE_NOTE + (int)(rng() % 40);
            switch (rng() % 24) {
                case 0: s->pushEvent(Sampler::EV_STATE_STORE, slot, 0); break;
                case 1: case 2: s->pushEvent(Sampler::EV_STATE_APPLY, slot, 0); break;
                case 3: if (rng() % 4 == 0) s->pushEvent(Sampler::EV_STATE_CLEAR, slot, 0); break;
                case 4: s->pushEvent(Sampler::EV_REC_START, (int)(rng() % 26) - 1, 0); break;
                case 5: case 6: s->pushEvent(Sampler::EV_REC_STOP, 0, 0); break;
                case 7: s->pushEvent(Sampler::EV_PRESET_STORE, slot, (int)(rng() % 25)); break;
                case 8: s->pushEvent(Sampler::EV_PRESET_PLAY, slot, 0); break;
                case 9: s->setGranulatorEnabled(rng() % 2 == 0); break;
                case 10: case 11: s->pushEvent(Sampler::EV_NOTE_OFF, note, 0); break;
                case 12: case 13: case 14: s->pushEvent(Sampler::EV_NOTE_ON, note, 100); break;
                default: break;
            }
            std::fill(out.begin(), out.end(), 0.0f);
            s->renderInto(out.data(), kFrames);
            rendered.add(out.data(), kFrames);
            for (int& v : in) v = (int)(rng() % 16000) - 8000;
            s->captureBlock(in.data(), kFrames);
            s->feedLiveGrainSource(in.data(), kFrames);
        }
        std::printf("INFO %u switches in 200000 random blocks, longest %u us\n", s->stateSwitchCount(), s->stateMaxUs());
        expect(s->stateSwitchCount() > 5000, "the random run switched states thousands of times");
        for (int slot = 0; slot < Sampler::STATE_SLOTS; slot++) {
            send(*s, Sampler::EV_STATE_CLEAR, slot);
            send(*s, Sampler::EV_PRESET_CLEAR, slot);
        }
        send(*s, Sampler::EV_REC_STOP, 0);
        const bool keysBefore = s->chromaticLoaded();
        const int drumsBefore = s->drumLoadedCount();
        for (int target = -1; target < Sampler::NUM_DRUM; target++) {
            send(*s, Sampler::EV_REC_START, target);
            send(*s, Sampler::EV_REC_STOP, 0);
        }
        expect(s->chromaticLoaded() == keysBefore && s->drumLoadedCount() == drumsBefore, "26 silent takes erase nothing");
        send(*s, Sampler::EV_CLEAR_DRUMS, 0);
        s->setGranulatorEnabled(false);
        std::vector<int> tail;
        render(*s, tail, 4000);
        {
            auto empty = std::make_unique<EmptyPerformance>();
            s->adoptPerformance(empty->live, empty->states, 0u, empty->drums);
            render(*s, tail, 4000);
        }
        expect(s->empty() && samplePool().freeChunks() == freeAtStart, "clearing every slot returns every chunk while the sampler lives");
        std::printf("INFO %u events handled, %u dropped, %u steals, %u fades cut short, %u notes refused\n",
                    s->handledEvents(), s->droppedEvents(), s->voiceSteals(), s->voiceCuts(), s->refusedNotes());
        expect(s->droppedEvents() == 0, "no event was dropped");
    }
    expect(samplePool().freeChunks() == freeAtStart, "no chunk is lost or freed twice");
}

}

int main() {
    if (!samplePool().init(4096u * 4096 * sizeof(float))) {
        std::printf("FAIL pool init\n");
        return 1;
    }
    switchedStatesSoundLikeTheirOriginals();
    aSwitchUnderHeldKeysFadesWithoutAClick();
    heldKeysNeverFireADrumOfTheNewState();
    storedDrumsOutliveASwitch();
    randomPlayLeaksNothing();
    rendered.print();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

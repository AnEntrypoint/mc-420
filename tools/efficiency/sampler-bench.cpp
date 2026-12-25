#include "dsp/sampler/sampler.h"
#ifdef SAMPLER_BENCH_CODED
#include "dsp/coded_drum_machine.h"
#include "dsp/coded_kits.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#if __has_include(<valgrind/callgrind.h>)
#include <valgrind/callgrind.h>
#define SAMPLER_BENCH_TOGGLE_COLLECT() CALLGRIND_TOGGLE_COLLECT
#else
#define SAMPLER_BENCH_TOGGLE_COLLECT() ((void)0)
#endif

using aloop::Sampler;

extern "C" [[gnu::noipa]] void measure_sampler(Sampler* s, float* mix, int frames, const Sampler::TimedNote* notes, int count) {
    SAMPLER_BENCH_TOGGLE_COLLECT();
    s->renderInto(mix, frames, notes, count);
    SAMPLER_BENCH_TOGGLE_COLLECT();
}

namespace {

constexpr int kRate = Sampler::SR;
constexpr int kBlock = 64;
constexpr int kWarmBlocks = 200;
constexpr double kTwoPi = 6.283185307179586;
constexpr int kStepFrames = kRate / 8;
constexpr int kKick = 0, kSnare = 2, kHat = 6;
constexpr int kMaxNotesPerBlock = 32;

struct Noise {
    uint32_t state = 1u;
    double next() {
        state = state * 1664525u + 1013904223u;
        return (double)(int32_t)state / 2147483648.0;
    }
};

int sixteenBit(double x) { return (int)std::lrint(std::fmax(-1.0, std::fmin(1.0, x)) * 32767.0); }

double drumAt(int key, long n, Noise& noise) {
    const double t = (double)n / kRate;
    const double decay = std::exp(-t / (0.03 + 0.02 * (key % 5)));
    const double tone = std::sin(kTwoPi * (50.0 + 37.0 * key) * t);
    return 0.7 * decay * (key == kHat ? noise.next() : 0.6 * tone + 0.4 * noise.next());
}

double keysAt(long n) {
    const double t = (double)n / kRate;
    double x = 0.0;
    for (int h = 1; h <= 6; h++) x += std::sin(kTwoPi * 220.0 * h * t) / h;
    return 0.3 * x * std::exp(-t * 0.4);
}

void settle(Sampler& s) {
    float scratch[kBlock] = {};
    s.renderInto(scratch, kBlock);
}

template <class Source>
void record(Sampler& s, int target, int frames, Source source) {
    s.pushEvent(Sampler::EV_REC_START, target, 0);
    settle(s);
    int in[kBlock];
    for (long at = 0; at < frames; at += kBlock) {
        for (int i = 0; i < kBlock; i++) in[i] = sixteenBit(source(at + i));
        s.captureBlock(in, kBlock);
    }
    s.pushEvent(Sampler::EV_REC_STOP, -1, 0);
    settle(s);
}

struct Schedule {
    std::vector<Sampler::TimedNote> notes;
    void add(long frame, long blockStart, bool on, int note, int velocity) {
        if (frame < blockStart || frame >= blockStart + kBlock || (int)notes.size() >= kMaxNotesPerBlock) return;
        notes.push_back({(int)(frame - blockStart), on, (uint8_t)note, (uint8_t)velocity});
    }
};

void drumsDue(Schedule& due, long blockStart) {
    for (long step = blockStart / kStepFrames; step <= (blockStart + kBlock) / kStepFrames; step++) {
        const long at = step * kStepFrames;
        const int beat = (int)(step % 16);
        auto hit = [&](int key, int velocity) {
            due.add(at, blockStart, true, Sampler::BASE_NOTE + key, velocity);
            due.add(at + kStepFrames / 2, blockStart, false, Sampler::BASE_NOTE + key, 0);
        };
        if (beat % 4 == 0) hit(kKick, 120);
        if (beat % 8 == 4) hit(kSnare, 110);
        hit(kHat, beat % 2 ? 70 : 100);
        if (beat % 2) hit(10 + (int)(step % 15), 90);
    }
}

void chordsDue(Schedule& due, long blockStart, int voices, int chordFrames) {
    static const int kChords[4][8] = {{48, 52, 55, 59, 62, 64, 67, 71}, {50, 53, 57, 60, 64, 65, 69, 72},
                                      {45, 48, 52, 55, 59, 60, 64, 67}, {47, 50, 53, 57, 59, 62, 65, 69}};
    for (long chord = blockStart / chordFrames; chord <= (blockStart + kBlock) / chordFrames; chord++) {
        const long at = chord * chordFrames;
        for (int v = 0; v < voices; v++) {
            if (chord > 0) due.add(at, blockStart, false, kChords[(chord - 1) % 4][v], 0);
            due.add(at + 37 * v, blockStart, true, kChords[chord % 4][v], 70 + 7 * v);
        }
    }
}

struct Scene {
    const char* name;
    void (*prepare)(Sampler&);
    void (*due)(Schedule&, long);
    bool liveGrains;
};

void prepareDrums(Sampler& s) {
    s.setChokeKeys(Sampler::HAT_CHOKE_KEYS);
    for (int key = 0; key < Sampler::NUM_DRUM; key++) {
        Noise noise;
        record(s, key, kRate * 3 / 10, [&](long n) { return drumAt(key, n, noise); });
    }
}

void prepareKeys(Sampler& s) { record(s, -1, 2 * kRate, keysAt); }

void prepareGrains(Sampler& s) {
    s.setGranulatorEnabled(true);
    s.setGrainPatch(80.0f, 25.0f, 0.0f, 5.0f, 1.0f, 0.0f, 0.5f, 0.0f, 1.0f);
    s.setGrainFreeze(0.0f);
    s.setGrainTransposeCents(0.0f);
    s.setGrainPitchQuantize(0);
}

#ifdef SAMPLER_BENCH_CODED
constexpr int kCodedPads[] = { 0, 1, 2, 16, 11, 5, 6, 9, 18, 7, 10, 13 };

unsigned askedKit = 0;

unsigned codedKit() {
    if (coded_drums_has_kit(askedKit)) return askedKit;
    for (unsigned number = 7; number < 23; number++)
        if (coded_drums_has_kit(number)) return number;
    return 0;
}

void prepareCoded(Sampler &s) {
    static aloop::CodedKitPlayer player;
    static aloop::CodedKitRenderer renderer;
    static Sampler::Bank bank;
    bank.reserve(&aloop::samplePool());
    bool present = false;
    for (unsigned d = 0; d < aloop::kCodedDrums; d++) {
        Sampler::Clip &clip = bank.drum[kCodedPads[d]];
        clip.coded = renderer.drum(codedKit(), d);
        if (!clip.coded.present()) continue;
        std::vector<int16_t> hit;
        if (!renderer.render(clip.coded, kRate, hit)) continue;
        if (clip.track.writeRange(0, hit.data(), (int)hit.size()) != 0) std::abort();
        clip.len = (int)hit.size();
        clip.loaded = true;
        present = true;
    }
    s.setCodedPlayer(&player);
    if (present) s.playBank(bank);
}

void codedDue(Schedule &due, long blockStart) {
    for (long step = blockStart / kStepFrames; step <= (blockStart + kBlock) / kStepFrames; step++) {
        const long at = step * kStepFrames;
        const int beat = (int)(step % 16);
        auto hit = [&](int drum, int velocity) { due.add(at, blockStart, true, Sampler::BASE_NOTE + kCodedPads[drum], velocity); };
        if (beat % 4 == 0) hit(0, 120);
        if (beat % 8 == 4) hit(2, 110);
        hit(beat % 4 == 2 ? 10 : 6, beat % 2 ? 70 : 100);
        hit(1 + (int)(step % 11), 90);
    }
}
#endif

const Scene kScenes[] = {
    {"drums", prepareDrums, drumsDue, false},
#ifdef SAMPLER_BENCH_CODED
    {"coded", prepareCoded, codedDue, false},
#endif
    {"keys", prepareKeys, [](Schedule& d, long b) { chordsDue(d, b, 8, kRate / 4); }, false},
    {"grains", prepareGrains, [](Schedule& d, long b) { chordsDue(d, b, 3, kRate / 2); }, true},
};

}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: sampler-bench <drums|coded|keys|grains> <blocks of %d frames> [shelf number of the coded kit]\n", kBlock);
        return 2;
    }
    const Scene* scene = nullptr;
    for (const Scene& s : kScenes)
        if (std::strcmp(s.name, argv[1]) == 0) scene = &s;
    if (!scene) {
        std::fprintf(stderr, "sampler-bench: unknown scene %s\n", argv[1]);
        return 2;
    }
    const long blocks = std::atol(argv[2]);
#ifdef SAMPLER_BENCH_CODED
    if (argc > 3) askedKit = (unsigned)std::atoi(argv[3]);
#endif
    aloop::samplePoolConfigure(256u << 20);
    auto sampler = std::make_unique<Sampler>();
    scene->prepare(*sampler);
    float mix[kBlock];
    int live[kBlock];
    long liveAt = 0;
    uint64_t hash = 1469598103934665603ull;
    for (long b = 0; b < kWarmBlocks + blocks; b++) {
        const long blockStart = b * kBlock;
        Schedule due;
        scene->due(due, blockStart);
        if (scene->liveGrains) {
            for (int i = 0; i < kBlock; i++) live[i] = sixteenBit(keysAt(liveAt++ % (2 * kRate)));
            sampler->feedLiveGrainSource(live, kBlock);
        }
        std::stable_sort(due.notes.begin(), due.notes.end(), [](const Sampler::TimedNote& a, const Sampler::TimedNote& b) { return a.offset < b.offset; });
        std::memset(mix, 0, sizeof mix);
        if (b < kWarmBlocks) {
            sampler->renderInto(mix, kBlock, due.notes.data(), (int)due.notes.size());
            continue;
        }
        measure_sampler(sampler.get(), mix, kBlock, due.notes.data(), (int)due.notes.size());
        for (float x : mix) {
            uint32_t bits;
            std::memcpy(&bits, &x, sizeof bits);
            hash = (hash ^ bits) * 1099511628211ull;
        }
    }
    std::printf("%s %ld blocks %016llx voices %d\n", scene->name, blocks, (unsigned long long)hash, sampler->activeVoices());
    return 0;
}

#include "sampler/sampler.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using aloop::Sampler;
using aloop::samplePool;

constexpr int kBlock = 64;
constexpr double kPi = 3.14159265358979323846;
constexpr int kRepeatStep = 2571;

float g_float[kBlock];
int g_int[kBlock];
volatile double g_sink = 0.0;

template <typename S>
auto renderOnce(S& s, float* f, int*, int n, int) -> decltype(s.renderInto(f, n), void()) { s.renderInto(f, n); }

template <typename S>
void renderOnce(S& s, float*, int* i, int n, long) { s.renderInto(i, n); }

void block(Sampler& s) {
    for (int i = 0; i < kBlock; i++) { g_float[i] = 0.0f; g_int[i] = 0; }
    renderOnce(s, g_float, g_int, kBlock, 0);
    g_sink = g_sink + (double)g_float[kBlock - 1] + (double)g_int[kBlock - 1];
}

void record(Sampler& s, int target, double hz, int frames, double decayFrames) {
    std::vector<int> in(kBlock);
    s.pushEvent(Sampler::EV_REC_START, target, 0);
    block(s);
    for (int done = 0; done < frames; done += kBlock) {
        for (int i = 0; i < kBlock; i++) {
            const double n = (double)(done + i);
            in[(size_t)i] = (int)(12000.0 * std::exp(-n / decayFrames) * std::sin(2.0 * kPi * hz * n / 48000.0));
        }
        s.captureBlock(in.data(), kBlock);
    }
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    block(s);
}

}

extern "C" __attribute__((noinline)) void measured_drums(Sampler& s, int blocks) {
    for (int b = 0; b < blocks; b++) {
        if (b % 75 == 0) for (int k = 0; k < 8; k++) s.pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + k, 110);
        block(s);
    }
}

extern "C" __attribute__((noinline)) void measured_keys(Sampler& s, int blocks) {
    for (const int note : { 55, 58, 62, 65, 67, 70 }) s.pushEvent(Sampler::EV_NOTE_ON, note, 100);
    for (int b = 0; b < blocks; b++) block(s);
}

extern "C" __attribute__((noinline)) void measured_repeat(Sampler& s, int blocks) {
    long next = 0;
    for (int b = 0; b < blocks; b++) {
        if ((long)b * kBlock >= next) {
            s.pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + 12, 120);
            next += kRepeatStep;
        }
        block(s);
    }
}

int main(int argc, char** argv) {
    const std::string scenario = argc > 1 ? argv[1] : "drums";
    const int blocks = argc > 2 ? std::atoi(argv[2]) : 7500;
    if (!samplePool().init(512u * 4096u * sizeof(float))) {
        std::printf("pool init failed\n");
        return 1;
    }
    auto s = std::make_unique<Sampler>();
    if (scenario == "drums") {
        for (int k = 0; k < 8; k++) record(*s, k, 60.0 + 40.0 * k, 9000, 2500.0);
        measured_drums(*s, blocks);
    } else if (scenario == "keys") {
        record(*s, -1, 220.0, 96000, 1e9);
        measured_keys(*s, blocks);
    } else if (scenario == "repeat") {
        record(*s, 12, 5000.0, 96000, 40000.0);
        measured_repeat(*s, blocks);
    } else {
        std::printf("unknown scenario %s\n", scenario.c_str());
        return 1;
    }
    std::printf("%s: %d blocks, %d voices at the end, sink %.3f\n", scenario.c_str(), blocks, s->activeVoices(), (double)g_sink);
    return 0;
}

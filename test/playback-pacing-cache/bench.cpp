#include "../../src/dsp/playback_pacing.h"
#include "playback_pacing_before.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {

constexpr int kGateFloor = 192;
constexpr int kGateCeiling = 960;
constexpr int kPeriod = 128;
constexpr double kBlocksPerSecond = 48000.0 / 128.0;
constexpr int kStallMinFrames = 240;
constexpr int kStallSpreadFrames = 240;

struct Late {
    int frames;
    bool xrun;
};

template <typename Gate>
long long observeAll(const Late* lates, long long count) {
    Gate gate(kGateFloor, kGateCeiling, kPeriod, kBlocksPerSecond);
    long long moves = 0;
    for (long long i = 0; i < count; i++) moves += gate.observe(lates[i].frames, lates[i].xrun);
    return moves;
}

}

extern "C" __attribute__((noinline)) long long measuredObserves(bool after, const Late* lates, long long count) {
    return after ? observeAll<aloop::AdaptivePlaybackGate>(lates, count) : observeAll<aloop_before::AdaptivePlaybackGate>(lates, count);
}

int main(int argc, char** argv) {
    if (argc != 4) {
        fprintf(stderr, "usage: bench before|after observes stalls-per-second\n");
        return 2;
    }
    const bool after = strcmp(argv[1], "after") == 0;
    const long long count = atoll(argv[2]);
    const double stallChance = atof(argv[3]) / kBlocksPerSecond;
    std::mt19937 rng(375);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<Late> lates((size_t)count);
    for (Late& l : lates) {
        const bool stall = unit(rng) < stallChance;
        l = { stall ? kStallMinFrames + (int)(unit(rng) * kStallSpreadFrames) : 0, false };
    }
    printf("%lld\n", measuredObserves(after, lates.data(), count));
    return 0;
}

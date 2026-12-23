#include "../../src/dsp/playback_pacing.h"
#include "playback_pacing_before.h"

#include <algorithm>
#include <cstdio>
#include <random>

namespace {

constexpr int kFloors[] = { 0, 64, 128, 192, 256, 448, 640, 960 };
constexpr int kCeilings[] = { 0, 128, 192, 320, 576, 640, 704, 960, 1024, 1984 };
constexpr int kPeriods[] = { 1, 16, 32, 64, 128, 256 };
constexpr double kBlocksPerSecond[] = { 0.01, 0.04, 0.3, 1.0, 3.0, 12.0, 50.0, 187.5, 375.0, 750.0, 1500.0 };
constexpr int kGates = 600;
constexpr long long kObservesPerGate = 40000;

template <typename T, size_t N>
T pick(const T (&values)[N], std::mt19937_64& rng) { return values[rng() % N]; }

struct Weather {
    double stallChance;
    int lateCeiling;
    double xrunChance;
    long long blocksLeft;
};

Weather nextWeather(std::mt19937_64& rng, int ceiling, double blocksPerSecond) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const double kind = unit(rng);
    const long long spell = 1 + (long long)(unit(rng) * std::max(8.0, 400.0 * blocksPerSecond) * unit(rng));
    const int wide = std::max(1, ceiling + ceiling / 2 + 64);
    if (kind < 0.35) return { 0.0, 0, 0.0, spell };
    if (kind < 0.6) return { 0.002 + 0.02 * unit(rng), 1 + (int)(unit(rng) * wide), 0.05, spell };
    if (kind < 0.8) return { 0.2 + 0.8 * unit(rng), 1 + (int)(unit(rng) * wide), 0.3 * unit(rng), spell };
    return { unit(rng), wide, unit(rng), spell };
}

}

int main() {
    std::mt19937_64 rng(20261222);
    long long observes = 0, moves = 0, atCeiling = 0, betweenFloorAndCeiling = 0, differing = 0;
    for (int g = 0; g < kGates; g++) {
        const int floor = pick(kFloors, rng), ceiling = pick(kCeilings, rng), period = pick(kPeriods, rng);
        const double blocksPerSecond = pick(kBlocksPerSecond, rng);
        aloop::AdaptivePlaybackGate cached(floor, ceiling, period, blocksPerSecond);
        aloop_before::AdaptivePlaybackGate scanned(floor, ceiling, period, blocksPerSecond);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        Weather weather = nextWeather(rng, ceiling, blocksPerSecond);
        const int top = aloop::risingCeilingFrames(floor, ceiling, period);
        const bool rises = top > floor;
        for (long long b = 0; b < kObservesPerGate; b++) {
            if (--weather.blocksLeft <= 0) weather = nextWeather(rng, ceiling, blocksPerSecond);
            const bool stall = unit(rng) < weather.stallChance;
            const int late = stall ? (int)(unit(rng) * weather.lateCeiling) : (unit(rng) < 0.5 ? 0 : (int)(unit(rng) * 64));
            const bool xrun = stall && unit(rng) < weather.xrunChance;
            const bool cachedMoved = cached.observe(late, xrun);
            const bool scannedMoved = rises && scanned.observe(late, xrun);
            observes++;
            if (cachedMoved != scannedMoved || cached.gate() != scanned.gate()) {
                if (differing++ == 0) {
                    printf("FAIL first difference: gate %d floor %d ceiling %d period %d blocks/s %g observe %lld late %d xrun %d: cached %d moved %d, scanned %d moved %d\n",
                           g, floor, ceiling, period, blocksPerSecond, b, late, xrun, cached.gate(), cachedMoved, scanned.gate(), scannedMoved);
                }
            }
            moves += scannedMoved;
            atCeiling += scanned.gate() == top && top > floor;
            betweenFloorAndCeiling += scanned.gate() > floor && scanned.gate() < top;
        }
    }
    printf("%s %lld observes over %d gates: %lld differ; the gate moved %lld times, sat at its ceiling %lld blocks and between floor and ceiling %lld blocks\n",
           differing ? "FAIL" : "ok  ", observes, kGates, differing, moves, atCeiling, betweenFloorAndCeiling);
    printf(differing ? "playback-pacing-cache: FAIL\n" : "playback-pacing-cache: PASS\n");
    return differing ? 1 : 0;
}

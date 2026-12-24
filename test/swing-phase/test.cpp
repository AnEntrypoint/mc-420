#include "../../src/dsp/swing_phase.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
struct Swing { double gridBeats; double ratio; };
constexpr Swing kSwings[5] = { { 0.5, 0.50 }, { 0.5, 0.54 }, { 0.5, 0.58 }, { 0.25, 0.58 }, { 0.25, 0.66 } };
constexpr double kSampleRate = 48000.0;

void perSample(const aloop::SwungPhase& g, int n, double* phase) {
    for (int i = 0; i < n; i++) {
        const double p = g.phaseSamples + (double)i * g.phaseSlope;
        const bool odd = g.swingDelaySamples > 0.0 && std::fmod(std::floor(p / g.beatLenSamples / g.swingGridBeats), 2.0) != 0.0;
        phase[i] = aloop::foldOnce(p + (odd ? -g.swingDelaySamples : 0.0), g.loopLenSamples);
    }
}
}

int main() {
    long long blocks = 0, differing = 0;
    for (const double bpm : { 60.0, 67.3, 75.0, 87.5, 96.1, 110.0, 120.0, 133.0, 145.7, 160.0, 174.0, 186.9, 200.0 })
        for (const double slope : { 1.0, 1.0001, 0.99993 })
            for (const int n : { 32, 64, 128, 256 })
                for (const Swing& swing : kSwings) {
                    const double beatLen = kSampleRate * 60.0 / bpm, loopLen = std::floor(beatLen * 8.0);
                    aloop::SwungPhase g{ 0.0, slope, beatLen, swing.gridBeats, std::min((swing.ratio - 0.5) * 2.0 * swing.gridBeats * beatLen, 0.040 * kSampleRate), loopLen };
                    std::vector<double> inRuns((size_t)n), oneByOne((size_t)n);
                    for (int b = 0; b < (int)(loopLen / (n * slope)) + 2; b++) {
                        aloop::fillSwungPhase(g, n, inRuns.data());
                        perSample(g, n, oneByOne.data());
                        blocks++;
                        differing += std::memcmp(inRuns.data(), oneByOne.data(), sizeof(double) * (size_t)n) != 0;
                        g.phaseSamples = std::fmod(g.phaseSamples + n * slope, loopLen);
                    }
                }
    std::printf("swing-phase: %lld of %lld blocks differ from the per-sample loop, compared bit for bit: %s\n", differing, blocks, differing ? "FAIL" : "PASS");
    return differing ? 1 : 0;
}

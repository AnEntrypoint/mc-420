#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../../src/dsp/groove_gate.h"

struct GrooveSwing { double gridBeats; double ratio; };
static constexpr GrooveSwing kGrooveSwings[5] = { { 0.5, 0.50 }, { 0.5, 0.54 }, { 0.5, 0.58 }, { 0.25, 0.58 }, { 0.25, 0.66 } };
static constexpr double kGrooveGatePeriodBeats[5] = { 1.0, 1.0, 0.5, 1.0, 1.0 };

static double grooveWrapSigned(double d) {
    if (d > 0.5) return d - 1.0;
    if (d < -0.5) return d + 1.0;
    return d;
}

static double grooveRaisedCosine(double x) {
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    return 0.5 - 0.5 * std::cos(3.14159265358979323846 * x);
}

static float grooveGateGain(int mode, double phase01, double ramp01) {
    switch (mode) {
    case 1:
    case 2: {
        const double duty = 0.5;
        const double rise = grooveRaisedCosine(0.5 + grooveWrapSigned(phase01) / ramp01);
        const double fall = grooveRaisedCosine(0.5 - grooveWrapSigned(phase01 - duty) / ramp01);
        return (float)(rise < fall ? rise : fall);
    }
    case 3: {
        const double duckFloor = 0.12;
        const double releaseFrac = 0.18;
        if (phase01 >= 1.0 - ramp01) {
            return (float)(1.0 + (duckFloor - 1.0) * grooveRaisedCosine((phase01 - (1.0 - ramp01)) / ramp01));
        }
        const double releaseSpan = 1.0 - ramp01;
        const double recovered = 1.0 - std::exp(-phase01 / releaseFrac);
        const double recoveredFull = 1.0 - std::exp(-releaseSpan / releaseFrac);
        return (float)(duckFloor + (1.0 - duckFloor) * (recovered / recoveredFull));
    }
    case 4: {
        const double swellRiseFrac = 0.7;
        if (phase01 < swellRiseFrac) {
            const double x = phase01 / swellRiseFrac;
            return (float)(x * x * (3.0 - 2.0 * x));
        }
        const double x = (phase01 - swellRiseFrac) / (1.0 - swellRiseFrac);
        return (float)(1.0 - x * x * (3.0 - 2.0 * x));
    }
    default:
        return 1.0f;
    }
}

static void perSample(const aloop::GrooveBlock& g, int N, double* masterPhaseBuf, float* grooveGateBuf, float& gateMin, float& gateMax) {
    const double masterPhaseSamples = g.phaseSamples, masterPhaseSlope = g.phaseSlope, grooveBeatLen = g.beatLenSamples;
    const double swingGridBeats = g.swingGridBeats, swingDelaySamples = g.swingDelaySamples, gatePeriodBeats = g.gatePeriodBeats;
    const double gateRamp01 = g.gateRamp01, lenD = g.loopLenSamples;
    const int gateModeNow = g.gateMode;
    gateMin = 1.0f;
    gateMax = 0.0f;
    for (int i = 0; i < N; i++) {
        double p = masterPhaseSamples + (double)i * masterPhaseSlope;
        double offset = 0.0;
        float gateGain = 1.0f;
        double beatPos = p / grooveBeatLen;
        if (swingDelaySamples > 0.0) {
            double cellIndex = std::floor(beatPos / swingGridBeats);
            if (std::fmod(cellIndex, 2.0) != 0.0) offset = -swingDelaySamples;
        }
        if (gateModeNow > 0) {
            double inPeriod = beatPos / gatePeriodBeats;
            inPeriod -= std::floor(inPeriod);
            gateGain = grooveGateGain(gateModeNow, inPeriod, gateRamp01);
        }
        const double pr = aloop::foldOnce(p + offset, lenD);
        masterPhaseBuf[(size_t)i] = pr;
        grooveGateBuf[(size_t)i] = gateGain;
        if (gateGain < gateMin) gateMin = gateGain;
        if (gateGain > gateMax) gateMax = gateGain;
    }
}

__attribute__((noinline)) static void oldBlock(const aloop::GrooveBlock& g, int n, double* phase, float* gate, float& lo, float& hi) {
    perSample(g, n, phase, gate, lo, hi);
}

__attribute__((noinline)) static void newBlock(const aloop::GrooveBlock& g, int n, double* phase, float* gate, float& lo, float& hi) {
    aloop::fillGrooveBlock(g, n, phase, gate, lo, hi);
}

static int bench(bool blockwise, int shuffle, int gateMode, int blocks) {
    const double sr = 48000.0, beatLen = sr * 60.0 / 120.0, loopLen = beatLen * 8.0;
    const double swingDelay = std::min((kGrooveSwings[shuffle].ratio - 0.5) * 2.0 * kGrooveSwings[shuffle].gridBeats * beatLen, 0.040 * sr);
    const double ramp = std::min(0.25, ((0.003 * sr) / beatLen) / kGrooveGatePeriodBeats[gateMode]);
    std::vector<double> phase(128);
    std::vector<float> gate(128);
    double at = 0.0;
    float sink = 0.0f;
    for (int b = 0; b < blocks; b++) {
        const aloop::GrooveBlock g{ at, 1.0, beatLen, kGrooveSwings[shuffle].gridBeats, swingDelay, gateMode, kGrooveGatePeriodBeats[gateMode], ramp, loopLen };
        float lo, hi;
        if (blockwise) newBlock(g, 128, phase.data(), gate.data(), lo, hi);
        else oldBlock(g, 128, phase.data(), gate.data(), lo, hi);
        sink += lo + hi + (float)phase[127];
        at = std::fmod(at + 128.0, loopLen);
    }
    std::printf("sink %g\n", (double)sink);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 5) return bench(argv[1][0] == 'b', std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]));
    const double sr = 48000.0;
    int phaseMismatches = 0, minMaxMismatches = 0;
    long long gateSamples = 0, gateDiffering = 0;
    double worstGateDiff = 0.0, sumSq = 0.0;
    double worstByMode[5] = { 0, 0, 0, 0, 0 };
    for (double bpm : { 60.0, 87.5, 120.0, 133.0, 174.0, 200.0 }) {
        for (double slope : { 1.0, 1.0001, 0.99993 }) {
            for (int N : { 32, 64, 128, 256 }) {
                for (int shuffle = 0; shuffle < 5; shuffle++) {
                    for (int gateMode = 0; gateMode < 5; gateMode++) {
                        const double beatLen = sr * 60.0 / bpm;
                        const double loopLen = std::floor(beatLen * 8.0);
                        double swingDelay = (kGrooveSwings[shuffle].ratio - 0.5) * 2.0 * kGrooveSwings[shuffle].gridBeats * beatLen;
                        swingDelay = std::min(swingDelay, 0.040 * sr);
                        const double gatePeriodBeats = kGrooveGatePeriodBeats[gateMode];
                        const double ramp = std::min(0.25, ((0.003 * sr) / beatLen) / gatePeriodBeats);
                        std::vector<double> phaseA((size_t)N), phaseB((size_t)N);
                        std::vector<float> gateA((size_t)N), gateB((size_t)N);
                        double phase = 0.0;
                        const int blocks = (int)(loopLen * 2.0 / N);
                        for (int b = 0; b < blocks; b++) {
                            const aloop::GrooveBlock g{ phase, slope, beatLen, kGrooveSwings[shuffle].gridBeats, swingDelay, gateMode, gatePeriodBeats, ramp, loopLen };
                            float minA, maxA, minB, maxB;
                            perSample(g, N, phaseA.data(), gateA.data(), minA, maxA);
                            aloop::fillGrooveBlock(g, N, phaseB.data(), gateB.data(), minB, maxB);
                            if (std::memcmp(phaseA.data(), phaseB.data(), sizeof(double) * (size_t)N) != 0) phaseMismatches++;
                            if (std::fabs(minA - minB) > 1e-6f || std::fabs(maxA - maxB) > 1e-6f) minMaxMismatches++;
                            for (int i = 0; i < N; i++) {
                                const double d = std::fabs((double)gateA[(size_t)i] - (double)gateB[(size_t)i]);
                                gateSamples++;
                                if (d != 0.0) gateDiffering++;
                                sumSq += d * d;
                                worstGateDiff = std::max(worstGateDiff, d);
                                worstByMode[gateMode] = std::max(worstByMode[gateMode], d);
                            }
                            phase = std::fmod(phase + (double)N * slope, loopLen);
                        }
                    }
                }
            }
        }
    }
    const double peakDb = 20.0 * std::log10(worstGateDiff + 1e-30);
    const double rmsDb = 20.0 * std::log10(std::sqrt(sumSq / (double)gateSamples) + 1e-30);
    std::printf("loop phase: %d blocks differ from the per-sample loop\n", phaseMismatches);
    std::printf("gate gain: %lld of %lld samples differ, peak difference %.1f dB, rms %.1f dB of full scale\n", gateDiffering, gateSamples, peakDb, rmsDb);
    for (int m = 1; m < 5; m++) std::printf("gate mode %d: peak difference %.1f dB\n", m, 20.0 * std::log10(worstByMode[m] + 1e-30));
    std::printf("gate min/max telemetry: %d blocks differ by more than 1e-6\n", minMaxMismatches);
    const bool ok = phaseMismatches == 0 && peakDb < -120.0 && minMaxMismatches == 0;
    std::printf("%s\n", ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

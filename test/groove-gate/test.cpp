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
static constexpr double kSampleRate = 48000.0;
static constexpr double kGainBound = 1e-6;
static constexpr float kTelemetryBound = 1e-6f;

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

static float shippedChopGain(double phase01, double ramp01) {
    const double duty = 0.5;
    const double rise = grooveRaisedCosine(0.5 + grooveWrapSigned(phase01) / ramp01);
    const double fall = grooveRaisedCosine(0.5 - grooveWrapSigned(phase01 - duty) / ramp01);
    return (float)(rise < fall ? rise : fall);
}

static float grooveGateGain(int mode, double phase01, double ramp01) {
    switch (mode) {
    case 1:
    case 2: {
        const double duty = 0.5;
        const double closedMiddle = 0.75;
        const double fromOpening = phase01 < closedMiddle ? phase01 : phase01 - 1.0;
        const double rise = grooveRaisedCosine(0.5 + fromOpening / ramp01);
        const double fall = grooveRaisedCosine(0.5 - (fromOpening - duty) / ramp01);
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

static aloop::GrooveBlock grooveBlockAt(double phase, double slope, double bpm, int shuffle, int gateMode, double loopLen) {
    const double beatLen = kSampleRate * 60.0 / bpm;
    const double swingDelay = std::min((kGrooveSwings[shuffle].ratio - 0.5) * 2.0 * kGrooveSwings[shuffle].gridBeats * beatLen, 0.040 * kSampleRate);
    const double ramp = std::min(0.25, ((0.003 * kSampleRate) / beatLen) / kGrooveGatePeriodBeats[gateMode]);
    return { phase, slope, beatLen, kGrooveSwings[shuffle].gridBeats, swingDelay, gateMode, kGrooveGatePeriodBeats[gateMode], ramp, loopLen };
}

using GrooveFill = void (*)(const aloop::GrooveBlock&, int, double*, float*, float&, float&);

__attribute__((noinline)) static void referenceBlock(const aloop::GrooveBlock& g, int n, double* phase, float* gate, float& lo, float& hi) {
    perSample(g, n, phase, gate, lo, hi);
}

__attribute__((noinline)) static void recurrenceBlock(const aloop::GrooveBlock& g, int n, double* phase, float* gate, float& lo, float& hi) {
    aloop::fillGrooveBlock(g, n, phase, gate, lo, hi);
}

static int bench(GrooveFill fill, int shuffle, int gateMode, int frames, int blocks) {
    const double beatLen = kSampleRate * 60.0 / 120.0;
    const double loopLen = beatLen * 8.0;
    aloop::GrooveBlock g = grooveBlockAt(0.0, 1.0, 120.0, shuffle, gateMode, loopLen);
    std::vector<double> phase((size_t)frames);
    std::vector<float> gate((size_t)frames);
    float sink = 0.0f;
    for (int b = 0; b < blocks; b++) {
        float lo, hi;
        fill(g, frames, phase.data(), gate.data(), lo, hi);
        sink += lo + hi + gate[(size_t)frames / 2] + (float)phase[(size_t)frames - 1];
        g.phaseSamples += (double)frames;
        if (g.phaseSamples >= loopLen) g.phaseSamples -= loopLen;
    }
    std::printf("sink %g\n", (double)sink);
    return 0;
}

struct GainDifference {
    double largest = 0.0;
    double sumSquares = 0.0;
    long long samples = 0;
    long long differing = 0;
    double bpm = 0.0;
    double slope = 0.0;
    int frames = 0;
    int shuffle = 0;
    int gateMode = 0;

    void add(double difference, double atBpm, double atSlope, int atFrames, int atShuffle, int atGateMode) {
        samples++;
        sumSquares += difference * difference;
        if (difference != 0.0) differing++;
        if (difference > largest) {
            largest = difference;
            bpm = atBpm;
            slope = atSlope;
            frames = atFrames;
            shuffle = atShuffle;
            gateMode = atGateMode;
        }
    }

    void merge(const GainDifference& other) {
        samples += other.samples;
        sumSquares += other.sumSquares;
        differing += other.differing;
        if (other.largest > largest) {
            largest = other.largest;
            bpm = other.bpm;
            slope = other.slope;
            frames = other.frames;
            shuffle = other.shuffle;
            gateMode = other.gateMode;
        }
    }
};

static double dbfs(double magnitude) {
    return 20.0 * std::log10(magnitude > 0.0 ? magnitude : 1e-30);
}

static void printDifference(const char* label, const GainDifference& d) {
    const double rms = d.samples > 0 ? std::sqrt(d.sumSquares / (double)d.samples) : 0.0;
    if (d.largest == 0.0) {
        std::printf("%s: largest gain difference 0 (bit-exact) over %lld samples\n", label, d.samples);
        return;
    }
    std::printf("%s: largest gain difference %.3g = %.1f dBFS (at %.1f bpm, slope %.5f, %d-frame blocks, shuffle %d, gate mode %d); rms %.1f dBFS; %lld of %lld samples differ\n",
                label, d.largest, dbfs(d.largest), d.bpm, d.slope, d.frames, d.shuffle, d.gateMode, dbfs(rms), d.differing, d.samples);
}

static int sweep() {
    const double bpms[] = { 60.0, 67.3, 75.0, 87.5, 96.1, 110.0, 120.0, 133.0, 145.7, 160.0, 174.0, 186.9, 200.0 };
    const double slopes[] = { 1.0, 1.0001, 0.99993 };
    const int frameCounts[] = { 32, 64, 128, 256 };
    long long blocksCompared = 0;
    int phaseMismatches = 0, telemetryMismatches = 0;
    GainDifference byMode[5];
    for (double bpm : bpms) {
        for (double slope : slopes) {
            for (int frames : frameCounts) {
                for (int shuffle = 0; shuffle < 5; shuffle++) {
                    for (int gateMode = 0; gateMode < 5; gateMode++) {
                        const double loopLen = std::floor(kSampleRate * 60.0 / bpm * 8.0);
                        aloop::GrooveBlock g = grooveBlockAt(0.0, slope, bpm, shuffle, gateMode, loopLen);
                        std::vector<double> phaseA((size_t)frames), phaseB((size_t)frames);
                        std::vector<float> gateA((size_t)frames), gateB((size_t)frames);
                        const int blocks = (int)(loopLen / ((double)frames * slope)) + 2;
                        for (int b = 0; b < blocks; b++) {
                            float minA, maxA, minB, maxB;
                            perSample(g, frames, phaseA.data(), gateA.data(), minA, maxA);
                            aloop::fillGrooveBlock(g, frames, phaseB.data(), gateB.data(), minB, maxB);
                            blocksCompared++;
                            if (std::memcmp(phaseA.data(), phaseB.data(), sizeof(double) * (size_t)frames) != 0) phaseMismatches++;
                            if (std::fabs(minA - minB) > kTelemetryBound || std::fabs(maxA - maxB) > kTelemetryBound) telemetryMismatches++;
                            for (int i = 0; i < frames; i++) {
                                const double d = std::fabs((double)gateA[(size_t)i] - (double)gateB[(size_t)i]);
                                byMode[gateMode].add(d, bpm, slope, frames, shuffle, gateMode);
                            }
                            g.phaseSamples = std::fmod(g.phaseSamples + (double)frames * slope, loopLen);
                        }
                    }
                }
            }
        }
    }
    std::printf("tempos 60 to 200 bpm (13), Link slopes 1, 1.0001, 0.99993, blocks of 32, 64, 128 and 256 frames, shuffle 0 to 4, gate modes 0 to 4, one loop of 8 beats each: %lld blocks\n", blocksCompared);
    std::printf("loop phase: %d blocks differ from the per-sample loop (compared bit for bit)\n", phaseMismatches);
    GainDifference everyMode;
    for (int m = 0; m < 5; m++) {
        char label[32];
        std::snprintf(label, sizeof label, "gate mode %d", m);
        printDifference(label, byMode[m]);
        everyMode.merge(byMode[m]);
    }
    printDifference("every gate mode", everyMode);
    std::printf("bound: %.0e absolute = %.1f dBFS\n", kGainBound, dbfs(kGainBound));
    std::printf("gate min/max telemetry: %d blocks differ by more than %.0e\n", telemetryMismatches, (double)kTelemetryBound);
    const bool ok = phaseMismatches == 0 && everyMode.largest <= kGainBound && telemetryMismatches == 0;
    std::printf("%s\n", ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

static double steepestGateSlope(int gateMode, double ramp01) {
    const double halfTurn = 3.14159265358979323846;
    switch (gateMode) {
    case 1:
    case 2:
        return 0.5 * halfTurn / ramp01;
    case 3: {
        const double releaseStart = (1.0 - 0.12) / (0.18 * (1.0 - std::exp(-(1.0 - ramp01) / 0.18)));
        const double duck = (1.0 - 0.12) * 0.5 * halfTurn / ramp01;
        return std::max(releaseStart, duck);
    }
    case 4:
        return 1.5 / (1.0 - 0.7);
    default:
        return 0.0;
    }
}

static int continuity() {
    const double bpms[] = { 60.0, 67.3, 75.0, 87.5, 96.1, 110.0, 120.0, 133.0, 145.7, 160.0, 174.0, 186.9, 200.0 };
    const double slopes[] = { 1.0, 1.0001, 0.99993 };
    const int frames = 64;
    double treeShare[5] = { 0, 0, 0, 0, 0 }, treeStepAtShare[5] = { 0, 0, 0, 0, 0 };
    double shippedShare[5] = { 0, 0, 0, 0, 0 }, shippedStepAtShare[5] = { 0, 0, 0, 0, 0 };
    double chopOutsideCut = 0.0, chopInsideCut = 0.0;
    long long chopSamples = 0, cutSamples = 0;
    std::vector<double> phase((size_t)frames);
    std::vector<float> gate((size_t)frames);
    for (int gateMode = 1; gateMode < 5; gateMode++) {
        for (double bpm : bpms) {
            for (double slope : slopes) {
                const double beatLen = kSampleRate * 60.0 / bpm;
                aloop::GrooveBlock g = grooveBlockAt(0.0, slope, bpm, 0, gateMode, 1e12);
                const double allowedStep = steepestGateSlope(gateMode, g.gateRamp01) * slope / (beatLen * g.gatePeriodBeats) + 0x1p-23;
                const double halfRamp = 0.5 * g.gateRamp01;
                const int blocks = (int)(beatLen * 8.0 / frames);
                double treeStep = 0.0, shippedStep = 0.0;
                float lastTree = 0.0f, lastShipped = 0.0f;
                for (int b = 0; b < blocks; b++) {
                    float lo, hi;
                    aloop::fillGrooveBlock(g, frames, phase.data(), gate.data(), lo, hi);
                    for (int i = 0; i < frames; i++) {
                        double inPeriod = (g.phaseSamples + (double)i * slope) / beatLen / g.gatePeriodBeats;
                        inPeriod -= std::floor(inPeriod);
                        const float shipped = gateMode <= 2 ? shippedChopGain(inPeriod, g.gateRamp01) : grooveGateGain(gateMode, inPeriod, g.gateRamp01);
                        const float tree = gate[(size_t)i];
                        if (b > 0 || i > 0) {
                            treeStep = std::max(treeStep, (double)std::fabs(tree - lastTree));
                            shippedStep = std::max(shippedStep, (double)std::fabs(shipped - lastShipped));
                        }
                        lastTree = tree;
                        lastShipped = shipped;
                        if (gateMode <= 2) {
                            const bool inCut = (inPeriod > 0.5 && inPeriod < 0.5 + halfRamp) || inPeriod > 1.0 - halfRamp;
                            const double d = std::fabs((double)tree - (double)shipped);
                            chopSamples++;
                            if (inCut) {
                                cutSamples++;
                                chopInsideCut = std::max(chopInsideCut, d);
                            } else {
                                chopOutsideCut = std::max(chopOutsideCut, d);
                            }
                        }
                    }
                    g.phaseSamples += (double)frames * slope;
                }
                if (treeStep / allowedStep > treeShare[gateMode]) {
                    treeShare[gateMode] = treeStep / allowedStep;
                    treeStepAtShare[gateMode] = treeStep;
                }
                if (shippedStep / allowedStep > shippedShare[gateMode]) {
                    shippedShare[gateMode] = shippedStep / allowedStep;
                    shippedStepAtShare[gateMode] = shippedStep;
                }
            }
        }
    }
    std::printf("continuity over 8 beats at each tempo and slope in %d-frame blocks: the largest step between adjacent gate samples as a share of the shape's steepest slope times the phase step (1 or less is continuous)\n", frames);
    bool continuous = true;
    for (int m = 1; m < 5; m++) {
        std::printf("gate mode %d: this tree %.3f (step %.4f), shape shipped before %.3f (step %.4f)\n", m, treeShare[m], treeStepAtShare[m], shippedShare[m], shippedStepAtShare[m]);
        if (treeShare[m] > 1.0) continuous = false;
    }
    std::printf("gate modes 1 and 2 against the shape shipped before: largest difference outside its cut half-ramps %.3g (%.1f dBFS); inside them %.3g (%.1f dBFS), %lld of %lld samples\n",
                chopOutsideCut, dbfs(chopOutsideCut), chopInsideCut, dbfs(chopInsideCut), cutSamples, chopSamples);
    const bool ok = continuous && chopOutsideCut <= kGainBound;
    std::printf("%s\n", ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 7 && std::strcmp(argv[1], "bench") == 0) {
        const GrooveFill fill = std::strcmp(argv[2], "reference") == 0 ? referenceBlock : recurrenceBlock;
        return bench(fill, std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]), std::atoi(argv[6]));
    }
    if (argc == 5) return bench(argv[1][0] == 'b' ? recurrenceBlock : referenceBlock, std::atoi(argv[2]), std::atoi(argv[3]), 128, std::atoi(argv[4]));
    if (argc != 1) {
        std::fprintf(stderr, "usage: %s | %s bench <reference|block> <shuffle> <gate mode> <frames> <blocks> | %s <per-sample|block> <shuffle> <gate mode> <blocks>\n", argv[0], argv[0], argv[0]);
        return 2;
    }
    const int sweepStatus = sweep();
    const int continuityStatus = continuity();
    return sweepStatus != 0 ? sweepStatus : continuityStatus;
}

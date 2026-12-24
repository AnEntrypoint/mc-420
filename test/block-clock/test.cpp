#include <cmath>
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <random>

#include "../../src/dsp/block_clock.h"
#include "../../src/link/loop_steering.h"

static int failures = 0;

static void check(bool ok, const char* what, double a, double b) {
    if (!ok) {
        failures++;
        std::printf("FAIL %s (%.6f %.6f)\n", what, a, b);
    }
}

struct Wobble {
    double rawTimeRmsMicros = 0.0;
    double filteredTimeRmsMicros = 0.0;
    double rawTrimRmsCents = 0.0;
    double filteredTrimRmsCents = 0.0;
};

static double centsOfTrim(double trim) { return 1200.0 * std::log2(1.0 + trim); }

static Wobble run(double ppm, double jitterMicros, double wakeLateMicros, int blocks, unsigned seed) {
    constexpr double kRate = 48000.0;
    constexpr int kBlock = 64;
    constexpr double kTrimPerSample = 0.00005;
    const double deviceMicrosPerFrame = 1e6 / (kRate * (1.0 + ppm * 1e-6));
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> jitter(-jitterMicros, jitterMicros);
    std::exponential_distribution<double> late(1.0 / std::max(1e-9, wakeLateMicros));
    aloop::BlockClock clock;
    clock.configure(kRate);
    const double startMicros = 1.0e9;
    double rawSum = 0.0, rawSq = 0.0, filteredSum = 0.0, filteredSq = 0.0;
    int counted = 0;
    for (int b = 0; b < blocks; b++) {
        const int64_t frame = (int64_t)b * kBlock;
        const double truth = startMicros + (double)frame * deviceMicrosPerFrame;
        const double measured = truth + jitter(rng) + (wakeLateMicros > 0.0 ? late(rng) : 0.0);
        clock.observe(frame, measured);
        const double filtered = clock.microsAt(frame);
        if (b < 4 * 750) continue;
        const double rawErr = measured - truth;
        const double filteredErr = filtered - truth;
        rawSum += rawErr;
        rawSq += rawErr * rawErr;
        filteredSum += filteredErr;
        filteredSq += filteredErr * filteredErr;
        counted++;
    }
    const auto spread = [&](double sum, double sq) { const double mean = sum / counted; return std::sqrt(std::max(0.0, sq / counted - mean * mean)); };
    const auto trimCents = [&](double micros) { return centsOfTrim(micros * 1e-6 * kRate * kTrimPerSample); };
    Wobble w;
    w.rawTimeRmsMicros = spread(rawSum, rawSq);
    w.filteredTimeRmsMicros = spread(filteredSum, filteredSq);
    w.rawTrimRmsCents = trimCents(w.rawTimeRmsMicros);
    w.filteredTrimRmsCents = trimCents(w.filteredTimeRmsMicros);
    return w;
}

static void jumpRestarts() {
    aloop::BlockClock clock;
    clock.configure(48000.0);
    for (int b = 0; b < 2000; b++) clock.observe((int64_t)b * 64, 1e9 + b * 64 * (1e6 / 48000.0));
    const int64_t after = 2000 * 64;
    const double jumped = 1e9 + after * (1e6 / 48000.0) + 70000.0;
    clock.observe(after, jumped);
    check(std::fabs(clock.microsAt(after) - jumped) < 1e-6, "a 70 ms jump restarts the clock at the measurement", clock.microsAt(after), jumped);
}

static void phaseStampedAtTheSpeakerStaysFresh() {
    aloop::LoopPhase heardAhead;
    heardAhead.atMicros = 1000000 + 4000;
    heardAhead.phaseBeats = 1.0;
    heardAhead.loopBeats = 4.0;
    const int64_t now = 1000000;
    check(heardAhead.fresh(now), "a loop phase stamped 4 ms ahead, when it is heard, is fresh", 0.0, 0.0);
    const double error = heardAhead.errorBeats(now, 120.0, 1.0 - 0.004 * 2.0);
    check(std::fabs(error) < 1e-9, "and its error extrapolates back to now", error, 0.0);
    aloop::LoopPhase stale = heardAhead;
    stale.atMicros = now - 200000;
    check(!stale.fresh(now), "a phase 200 ms old is stale", 0.0, 0.0);
}

int main() {
    phaseStampedAtTheSpeakerStaysFresh();
    const double ppms[] = { -80.0, 0.0, 50.0 };
    for (double ppm : ppms) {
        const Wobble w = run(ppm, 150.0, 120.0, 750 * 120, 42);
        std::printf("ppm %+.0f: block time spread raw %.2f us, filtered %.2f us; servo trim wobble raw %.4f cents, filtered %.4f cents\n",
                    ppm, w.rawTimeRmsMicros, w.filteredTimeRmsMicros, w.rawTrimRmsCents, w.filteredTrimRmsCents);
        check(w.filteredTimeRmsMicros < w.rawTimeRmsMicros / 10.0, "the filtered block time is ten times steadier than the read time", w.filteredTimeRmsMicros, w.rawTimeRmsMicros);
        check(w.filteredTimeRmsMicros < 20.0, "the filtered block time is within 20 us rms of the device clock", w.filteredTimeRmsMicros, 20.0);
    }
    jumpRestarts();
    std::printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
    return failures ? 1 : 0;
}

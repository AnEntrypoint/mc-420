#include "../../src/dsp/duplex_servo.h"
#include "../../src/dsp/playback_pacing.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace {

constexpr int kBlock = 64;
constexpr int kPeriod = 64;
constexpr int kRing = 1024;
constexpr int kShortRing = 2 * kPeriod;
constexpr double kSleepOvershootFrames = 3.0;
constexpr double kRate = 48000.0;
constexpr double kSeconds = 900.0;
constexpr double kSettleSeconds = 180.0;
constexpr double kEarlySeconds = 60.0;
constexpr int kMinutes = 15;
constexpr int kPacingAttempts = aloop::kPlaybackPaceAttempts;
constexpr double kStallsPerSecond = 815.0 / 226.0;
constexpr double kTailShare = 1.0 / 815.0;
constexpr double kBulkMinMs = 5.0;
constexpr double kBulkMaxMs = 10.0;
constexpr double kTailMs = 13.8;
constexpr double kStressMaxMs = 13.8;
constexpr long long kXrunBudget = 1;
constexpr double kLatencyBudgetFrames = 256.0 + kPeriod;

enum class Stalls { None, Light, Histogram, Stress, Burst, Residual, Single };
constexpr double kLightPerSecond = 1.0;
constexpr double kLightMinMs = 0.5;
constexpr double kLightMaxMs = 1.0;
constexpr double kBurstSeconds = 300.0;
constexpr double kResidualEverySeconds = 10.0;
constexpr double kResidualMinMs = 5.0;
constexpr double kResidualMaxMs = 6.0;
constexpr double kResidualBigAtSeconds = 117.0;
constexpr double kResidualBigMs = 30.0;
constexpr double kSingleMs = 10.0;

struct Drift {
    const char* label;
    double capSkew;
    double playSkew;
};

const Drift kDrifts[] = {
    {"nominal", 0.0, 0.0},
    {"playback +100 ppm", 0.0, 1e-4},
    {"playback -100 ppm", 0.0, -1e-4},
    {"capture +100 ppm", 1e-4, 0.0},
    {"capture -100 ppm", -1e-4, 0.0},
};

struct Scenario {
    int gateFrames;
    int computeFrames;
    Drift drift;
    Stalls stalls;
    bool primeToGate;
    bool adaptive = false;
    int ring = kRing;
    bool alwaysPaced = false;
    int playPhaseFrames = 0;
    double sleepOvershootFrames = 0.0;
    int block = kBlock;
    int period = kPeriod;
};

struct Result {
    long long playXruns = 0;
    long long capXruns = 0;
    long long earlyXruns = 0;
    long long writeWaits = 0;
    long long discardEvents = 0;
    long long discardedFrames = 0;
    long long fillOverGate = 0;
    int maxFillAtWrite = 0;
    double gateSum = 0.0;
    long long gateBlocks = 0;
    int maxGate = 0;
    int finalGate = 0;
    double minuteRoundTrip[kMinutes] = {};
    int minuteCount[kMinutes] = {};
};

struct Settled {
    double mean;
    double min;
    double max;
};

double stallLengthMs(Stalls mode, std::mt19937& rng) {
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    if (mode == Stalls::Light) return kLightMinMs + (kLightMaxMs - kLightMinMs) * unit(rng);
    if (mode == Stalls::Histogram || mode == Stalls::Burst) {
        if (unit(rng) < kTailShare) return kTailMs;
        return kBulkMinMs + (kBulkMaxMs - kBulkMinMs) * unit(rng);
    }
    return kBulkMinMs + (kStressMaxMs - kBulkMinMs) * unit(rng);
}

Result run(const Scenario& s, unsigned seed) {
    const int block = s.block, period = s.period, windowBlocks = (int)(kRate / block);
    const int fixedGate = aloop::playbackGateFrames(s.ring, block, s.gateFrames);
    const bool paced = s.alwaysPaced || !aloop::ringBoundsPlayback(s.ring, block, period);
    aloop::AdaptivePlaybackGate adaptiveGate(fixedGate, aloop::playbackGateFrames(s.ring, block, aloop::kPlaybackGateCeilingFrames), period, kRate / block);
    int gate = s.adaptive ? adaptiveGate.gate() : fixedGate;
    aloop::DuplexRateServo servo(block, windowBlocks, aloop::pacedSetpointFrames(gate, block));
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const double capRate = 1.0 + s.drift.capSkew;
    const double playRate = 1.0 + s.drift.playSkew;
    const double stallsPerSecond = s.stalls == Stalls::None || s.stalls == Stalls::Residual || s.stalls == Stalls::Single ? 0.0 : s.stalls == Stalls::Light ? kLightPerSecond : kStallsPerSecond;
    const double stallProbability = stallsPerSecond * block / kRate;
    const long long iterations = (long long)(kSeconds * kRate / block);
    const double compute = s.computeFrames;

    Result r;
    double t = 0.0;
    long long capApp = 0;
    long long playApp = !paced ? s.ring : s.primeToGate ? gate : 2 * block;
    auto capHw = [&](double at) { return (long long)std::floor(at * capRate / period) * period; };
    auto playHw = [&](double at) { return (long long)std::floor((at * playRate + s.playPhaseFrames) / period) * period; };
    auto availCap = [&]() { return capHw(t) - capApp; };
    auto fillNow = [&]() { return playApp - playHw(t); };

    bool singleDone = false;
    double nextResidual = kResidualEverySeconds;
    bool residualBigDone = false;
    for (long long it = 0; it < iterations; ++it) {
        bool xrunThisBlock = false;
        if (s.stalls == Stalls::Single && !singleDone && t >= kResidualBigAtSeconds * kRate) {
            singleDone = true;
            t += kSingleMs * kRate / 1000.0;
        }
        if (s.stalls == Stalls::Residual && t >= nextResidual * kRate) {
            const bool big = !residualBigDone && t >= kResidualBigAtSeconds * kRate;
            residualBigDone = residualBigDone || big;
            t += (big ? kResidualBigMs : kResidualMinMs + (kResidualMaxMs - kResidualMinMs) * unit(rng)) * kRate / 1000.0;
            nextResidual += kResidualEverySeconds;
        }
        const bool stallsOn = s.stalls != Stalls::Burst || t < kBurstSeconds * kRate;
        if (stallsOn && unit(rng) < stallProbability) t += stallLengthMs(s.stalls, rng) * kRate / 1000.0;
        int pacedFrames = 0;
        for (int attempt = 0; paced && attempt < kPacingAttempts; ++attempt) {
            const int wait = aloop::playbackWaitFrames((int)fillNow(), gate, period);
            if (wait == 0) break;
            t += wait + s.sleepOvershootFrames;
            pacedFrames += wait;
        }
        const int lateFrames = aloop::captureLateFrames((int)availCap(), block, period, pacedFrames);
        const int room = aloop::playbackRoomFrames((int)fillNow(), gate);
        const int excess = paced ? aloop::captureDiscardFrames((int)availCap(), block, period, room) : 0;
        if (excess > 0) {
            capApp += excess;
            r.discardedFrames += excess;
            r.discardEvents++;
        }
        if (availCap() >= s.ring) {
            r.capXruns++;
            if (t < kEarlySeconds * kRate) r.earlyXruns++;
            capApp = capHw(t);
            servo.reset();
            xrunThisBlock = true;
        }
        const int drop = paced ? servo.captureDrop() : 0;
        const long long need = block + drop;
        while (availCap() < need) t += period;
        capApp += need;
        const int capBacklog = (int)availCap();

        const int fillBeforeWrite = (int)fillNow();
        if (fillBeforeWrite > r.maxFillAtWrite) r.maxFillAtWrite = fillBeforeWrite;
        if (fillBeforeWrite > gate) r.fillOverGate++;
        const bool insert = paced && servo.playbackInsert() > 0;
        const int n = insert ? block + 1 : block;
        if (fillNow() < 0) {
            r.playXruns++;
            if (t < kEarlySeconds * kRate) r.earlyXruns++;
            if (!paced) {
                const int overflow = aloop::ringOverflowFrames(s.ring, block, (int)availCap());
                capApp += overflow;
                r.discardedFrames += overflow;
            }
            playApp = playHw(t) + (!paced ? aloop::ringRefillFrames(s.ring, block, (int)availCap()) : s.adaptive ? gate : block);
            servo.reset();
            xrunThisBlock = true;
        }
        while (s.ring - fillNow() < n) {
            r.writeWaits++;
            t += period;
        }
        playApp += n;
        if (s.adaptive && adaptiveGate.observe(lateFrames, xrunThisBlock)) {
            gate = adaptiveGate.gate();
            servo.setSetpoint(aloop::pacedSetpointFrames(gate, block));
        }
        r.gateSum += gate;
        r.gateBlocks++;
        r.maxGate = std::max(r.maxGate, gate);
        r.finalGate = gate;

        if (!xrunThisBlock) {
            servo.observe(capBacklog, fillBeforeWrite);
            const int minute = (int)(t / kRate / 60.0);
            if (minute < kMinutes) {
                r.minuteRoundTrip[minute] += (double)(capBacklog + fillBeforeWrite + block);
                r.minuteCount[minute]++;
            }
        }
        t += compute;
    }
    return r;
}

Settled settleFrom(const Result& r, int first) {
    double sum = 0.0;
    double lo = 1e18;
    double hi = -1e18;
    int n = 0;
    for (int m = first; m < kMinutes; ++m) {
        if (r.minuteCount[m] == 0) continue;
        const double mean = r.minuteRoundTrip[m] / r.minuteCount[m];
        sum += mean;
        lo = std::min(lo, mean);
        hi = std::max(hi, mean);
        ++n;
    }
    if (n == 0) return Settled{0.0, 0.0, 0.0};
    return Settled{sum / n, lo, hi};
}

Settled settle(const Result& r) { return settleFrom(r, (int)(kSettleSeconds / 60.0)); }

void report(const char* tag, int gate, int setpoint, int compute, const char* drift, Stalls stalls, const Result& r, const Settled& st, const char* verdict) {
    std::printf("%-6s gate %3d sp %4d c%2d %-18s %-9s xruns play %3lld cap %3lld (first 60 s %3lld) | discards %3lld %6lld fr | fill max %4d | rt %6.1f [%5.0f..%5.0f] | %s\n",
                tag, gate, setpoint, compute, drift, stalls == Stalls::Histogram ? "histogram" : "stress",
                r.playXruns, r.capXruns, r.earlyXruns, r.discardEvents, r.discardedFrames,
                r.maxFillAtWrite, st.mean, st.min, st.max, verdict);
}


bool twoPeriodRingsKeepTheirMargin() {
    constexpr int kBlocks[] = {32, 64, 128, 256, 512};
    constexpr int kMargins[] = {64, 192, 640};
    bool all = true;
    for (const int block : kBlocks) {
        for (const int margin : kMargins) {
            Scenario s{margin, block / 4, kDrifts[0], Stalls::None, true, true, 2 * block};
            s.block = s.period = block;
            const Settled quiet = settleFrom(run(s, 11000u), 0);
            s.stalls = Stalls::Burst;
            const Result storm = run(s, 11000u);
            const Settled during = settleFrom(storm, 0), after = settleFrom(storm, (int)(kBurstSeconds / 60.0) + 1);
            const int start = aloop::playbackGateFrames(s.ring, block, margin);
            const bool kept = storm.maxGate == start && storm.finalGate == start;
            const bool steady = during.max <= quiet.max + 0.5 && std::fabs(after.mean - quiet.mean) <= 0.5;
            std::printf("two periods of %3d, margin %3d: starts at %3d, highest %3d after %5lld dropouts; round trip %.1f quiet, at most %.1f in the storm, %.1f after it: %s\n",
                        block, margin, start, storm.maxGate, storm.playXruns + storm.capXruns, quiet.mean, during.max, after.mean, kept && steady ? "constant" : "CHANGED");
            all = all && kept && steady && storm.playXruns + storm.capXruns > 0;
        }
    }
    return all;
}

}

int main(int argc, char** argv) {
    const bool primeToGate = !(argc > 1 && std::strcmp(argv[1], "asis") == 0);
    constexpr int kGates[] = {192, 704, 832, 896, 960};
    constexpr int kComputes[] = {16, 32};
    constexpr int kGateCount = (int)(sizeof kGates / sizeof kGates[0]);
    constexpr int kComputeCount = (int)(sizeof kComputes / sizeof kComputes[0]);
    constexpr int kDriftCount = (int)(sizeof kDrifts / sizeof kDrifts[0]);
    const int shipped = aloop::kPlaybackGateFrames;
    std::printf("playback pacing sweep (%s): ring %d, period %d, block %d, %.0f s per run; board stalls %.2f/s >=5 ms (bulk 5-10 ms, tail 13.8 ms); latency budget %.0f frames\n",
                primeToGate ? "fill primed to gate" : "fill primed 2 blocks, as coded",
                kRing, kPeriod, kBlock, kSeconds, kStallsPerSecond, kLatencyBudgetFrames);
    long long bestTotal = -1;
    long long fixedCeilingTotal = -1;
    int best = 0;
    long long shippedTotal = -1;
    long long shippedWorst = 0;
    bool shippedRtOk = false;
    double shippedRt = 0.0;
    for (int gi = 0; gi < kGateCount; ++gi) {
        const int gate = kGates[gi];
        const int setpoint = aloop::pacedSetpointFrames(gate, kBlock);
        long long worstRun = 0;
        long long totalXruns = 0;
        long long totalDiscard = 0;
        double worstRt = 0.0;
        for (int ci = 0; ci < kComputeCount; ++ci) {
            for (int di = 0; di < kDriftCount; ++di) {
                const Scenario s{gate, kComputes[ci], kDrifts[di], Stalls::Histogram, primeToGate};
                const Result r = run(s, 1000u + (unsigned)(gi * 100 + ci * 10 + di));
                const Settled st = settle(r);
                const long long xruns = r.playXruns + r.capXruns;
                worstRun = std::max(worstRun, xruns);
                totalXruns += xruns;
                totalDiscard += r.discardedFrames;
                worstRt = std::max(worstRt, st.max);
                report("hist", gate, setpoint, kComputes[ci], kDrifts[di].label, s.stalls, r, st, xruns <= kXrunBudget ? "hold" : "MISS");
            }
        }
        std::printf("gate %d: total %lld xruns over %d runs, worst run %lld, discards %lld frames, worst settled round trip %.0f frames (%.1f ms)\n",
                    gate, totalXruns, kComputeCount * kDriftCount, worstRun, totalDiscard, worstRt, worstRt * 1000.0 / kRate);
        if (bestTotal < 0 || totalXruns < bestTotal) {
            bestTotal = totalXruns;
            best = gate;
        }
        if (gate == aloop::kPlaybackGateCeilingFrames) fixedCeilingTotal = totalXruns;
        if (gate == shipped) {
            shippedTotal = totalXruns;
            shippedWorst = worstRun;
            shippedRt = worstRt;
            shippedRtOk = worstRt <= kLatencyBudgetFrames;
        }
    }
    for (int gi = 0; gi < kGateCount; ++gi) {
        const int gate = kGates[gi];
        const Scenario s{gate, 32, kDrifts[0], Stalls::Stress, primeToGate};
        const Result r = run(s, 5000u + (unsigned)gi);
        const Settled st = settle(r);
        const long long xruns = r.playXruns + r.capXruns;
        report("stress", gate, aloop::pacedSetpointFrames(gate, kBlock), 32, kDrifts[0].label, s.stalls, r, st, xruns <= kXrunBudget ? "hold" : "info-miss");
    }
    long long adaptiveTotal = 0;
    long long adaptiveWorst = 0;
    double adaptiveGateMean = 0.0;
    int adaptiveRuns = 0;
    for (int ci = 0; ci < kComputeCount; ++ci) {
        for (int di = 0; di < kDriftCount; ++di) {
            const Scenario s{shipped, kComputes[ci], kDrifts[di], Stalls::Histogram, primeToGate, true};
            const Result r = run(s, 7000u + (unsigned)(ci * 10 + di));
            const Settled st = settle(r);
            const long long xruns = r.playXruns + r.capXruns;
            adaptiveTotal += xruns;
            adaptiveWorst = std::max(adaptiveWorst, xruns);
            adaptiveGateMean += r.gateSum / (double)r.gateBlocks;
            ++adaptiveRuns;
            report("adapt", r.maxGate, aloop::pacedSetpointFrames(r.maxGate, kBlock), kComputes[ci], kDrifts[di].label, s.stalls, r, st, xruns <= kXrunBudget ? "hold" : "MISS");
        }
    }
    adaptiveGateMean /= adaptiveRuns;
    double lightWorstRt = 0.0;
    int lightMaxGate = 0;
    for (int di = 0; di < kDriftCount; ++di) {
        const Scenario s{shipped, 16, kDrifts[di], Stalls::Light, primeToGate, true};
        const Result r = run(s, 8000u + (unsigned)di);
        const Settled st = settle(r);
        lightWorstRt = std::max(lightWorstRt, st.max);
        lightMaxGate = std::max(lightMaxGate, r.maxGate);
    }
    const Scenario burst{shipped, 32, kDrifts[0], Stalls::Burst, primeToGate, true};
    const Result burstRun = run(burst, 9000u);
    const Settled burstTail = settleFrom(burstRun, kMinutes - 5);
    const Scenario residual{shipped, 16, kDrifts[0], Stalls::Residual, primeToGate, true};
    const Result residualRun = run(residual, 9500u);
    const Settled residualTail = settleFrom(residualRun, kMinutes - 5);
    const int residualLate = aloop::captureLateFrames((int)(kResidualMaxMs * kRate / 1000.0) + residual.computeFrames + kPeriod - 1, kBlock, kPeriod, 0);
    const int residualCover = aloop::AdaptivePlaybackGate(shipped, aloop::kPlaybackGateCeilingFrames, kPeriod, kRate / kBlock).coverFrames(residualLate);
    const bool residualDecayed = residualRun.maxGate > shipped && residualRun.maxGate <= residualCover && residualRun.finalGate <= residualCover;
    long long singleWorst = 0;
    int singleMaxGate = 0;
    double singleRt = 0.0;
    for (int di = 0; di < kDriftCount; ++di) {
        const Result r = run(Scenario{shipped, 16, kDrifts[di], Stalls::Single, primeToGate, true}, 9700u + (unsigned)di);
        singleWorst = std::max(singleWorst, r.playXruns + r.capXruns);
        singleMaxGate = std::max(singleMaxGate, r.maxGate);
        singleRt = std::max(singleRt, settleFrom(r, 2).max);
    }
    const bool singleCostsOnlyItself = singleWorst <= 1 && singleMaxGate == shipped && singleRt <= kLatencyBudgetFrames;
    const bool adaptiveNearCeiling = fixedCeilingTotal >= 0 && adaptiveTotal <= 2 * fixedCeilingTotal;
    const bool lightAtFloor = lightMaxGate == shipped && lightWorstRt <= kLatencyBudgetFrames;
    const bool burstDecayed = burstRun.finalGate == shipped && burstTail.max <= kLatencyBudgetFrames;
    std::printf("adaptive gate, one %.0f ms stall in %.0f s: max gate %d, worst minute from then on %.0f frames, xruns %lld: %s\n",
                kSingleMs, kSeconds, singleMaxGate, singleRt, singleWorst, singleCostsOnlyItself ? "costs only its own dropout" : "COSTS MORE THAN ITS OWN DROPOUT");
    std::printf("adaptive gate, KO2 stall histogram: total %lld xruns over %d runs (fixed %d: %lld), worst run %lld, mean gate %.0f frames (%.1f ms): %s\n",
                adaptiveTotal, adaptiveRuns, aloop::kPlaybackGateCeilingFrames, fixedCeilingTotal, adaptiveWorst, adaptiveGateMean, adaptiveGateMean * 1000.0 / kRate,
                adaptiveNearCeiling ? "within 2x of the fixed ceiling" : "NOT within 2x of the fixed ceiling");
    std::printf("adaptive gate, Pi 5 pattern (%.1f/s jitter of %.1f-%.1f ms): max gate %d, worst settled round trip %.0f frames (%.2f ms): %s\n",
                kLightPerSecond, kLightMinMs, kLightMaxMs, lightMaxGate, lightWorstRt, lightWorstRt * 1000.0 / kRate, lightAtFloor ? "stays at the floor" : "LEFT THE FLOOR");
    std::printf("adaptive gate, stalls for %.0f s then none: max gate %d, final gate %d, last 5 min round trip %.0f..%.0f frames: %s\n",
                kBurstSeconds, burstRun.maxGate, burstRun.finalGate, burstTail.min, burstTail.max, burstDecayed ? "decayed to the floor" : "DID NOT DECAY");
    std::printf("adaptive gate, one %.0f ms stall, then %.1f-%.1f ms every %.0f s: max gate %d, final gate %d (cover needs %d), last 5 min round trip %.0f..%.0f frames, xruns %lld: %s\n",
                kResidualBigMs, kResidualMinMs, kResidualMaxMs, kResidualEverySeconds, residualRun.maxGate, residualRun.finalGate, residualCover,
                residualTail.min, residualTail.max, residualRun.playXruns + residualRun.capXruns, residualDecayed ? "came back down" : "STUCK HIGH");
    long long shortRingXruns = 0;
    long long shortRingPacedXruns = 0;
    double shortRingRt = 0.0;
    for (int phase = 0; phase < kPeriod; phase += 16) {
        for (const int compute : kComputes) {
            Scenario s{shipped, compute, kDrifts[0], Stalls::None, primeToGate, true, kShortRing};
            s.playPhaseFrames = phase;
            s.sleepOvershootFrames = kSleepOvershootFrames;
            const Result held = run(s, 9900u);
            shortRingXruns += held.playXruns + held.capXruns;
            shortRingRt = std::max(shortRingRt, settle(held).max);
            s.alwaysPaced = true;
            const Result forced = run(s, 9900u);
            shortRingPacedXruns += forced.playXruns + forced.capXruns;
        }
    }
    const bool shortRingClean = shortRingXruns == 0 && shortRingRt <= kShortRing && shortRingPacedXruns > 0;
    std::printf("two periods of %d frames, a %.0f-frame sleep overshoot: %lld xruns held by the ring, worst round trip %.0f frames; %lld when paced: %s\n",
                kPeriod, kSleepOvershootFrames, shortRingXruns, shortRingRt, shortRingPacedXruns, shortRingClean ? "clean" : "NOT CLEAN");
    const bool twoPeriodsKept = twoPeriodRingsKeepTheirMargin();
    const bool zeroMet = shippedWorst <= kXrunBudget;
    const bool shippedBest = shipped == best;
    std::printf("best measured gate: %d (total %lld xruns)\n", best, bestTotal);
    std::printf("shipped gate %d: total %lld xruns, worst run %lld, worst settled round trip %.0f frames (%.2f ms), within the %.0f-frame latency budget: %s\n",
                shipped, shippedTotal, shippedWorst, shippedRt, shippedRt * 1000.0 / kRate, kLatencyBudgetFrames, shippedRtOk ? "yes" : "no");
    std::printf("zero-xrun budget (<= %lld per 900 s in every run): %s\n", kXrunBudget, zeroMet ? "MET" : "NOT MET");
    std::printf("shipped gate is the fewest-xrun gate of the sweep: %s\n", shippedBest ? "yes" : "no");
    return (twoPeriodsKept && shortRingClean && shippedRtOk && adaptiveNearCeiling && singleCostsOnlyItself && lightAtFloor && burstDecayed && residualDecayed) ? 0 : 1;
}

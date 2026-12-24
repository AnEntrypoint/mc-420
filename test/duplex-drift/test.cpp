#include "../../src/dsp/duplex_servo.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr double kCapRing = 1024.0;
constexpr double kPlayRing = 1024.0;
constexpr double kSeconds = 900.0;
constexpr double kMinuteSeconds = 60.0;
constexpr double kSettleSeconds = 180.0;
constexpr int kWindowBlocks = 750;
constexpr double kSlowClock = 0.0001;
constexpr double kLatenessSeconds = 0.004;
constexpr int kBudgetMs = 4;
constexpr int kPlateauTolerance = 3;

struct Rng {
    uint64_t s;
    double uniform() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return (double)(s >> 11) / 9007199254740992.0;
    }
};

struct Scenario {
    const char* label;
    double capRatio;
    double playRatio;
    bool servo;
    double primeFrames;
    double maxStallSeconds;
    int setpointFrames;
};

struct Result {
    std::vector<double> minutes;
    long overruns = 0;
    long underruns = 0;
    double plateau = 0.0;
    double capMean = 0.0;
    double playMean = 0.0;
};

int setpointFor(int budgetMs) { return kBlock + (int)(kRate * budgetMs / 1000); }

Result simulate(const Scenario& sc) {
    Result out;
    aloop::DuplexRateServo servo(kBlock, kWindowBlocks, sc.setpointFrames);
    Rng rng{0x9e3779b97f4a7c15ULL};
    double tau = 0.0;
    double capRead = 0.0;
    double playWritten = sc.primeFrames;
    double nextStall = 0.5 + 1.5 * rng.uniform();
    double minuteSum = 0.0;
    long minuteBlocks = 0;
    double settleSum = 0.0, settleCap = 0.0, settlePlay = 0.0;
    long settleBlocks = 0;
    double minuteEnd = kMinuteSeconds;
    auto capProduced = [&](double t) { return sc.capRatio * kRate * t; };
    auto playConsumed = [&](double t) { return sc.playRatio * kRate * t; };
    auto readCapture = [&](int count) {
        double backlog = capProduced(tau) - capRead;
        if (backlog > kCapRing) {
            out.overruns++;
            capRead = capProduced(tau);
            backlog = 0.0;
            servo.reset();
        }
        if (backlog < count) tau += (count - backlog) / (sc.capRatio * kRate);
        capRead += count;
        const double after = capProduced(tau) - capRead;
        return after > 0.0 ? (int)(after + 0.5) : 0;
    };
    auto writePlayback = [&](int count) {
        const double queued = playWritten - playConsumed(tau);
        if (queued + count > kPlayRing) tau += (queued + count - kPlayRing) / (sc.playRatio * kRate);
        playWritten += count;
    };
    while (tau < kSeconds) {
        if (sc.maxStallSeconds > 0.0 && tau >= nextStall) {
            tau += sc.maxStallSeconds * rng.uniform();
            nextStall = tau + 0.5 + 1.5 * rng.uniform();
        }
        const int drop = sc.servo ? servo.captureDrop() : 0;
        if (drop > 0) readCapture(drop);
        const int capDelay = readCapture(kBlock);
        double queued = playWritten - playConsumed(tau);
        if (queued < 0.0) {
            out.underruns++;
            playWritten = playConsumed(tau);
            queued = 0.0;
            servo.reset();
        }
        const int playDelay = (int)(queued + 0.5);
        const int insert = sc.servo ? servo.playbackInsert() : 0;
        if (insert > 0) writePlayback(insert);
        writePlayback(kBlock);
        if (sc.servo) servo.observe(capDelay, playDelay);
        const double rt = (double)(capDelay + playDelay + kBlock);
        minuteSum += rt;
        minuteBlocks++;
        if (tau >= kSettleSeconds) {
            settleSum += rt;
            settleCap += capDelay;
            settlePlay += playDelay;
            settleBlocks++;
        }
        if (tau >= minuteEnd) {
            out.minutes.push_back(minuteSum / (double)minuteBlocks);
            minuteSum = 0.0;
            minuteBlocks = 0;
            minuteEnd += kMinuteSeconds;
        }
    }
    if (settleBlocks > 0) {
        out.plateau = settleSum / (double)settleBlocks;
        out.capMean = settleCap / (double)settleBlocks;
        out.playMean = settlePlay / (double)settleBlocks;
    }
    return out;
}

void report(const Scenario& sc, const Result& r) {
    printf("duplex-drift: %s:", sc.label);
    for (double m : r.minutes) printf(" %.0f", m);
    printf(" samples per minute; plateau %.0f (capture %.0f, playback %.0f); overruns %ld underruns %ld\n",
           r.plateau, r.capMean, r.playMean, r.overruns, r.underruns);
}

bool plateauAt(const Result& r, int target) {
    return r.plateau >= target - kPlateauTolerance && r.plateau <= target + kPlateauTolerance;
}

}

int main() {
    const int setpoint = setpointFor(kBudgetMs);
    const Scenario control = {"100 ppm playback slow, no servo, prime 256", 1.0, 1.0 - kSlowClock, false, 256.0, 0.0, setpoint};
    const Scenario steady = {"100 ppm playback slow, servo, prime 256", 1.0, 1.0 - kSlowClock, true, 256.0, 0.0, setpoint};
    const Scenario highPrime = {"100 ppm playback slow, servo, prime 1024", 1.0, 1.0 - kSlowClock, true, 1024.0, 0.0, setpoint};
    const Scenario stalled = {"100 ppm playback slow, servo, prime 256, stalls to 4 ms", 1.0, 1.0 - kSlowClock, true, 256.0, kLatenessSeconds, setpoint};
    const Scenario stalledHigh = {"100 ppm playback slow, servo, prime 1024, stalls to 4 ms", 1.0, 1.0 - kSlowClock, true, 1024.0, kLatenessSeconds, setpoint};
    const Scenario captureSlow = {"100 ppm capture slow, servo, prime 256", 1.0 - kSlowClock, 1.0, true, 256.0, 0.0, setpoint};
    const Scenario budgets[] = {
        {"stalls to 4 ms, budget 2 ms", 1.0, 1.0 - kSlowClock, true, 256.0, kLatenessSeconds, setpointFor(2)},
        {"stalls to 4 ms, budget 3 ms", 1.0, 1.0 - kSlowClock, true, 256.0, kLatenessSeconds, setpointFor(3)},
        {"stalls to 4 ms, budget 4 ms", 1.0, 1.0 - kSlowClock, true, 256.0, kLatenessSeconds, setpointFor(4)},
        {"stalls to 4 ms, budget 6 ms", 1.0, 1.0 - kSlowClock, true, 256.0, kLatenessSeconds, setpointFor(6)}
    };

    const Result rControl = simulate(control);
    const Result rSteady = simulate(steady);
    const Result rHigh = simulate(highPrime);
    const Result rStalled = simulate(stalled);
    const Result rStalledHigh = simulate(stalledHigh);
    const Result rCapture = simulate(captureSlow);
    report(control, rControl);
    report(steady, rSteady);
    report(highPrime, rHigh);
    report(stalled, rStalled);
    report(stalledHigh, rStalledHigh);
    report(captureSlow, rCapture);

    Result rBudget[4];
    for (int i = 0; i < 4; i++) {
        rBudget[i] = simulate(budgets[i]);
        report(budgets[i], rBudget[i]);
    }

    const bool grows = rControl.overruns > 0 && rControl.minutes.back() > rControl.minutes.front() + 500.0;
    const bool steadyOk = plateauAt(rSteady, setpoint) && rSteady.overruns == 0 && rSteady.underruns == 0;
    const bool highOk = plateauAt(rHigh, setpoint) && rHigh.overruns == 0 && rHigh.underruns == 0;
    const bool stalledOk = plateauAt(rStalled, setpoint) && rStalled.overruns == 0 && rStalled.underruns == 0;
    const bool stalledHighOk = plateauAt(rStalledHigh, setpoint) && rStalledHigh.overruns == 0 && rStalledHigh.underruns == 0;
    const bool captureOk = plateauAt(rCapture, setpoint) && rCapture.overruns == 0 && rCapture.underruns == 0;
    const bool budgetOk = rBudget[2].underruns == 0 && rBudget[0].underruns > 0;
    printf("duplex-drift: no servo grows and overruns: %s\n", grows ? "yes" : "no");
    printf("duplex-drift: servo plateau %d +-%d, zero xruns, prime 256: %s\n", setpoint, kPlateauTolerance, steadyOk ? "yes" : "no");
    printf("duplex-drift: servo plateau %d +-%d, zero xruns, prime 1024: %s\n", setpoint, kPlateauTolerance, highOk ? "yes" : "no");
    printf("duplex-drift: servo plateau %d +-%d, zero xruns, stalls to 4 ms: %s\n", setpoint, kPlateauTolerance, stalledOk ? "yes" : "no");
    printf("duplex-drift: servo plateau %d +-%d, zero xruns, prime 1024, stalls to 4 ms: %s\n", setpoint, kPlateauTolerance, stalledHighOk ? "yes" : "no");
    printf("duplex-drift: servo plateau %d +-%d, zero xruns, capture slow: %s\n", setpoint, kPlateauTolerance, captureOk ? "yes" : "no");
    printf("duplex-drift: budget 2 ms underruns under 4 ms stalls, budget 4 ms zero: %s\n", budgetOk ? "yes" : "no");
    const bool ok = grows && steadyOk && highOk && stalledOk && stalledHighOk && captureOk && budgetOk;
    printf("duplex-drift: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

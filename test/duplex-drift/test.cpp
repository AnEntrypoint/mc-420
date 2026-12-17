#include "../../src/dsp/duplex_servo.h"

#include <cstdio>
#include <vector>

namespace {

constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr double kCapRing = 1024.0;
constexpr double kPlayRing = 1024.0;
constexpr double kPrime = 256.0;
constexpr double kSeconds = 900.0;
constexpr int kWindowBlocks = 750;
constexpr double kReportSeconds = 60.0;
constexpr double kSettleSeconds = 120.0;
constexpr double kSlowClock = 0.0001;

struct Trace {
    long overruns = 0;
    long underruns = 0;
    std::vector<double> windows;
    double settledSpread = 0.0;
};

Trace simulate(double capRatio, double playRatio, bool servoOn) {
    Trace tr;
    aloop::DuplexRateServo servo(kBlock, kWindowBlocks);
    double tau = 0.0;
    double capRead = 0.0;
    double playWritten = kPrime;
    double sum = 0.0;
    long n = 0;
    double windowEnd = kReportSeconds;
    auto capProduced = [&](double t) { return capRatio * kRate * t; };
    auto playConsumed = [&](double t) { return playRatio * kRate * t; };
    auto readCapture = [&](int count) {
        double backlog = capProduced(tau) - capRead;
        if (backlog > kCapRing) {
            tr.overruns++;
            capRead = capProduced(tau);
            backlog = 0.0;
        }
        if (backlog < count) tau += (count - backlog) / (capRatio * kRate);
        capRead += count;
        const double after = capProduced(tau) - capRead;
        return after > 0.0 ? (int)(after + 0.5) : 0;
    };
    auto writePlayback = [&](int count) {
        const double queued = playWritten - playConsumed(tau);
        if (queued + count > kPlayRing) tau += (queued + count - kPlayRing) / (playRatio * kRate);
        playWritten += count;
    };
    while (tau < kSeconds) {
        const int drop = servoOn ? servo.captureDrop() : 0;
        if (drop > 0) readCapture(drop);
        const int capDelay = readCapture(kBlock);
        double queued = playWritten - playConsumed(tau);
        if (queued < 0.0) {
            tr.underruns++;
            playWritten = playConsumed(tau);
            queued = 0.0;
        }
        const int playDelay = (int)(queued + 0.5);
        const int insert = servoOn ? servo.playbackInsert() : 0;
        if (insert > 0) writePlayback(insert);
        writePlayback(kBlock);
        if (servoOn) servo.observe(capDelay, playDelay);
        sum += (double)(capDelay + playDelay + kBlock);
        n++;
        if (tau >= windowEnd) {
            tr.windows.push_back(sum / (double)n);
            sum = 0.0;
            n = 0;
            windowEnd += kReportSeconds;
        }
    }
    double lo = 1e300, hi = -1e300;
    for (size_t i = 0; i < tr.windows.size(); i++) {
        if ((double)i * kReportSeconds < kSettleSeconds) continue;
        const double w = tr.windows[i];
        if (w < lo) lo = w;
        if (w > hi) hi = w;
    }
    tr.settledSpread = hi >= lo ? hi - lo : 0.0;
    return tr;
}

void report(const char* label, const Trace& t) {
    printf("duplex-drift: %s: round trip per minute", label);
    for (double w : t.windows) printf(" %.0f", w);
    printf(" samples; xruns overrun %ld underrun %ld; settled spread %.1f samples\n", t.overruns, t.underruns, t.settledSpread);
}

}

int main() {
    const Trace playFree = simulate(1.0, 1.0 - kSlowClock, false);
    const Trace playServo = simulate(1.0, 1.0 - kSlowClock, true);
    const Trace capFree = simulate(1.0 - kSlowClock, 1.0, false);
    const Trace capServo = simulate(1.0 - kSlowClock, 1.0, true);
    report("slow playback clock 100 ppm, no servo", playFree);
    report("slow playback clock 100 ppm, servo", playServo);
    report("slow capture clock 100 ppm, no servo", capFree);
    report("slow capture clock 100 ppm, servo", capServo);

    const bool driftReproduced = playFree.overruns > 0 && playFree.windows.back() > playFree.windows.front() + 500.0;
    const bool servoFlatPlay = playServo.overruns == 0 && playServo.underruns == 0 && playServo.settledSpread <= 8.0;
    const bool servoFlatCap = capServo.overruns == 0 && capServo.underruns == 0 && capServo.settledSpread <= 8.0;
    printf("duplex-drift: no servo grows and overruns: %s\n", driftReproduced ? "yes" : "no");
    printf("duplex-drift: servo flat, zero xruns, slow playback: %s\n", servoFlatPlay ? "yes" : "no");
    printf("duplex-drift: servo flat, zero xruns, slow capture: %s\n", servoFlatCap ? "yes" : "no");
    const bool ok = driftReproduced && servoFlatPlay && servoFlatCap;
    printf("duplex-drift: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

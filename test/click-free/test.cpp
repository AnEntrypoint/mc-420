#include "../../src/dsp/duplex_servo.h"
#include "../../src/dsp/seam_correction.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr double kAmp = 0.5;
constexpr int kBlocks = 45000;
constexpr double kPlayRing = 1024.0;
constexpr double kSlowClock = 0.0001;
constexpr double kLatenessSeconds = 0.004;
constexpr int kSetpoint = 256;
constexpr int kWindowBlocks = 750;
constexpr int kXrunPeriodBlocks = 90;
constexpr long kXrunLossMin = 48;
constexpr double kXrunLossSpan = 160.0;
constexpr int kLateSynthPeriodBlocks = 70;
constexpr double kServoBound = 1.05;
constexpr double kFadeSlack = 0.02;

struct Rng {
    uint64_t s;
    double uniform() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return (double)(s >> 11) / 9007199254740992.0;
    }
};

struct Schedule {
    std::vector<int> drop;
    std::vector<int> insert;
    long underruns = 0;
};

Schedule runRingModel(bool captureSlow) {
    Schedule sc;
    sc.drop.assign(kBlocks, 0);
    sc.insert.assign(kBlocks, 0);
    aloop::DuplexRateServo servo(kBlock, kWindowBlocks, kSetpoint);
    Rng rng{0x9e3779b97f4a7c15ULL};
    double tau = 0.0, capRead = 0.0, playWritten = 256.0;
    double nextStall = 0.5 + 1.5 * rng.uniform();
    const double capRate = captureSlow ? (1.0 - kSlowClock) * kRate : kRate;
    const double playRate = captureSlow ? kRate : (1.0 - kSlowClock) * kRate;
    auto playConsumed = [&](double t) { return playRate * t; };
    auto readCapture = [&](int count) {
        const double backlog = capRate * tau - capRead;
        if (backlog < count) tau += (count - backlog) / capRate;
        capRead += count;
        const double after = capRate * tau - capRead;
        return after > 0.0 ? (int)(after + 0.5) : 0;
    };
    auto writePlayback = [&](int count) {
        const double queued = playWritten - playConsumed(tau);
        if (queued + count > kPlayRing) tau += (queued + count - kPlayRing) / playRate;
        playWritten += count;
    };
    for (int b = 0; b < kBlocks; b++) {
        if (tau >= nextStall) {
            tau += kLatenessSeconds * rng.uniform();
            nextStall = tau + 0.5 + 1.5 * rng.uniform();
        }
        const int drop = servo.captureDrop();
        if (drop > 0) readCapture(drop);
        const int capDelay = readCapture(kBlock);
        double queued = playWritten - playConsumed(tau);
        if (queued < 0.0) {
            sc.underruns++;
            playWritten = playConsumed(tau);
            queued = 0.0;
            servo.reset();
        }
        const int playDelay = (int)(queued + 0.5);
        const int insert = servo.playbackInsert();
        if (insert > 0) writePlayback(insert);
        writePlayback(kBlock);
        servo.observe(capDelay, playDelay);
        sc.drop[b] = drop;
        sc.insert[b] = insert;
    }
    return sc;
}

double tone(double f, long n) { return kAmp * std::sin(2.0 * kPi * f * (double)n / kRate); }

void readTone(double f, long& p, float* out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = (float)tone(f, p + i);
    p += frames;
}

double steadyStep(double f) { return 2.0 * kAmp * std::sin(kPi * f / kRate); }

double fadeBound(double f) {
    const double w = 2.0 * kPi * f / kRate;
    return std::sqrt(1.0 + 1.0 / std::pow(w * kBlock, 2.0));
}

double maxJump(const std::vector<float>& y) {
    double m = 0.0;
    for (size_t i = 1; i < y.size(); i++) m = std::max(m, std::fabs((double)y[i] - (double)y[i - 1]));
    return m;
}

std::vector<float> servoStream(double f, const Schedule& sc, bool seams) {
    std::vector<float> out;
    out.reserve((size_t)kBlocks * (kBlock + 2));
    long p = 0;
    float blk[kBlock];
    float wide[kBlock + 1];
    float seamOut[kBlock + 1];
    for (int b = 0; b < kBlocks; b++) {
        if (sc.drop[b]) {
            if (seams) {
                readTone(f, p, wide, kBlock + 1);
                aloop::dropFrameSeam(wide, blk, kBlock, 1);
            } else {
                p += 1;
                readTone(f, p, blk, kBlock);
            }
        } else {
            readTone(f, p, blk, kBlock);
        }
        if (sc.insert[b]) {
            if (seams) {
                aloop::insertFrameSeam(blk, seamOut, kBlock, 1);
                out.insert(out.end(), seamOut, seamOut + kBlock + 1);
            } else {
                out.push_back(0.0f);
                out.insert(out.end(), blk, blk + kBlock);
            }
        } else {
            out.insert(out.end(), blk, blk + kBlock);
        }
    }
    return out;
}

std::vector<float> xrunStream(double f, bool seams) {
    std::vector<float> out;
    long p = 0;
    Rng lossRng{0x2545f4914f6cdd1dULL};
    float blk[kBlock];
    float last[kBlock];
    bool haveLast = false;
    bool concealed = false;
    std::fill(last, last + kBlock, 0.0f);
    for (int b = 0; b < kBlocks; b++) {
        if (b > 0 && b % kXrunPeriodBlocks == 0) {
            p += kXrunLossMin + (long)(lossRng.uniform() * kXrunLossSpan);
            if (seams) {
                if (concealed) std::fill(blk, blk + kBlock, 0.0f);
                else aloop::concealMirror(blk, haveLast ? last : blk, kBlock, 1);
                concealed = true;
                out.insert(out.end(), blk, blk + kBlock);
            }
            continue;
        }
        readTone(f, p, blk, kBlock);
        if (seams && concealed) {
            aloop::fadeInCopy(blk, blk, kBlock, 1);
            concealed = false;
        }
        out.insert(out.end(), blk, blk + kBlock);
        std::copy(blk, blk + kBlock, last);
        haveLast = true;
    }
    return out;
}

std::vector<float> synthStream(double f) {
    std::vector<float> out;
    long p = 0;
    float blk[kBlock];
    float last[kBlock];
    bool concealed = false;
    bool haveLast = false;
    std::fill(last, last + kBlock, 0.0f);
    for (int b = 0; b < kBlocks; b++) {
        if (b > 0 && b % kLateSynthPeriodBlocks == 0) {
            p += kBlock;
            if (concealed) std::fill(blk, blk + kBlock, 0.0f);
            else aloop::concealMirror(blk, haveLast ? last : blk, kBlock, 1);
            concealed = true;
            out.insert(out.end(), blk, blk + kBlock);
            continue;
        }
        readTone(f, p, blk, kBlock);
        if (concealed) {
            aloop::fadeInCopy(blk, blk, kBlock, 1);
            concealed = false;
        }
        out.insert(out.end(), blk, blk + kBlock);
        std::copy(blk, blk + kBlock, last);
        haveLast = true;
    }
    return out;
}

}

int main() {
    const Schedule drops = runRingModel(false);
    const Schedule inserts = runRingModel(true);
    long dropCount = 0, insertCount = 0;
    for (int b = 0; b < kBlocks; b++) {
        dropCount += drops.drop[b];
        insertCount += inserts.insert[b];
    }
    printf("click-free: ring model %d blocks: playback slow drops %ld underruns %ld; capture slow inserts %ld underruns %ld (1 frame max per block)\n",
           kBlocks, dropCount, drops.underruns, insertCount, inserts.underruns);
    const double freqs[3] = {100.0, 1000.0, 5000.0};
    bool servoOk = true, fadeOk = true, baselineOk = true;
    for (double f : freqs) {
        const double step = steadyStep(f);
        const double bound = fadeBound(f);
        const double dropBefore = maxJump(servoStream(f, drops, false)) / step;
        const double dropAfter = maxJump(servoStream(f, drops, true)) / step;
        const double insertBefore = maxJump(servoStream(f, inserts, false)) / step;
        const double insertAfter = maxJump(servoStream(f, inserts, true)) / step;
        const double xrunBefore = maxJump(xrunStream(f, false)) / step;
        const double xrunAfter = maxJump(xrunStream(f, true)) / step;
        const double synthAfter = maxJump(synthStream(f)) / step;
        printf("click-free: %6.0f Hz steady step %.5f | drops before %.3f after %.3f | inserts before %.3f after %.3f | capture xrun before %.2f after %.3f | synth late after %.3f | fade bound %.3f\n",
               f, step, dropBefore, dropAfter, insertBefore, insertAfter, xrunBefore, xrunAfter, synthAfter, bound);
        if (dropAfter > kServoBound || insertAfter > kServoBound) servoOk = false;
        if (xrunAfter > bound + kFadeSlack || synthAfter > bound + kFadeSlack) fadeOk = false;
        if (f == 1000.0 && (dropBefore < 1.5 || insertBefore < 2.0 || xrunBefore < 2.0)) baselineOk = false;
    }
    printf("click-free: servo drops and inserts at most %.2f x steady step at 100 Hz, 1 kHz and 5 kHz: %s\n", kServoBound, servoOk ? "yes" : "no");
    printf("click-free: capture xrun and synth concealment within the fade bound: %s\n", fadeOk ? "yes" : "no");
    printf("click-free: pre-change seams exceed the step (control): %s\n", baselineOk ? "yes" : "no");
    printf("click-free: model underruns zero: %s\n", drops.underruns == 0 && inserts.underruns == 0 ? "yes" : "no");
    printf("click-free: inserts exercised: %s\n", insertCount > 0 ? "yes" : "no");
    const bool ok = servoOk && fadeOk && baselineOk && drops.underruns == 0 && inserts.underruns == 0 && insertCount > 0 && dropCount > 0;
    printf("click-free: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

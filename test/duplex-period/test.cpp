#include "../../src/dsp/duplex_servo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr double kRing = 1024.0;
constexpr int kBudgetMs = 4;
constexpr int kSetpoint = kBlock + (int)(kRate * kBudgetMs / 1000.0);
constexpr int kWindowBlocks = (int)(kRate / kBlock);
constexpr double kSeconds = 900.0;
constexpr double kMinuteSeconds = 60.0;
constexpr double kSettleSeconds = 180.0;
constexpr double kLongWaitSeconds = 0.004;
constexpr double kSlowClock = 1e-4;
constexpr double kPlateauTolerance = 3.0;

struct Scenario {
    const char* label;
    int periodFrames;
    double capSkew;
    double playSkew;
};

struct Result {
    std::vector<double> minutes;
    double plateau = 0.0;
    long capXruns = 0;
    long playXruns = 0;
    long longWaits = 0;
    double maxRt = 0.0;
};

class Sim {
public:
    explicit Sim(const Scenario& sc)
        : m_period(sc.periodFrames),
          m_capRate(kRate * (1.0 + sc.capSkew)),
          m_playRate(kRate * (1.0 + sc.playSkew)),
          m_prime(std::max(2, sc.periodFrames / kBlock) * kBlock),
          m_servo(kBlock, kWindowBlocks, kSetpoint) {}

    Result run() {
        m_W = m_prime;
        while (m_t < kSeconds) {
            const int drop = m_servo.captureDrop();
            double capDelay = 0.0;
            if (!readi(kBlock + drop, capDelay)) continue;
            const double playDelay = m_W - hp(m_t);
            const int insert = m_servo.playbackInsert();
            if (!writeBlock(kBlock + insert)) continue;
            m_servo.observe((int)capDelay, (int)playDelay);
            m_avg += 0.001 * (playDelay - m_avg);
            record(capDelay + playDelay + kBlock);
        }
        if (m_minuteN > 0) m_res.minutes.push_back(m_minuteSum / (double)m_minuteN);
        if (m_settleN > 0) m_res.plateau = m_settleSum / (double)m_settleN;
        return m_res;
    }

private:
    double hc(double t) const { return m_period * std::floor(m_capRate * t / m_period + 1e-9); }
    double nextCap(double t) const { return (std::floor(m_capRate * t / m_period + 1e-9) + 1.0) * m_period / m_capRate; }
    double hp(double t) const {
        const double c = m_playRate * (t - m_playStart);
        return c <= 0.0 ? 0.0 : m_period * std::floor(c / m_period + 1e-9);
    }
    double nextPlay(double t) const {
        return m_playStart + (std::floor(m_playRate * (t - m_playStart) / m_period + 1e-9) + 1.0) * m_period / m_playRate;
    }
    bool underran() const { return m_playRate * (m_t - m_playStart) > m_W + 1e-6; }

    bool readi(int req, double& capDelay) {
        const double start = m_t;
        if (hc(m_t) - m_Cr > kRing) { captureOverrun(); return false; }
        while (hc(m_t) - m_Cr < req) {
            m_t = nextCap(m_t);
            if (hc(m_t) - m_Cr > kRing) { captureOverrun(); return false; }
        }
        if (m_t - start > kLongWaitSeconds) m_res.longWaits++;
        m_Cr += req;
        capDelay = hc(m_t) - m_Cr;
        return true;
    }

    void captureOverrun() {
        m_res.capXruns++;
        m_Cr = hc(m_t);
        m_servo.reset();
    }

    bool writeBlock(int req) {
        if (underran()) { recover(req); return false; }
        while (kRing - (m_W - hp(m_t)) < req) {
            m_t = nextPlay(m_t);
            if (underran()) { recover(req); return false; }
        }
        m_W += req;
        return true;
    }

    void recover(int req) {
        m_res.playXruns++;
        m_servo.reset();
        m_playStart = m_t;
        m_W = 0.0;
        const double refill = m_avg < kBlock ? m_avg : (double)kBlock;
        if (refill > 0.0) m_W += (double)(int)(refill + 0.5);
        m_W += req;
    }

    void record(double rt) {
        m_minuteSum += rt;
        m_minuteN++;
        if (rt > m_res.maxRt) m_res.maxRt = rt;
        if (m_t >= kSettleSeconds) { m_settleSum += rt; m_settleN++; }
        if (m_t >= m_minuteEnd) {
            m_res.minutes.push_back(m_minuteSum / (double)m_minuteN);
            m_minuteSum = 0.0;
            m_minuteN = 0;
            m_minuteEnd += kMinuteSeconds;
        }
    }

    double m_period;
    double m_capRate;
    double m_playRate;
    int m_prime;
    aloop::DuplexRateServo m_servo;
    double m_t = 0.0;
    double m_Cr = 0.0;
    double m_W = 0.0;
    double m_playStart = 0.0;
    double m_avg = 0.0;
    double m_minuteEnd = kMinuteSeconds;
    double m_minuteSum = 0.0;
    long m_minuteN = 0;
    double m_settleSum = 0.0;
    long m_settleN = 0;
    Result m_res;
};

void report(const Scenario& sc, const Result& r) {
    std::printf("duplex-period: %s:", sc.label);
    for (double m : r.minutes) std::printf(" %.0f", m);
    std::printf(" samples per minute; plateau %.0f; capture xruns %ld, playback xruns %ld, readi waits over 4 ms %ld, max round trip %.0f\n",
                r.plateau, r.capXruns, r.playXruns, r.longWaits, r.maxRt);
}

bool holdsSetpoint(const Result& r) {
    return r.capXruns == 0 && r.playXruns == 0 && std::fabs(r.plateau - kSetpoint) <= kPlateauTolerance;
}

}

int main() {
    const Scenario holds[] = {
        {"period 64, ideal clocks", 64, 0.0, 0.0},
        {"period 64, playback 100 ppm slow", 64, 0.0, -kSlowClock},
        {"period 64, capture 100 ppm slow", 64, -kSlowClock, 0.0},
    };
    const Scenario controls[] = {
        {"control period 256, playback 100 ppm slow", 256, 0.0, -kSlowClock},
        {"control period 256, capture 100 ppm slow", 256, -kSlowClock, 0.0},
        {"control period 128, playback 100 ppm slow", 128, 0.0, -kSlowClock},
    };
    bool ok = true;
    for (const Scenario& sc : holds) {
        const Result r = Sim(sc).run();
        report(sc, r);
        const bool pass = holdsSetpoint(r);
        std::printf("duplex-period: %s holds %d with zero xruns: %s\n", sc.label, kSetpoint, pass ? "yes" : "no");
        ok = ok && pass;
    }
    for (const Scenario& sc : controls) {
        const Result r = Sim(sc).run();
        report(sc, r);
        const bool reproduces = r.capXruns + r.playXruns > 0;
        std::printf("duplex-period: %s underruns: %s\n", sc.label, reproduces ? "yes" : "no");
        ok = ok && reproduces;
    }
    std::printf("duplex-period: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

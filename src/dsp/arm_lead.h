#ifndef ALOOP_ARM_LEAD_H
#define ALOOP_ARM_LEAD_H

#include "loop_engine.h"
#include "looper_desk.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>

namespace aloop {

inline double microsOfClock(clockid_t clock) {
    timespec ts{};
    clock_gettime(clock, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

inline double monotonicMinusRawMicros() {
    const double rawBefore = microsOfClock(CLOCK_MONOTONIC_RAW);
    const double monotonic = microsOfClock(CLOCK_MONOTONIC);
    const double rawAfter = microsOfClock(CLOCK_MONOTONIC_RAW);
    return monotonic - (rawBefore + rawAfter) * 0.5;
}

inline long samplesFromMarkToPress(double markMonotonicMicros, int64_t pressRawMicros, double sampleRate) {
    if (!(markMonotonicMicros > 0.0) || pressRawMicros == 0) return 0;
    const double pressMonotonic = (double)pressRawMicros + monotonicMinusRawMicros();
    const double samples = (pressMonotonic - markMonotonicMicros) * sampleRate * 1e-6;
    const double reach = (double)LoopEngine::kArmLeadSamples;
    return std::lround(std::clamp(samples, -reach, reach));
}

class ArmLeads {
public:
    static constexpr int kLoopers = LooperDesk::kLoopers;

    struct Lead {
        int samples = 0;
        bool clamped = false;
    };

    static Lead leadOf(double recordFirstMicros, double pressMonotonicMicros, double sampleRate, int blockFrames) {
        const double exact = (recordFirstMicros - pressMonotonicMicros) * sampleRate * 1e-6;
        const double earliest = (double)LoopEngine::kArmLeadSamples;
        const double latest = -(double)(blockFrames - 1);
        Lead lead;
        lead.clamped = !(exact >= latest && exact <= earliest);
        lead.samples = (int)std::lround(std::clamp(std::isnan(exact) ? 0.0 : exact, latest, earliest));
        return lead;
    }

    static constexpr int kLongestHoldBackSamples = 1024;

    static bool pressedAfterBlock(double recordFirstMicros, double pressMonotonicMicros, double sampleRate, int blockFrames) {
        if (!(recordFirstMicros > 0.0)) return false;
        const double samplesPastFirst = (pressMonotonicMicros - recordFirstMicros) * sampleRate * 1e-6;
        return samplesPastFirst > (double)blockFrames - 0.5 && samplesPastFirst < (double)(blockFrames + kLongestHoldBackSamples);
    }

    template <class ClockOffset>
    void take(LooperDesk& desk, double recordFirstMicros, double sampleRate, int blockFrames, ClockOffset monotonicMinusRaw) {
        int64_t pressRaw[kLoopers];
        bool anyPress = false;
        for (int lp = 0; lp < kLoopers; lp++) {
            pressRaw[lp] = desk.takeArmPressMicros(lp);
            anyPress = anyPress || pressRaw[lp] != 0;
        }
        if (!anyPress || !(recordFirstMicros > 0.0)) return;
        const double offset = monotonicMinusRaw();
        for (int lp = 0; lp < kLoopers; lp++) {
            if (pressRaw[lp] == 0) continue;
            const Lead lead = leadOf(recordFirstMicros, (double)pressRaw[lp] + offset, sampleRate, blockFrames);
            m_samples[lp] = lead.samples;
            m_pending[lp] = true;
            m_last = lead.samples;
            noteHeard(FlightKind::ArmLead, lp, (uint32_t)lead.samples, lead.clamped ? 1u : 0u);
            m_clamped += lead.clamped ? 1 : 0;
        }
    }

    void take(LooperDesk& desk, double recordFirstMicros, double sampleRate, int blockFrames) {
        take(desk, recordFirstMicros, sampleRate, blockFrames, monotonicMinusRawMicros);
    }

    int pendingLead(int looper) const { return m_pending[looper] ? m_samples[looper] : 0; }

    void leadArms(LoopEngine& engine, double masterPhasePerSample) {
        for (int lp = 0; lp < kLoopers; lp++) {
            if (!m_pending[lp]) continue;
            engine.leadArm(lp, m_samples[lp], masterPhasePerSample);
            m_pending[lp] = false;
            m_samples[lp] = 0;
        }
    }

    int last() const { return m_last; }
    uint64_t clamped() const { return m_clamped; }

    static double phasePerSampleOf(const double* phase, int n, double masterLen) {
        if (n < 2 || !(masterLen > 0.0)) return 0.0;
        double span = phase[n - 1] - phase[0];
        if (span < 0.0) span += masterLen;
        return span / (double)(n - 1);
    }

private:
    int m_samples[kLoopers] = {};
    bool m_pending[kLoopers] = {};
    int m_last = 0;
    uint64_t m_clamped = 0;
};

}

#endif

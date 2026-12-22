#ifndef ALOOP_GROOVE_GATE_H
#define ALOOP_GROOVE_GATE_H

#include <cmath>
#include <cstdint>

#include "remembered_math.h"

namespace aloop {

inline double grooveWrapHalf(double d) {
    if (d > 0.5) return d - 1.0;
    if (d < -0.5) return d + 1.0;
    return d;
}

inline double grooveRaisedCosineOf(double x) {
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    return 0.5 - 0.5 * std::cos(3.14159265358979323846 * x);
}

inline bool isOddCell(double cellIndex) {
    return ((int64_t)cellIndex & 1) != 0;
}

class GrooveGateShape {
public:
    static constexpr double kDuty = 0.5;
    static constexpr double kDuckFloor = 0.12;
    static constexpr double kReleaseFrac = 0.18;
    static constexpr double kSwellRiseFrac = 0.7;

    GrooveGateShape(int mode, double ramp01)
        : m_mode(mode),
          m_ramp01(ramp01),
          m_perRamp(1.0 / ramp01),
          m_duckStart(1.0 - ramp01),
          m_perRecoveredFull(1.0 / (1.0 - std::exp(-(1.0 - ramp01) / kReleaseFrac))) {}

    float gain(double phase01) const {
        switch (m_mode) {
        case 1:
        case 2: {
            const double rise = grooveRaisedCosineOf(0.5 + grooveWrapHalf(phase01) * m_perRamp);
            const double fall = grooveRaisedCosineOf(0.5 - grooveWrapHalf(phase01 - kDuty) * m_perRamp);
            return (float)(rise < fall ? rise : fall);
        }
        case 3: {
            if (phase01 >= m_duckStart)
                return (float)(1.0 + (kDuckFloor - 1.0) * grooveRaisedCosineOf((phase01 - m_duckStart) * m_perRamp));
            const double recovered = 1.0 - std::exp(phase01 * kNegPerReleaseFrac);
            return (float)(kDuckFloor + (1.0 - kDuckFloor) * (recovered * m_perRecoveredFull));
        }
        case 4: {
            if (phase01 < kSwellRiseFrac) {
                const double x = phase01 * kPerSwellRise;
                return (float)(x * x * (3.0 - 2.0 * x));
            }
            const double x = (phase01 - kSwellRiseFrac) * kPerSwellFall;
            return (float)(1.0 - x * x * (3.0 - 2.0 * x));
        }
        default:
            return 1.0f;
        }
    }

private:
    static constexpr double kNegPerReleaseFrac = -1.0 / kReleaseFrac;
    static constexpr double kPerSwellRise = 1.0 / kSwellRiseFrac;
    static constexpr double kPerSwellFall = 1.0 / (1.0 - kSwellRiseFrac);

    int m_mode;
    double m_ramp01;
    double m_perRamp;
    double m_duckStart;
    double m_perRecoveredFull;
};

struct GrooveBlock {
    double phaseSamples;
    double phaseSlope;
    double beatLenSamples;
    double swingGridBeats;
    double swingDelaySamples;
    int gateMode;
    double gatePeriodBeats;
    double gateRamp01;
    double loopLenSamples;
};

inline void fillGrooveBlock(const GrooveBlock& g, int n, float* phaseOut, float* gateOut, float& gateMin, float& gateMax) {
    const double lastPhase = g.phaseSamples + (double)(n - 1) * g.phaseSlope;
    double blockOffset = 0.0;
    bool offsetVaries = false;
    if (g.swingDelaySamples > 0.0) {
        const double firstCell = std::floor(g.phaseSamples / g.beatLenSamples / g.swingGridBeats);
        const double lastCell = std::floor(lastPhase / g.beatLenSamples / g.swingGridBeats);
        offsetVaries = firstCell != lastCell;
        if (isOddCell(firstCell)) blockOffset = -g.swingDelaySamples;
    }
    if (offsetVaries) {
        for (int i = 0; i < n; i++) {
            const double p = g.phaseSamples + (double)i * g.phaseSlope;
            const double offset = isOddCell(std::floor(p / g.beatLenSamples / g.swingGridBeats)) ? -g.swingDelaySamples : 0.0;
            phaseOut[i] = (float)foldOnce(p + offset, g.loopLenSamples);
        }
    } else {
        for (int i = 0; i < n; i++) {
            const double p = g.phaseSamples + (double)i * g.phaseSlope;
            phaseOut[i] = (float)foldOnce(p + blockOffset, g.loopLenSamples);
        }
    }
    if (g.gateMode <= 0) {
        for (int i = 0; i < n; i++) gateOut[i] = 1.0f;
        gateMin = 1.0f;
        gateMax = 1.0f;
        return;
    }
    const GrooveGateShape shape(g.gateMode, g.gateRamp01);
    const double periodsPerSample = 1.0 / (g.beatLenSamples * g.gatePeriodBeats);
    float lo = 1.0f, hi = 0.0f;
    for (int i = 0; i < n; i++) {
        double inPeriod = (g.phaseSamples + (double)i * g.phaseSlope) * periodsPerSample;
        inPeriod -= std::floor(inPeriod);
        const float gain = shape.gain(inPeriod);
        gateOut[i] = gain;
        if (gain < lo) lo = gain;
        if (gain > hi) hi = gain;
    }
    gateMin = lo;
    gateMax = hi;
}

}

#endif

#ifndef ALOOP_DISPLAY_VBLANK_CLOCK_H
#define ALOOP_DISPLAY_VBLANK_CLOCK_H

#include <algorithm>
#include <cmath>

namespace aloop {

class VblankClock {
public:
    static constexpr double kFallbackPeriodUs = 1e6 / 60.0;
    static constexpr double kPhaseGain = 0.25;
    static constexpr double kPeriodGain = 0.05;
    static constexpr double kRelockUs = 1000.0;
    static constexpr double kPeriodTolerance = 0.005;

    void start(double periodUs, double vblankUs) {
        m_nominal = periodUs > 1000.0 && periodUs < 200000.0 ? periodUs : kFallbackPeriodUs;
        m_period = m_nominal;
        m_anchor = vblankUs;
    }

    void observe(double stampUs) {
        const double periods = std::round((stampUs - m_anchor) / m_period);
        if (periods < 1.0) return;
        const double error = stampUs - (m_anchor + periods * m_period);
        if (std::fabs(error) > kRelockUs) {
            m_anchor = stampUs;
            return;
        }
        m_anchor = stampUs - error * (1.0 - kPhaseGain);
        m_period = std::clamp(m_period + kPeriodGain * error / periods, m_nominal * (1.0 - kPeriodTolerance), m_nominal * (1.0 + kPeriodTolerance));
    }

    double atOrAfter(double us) const { return m_anchor + std::ceil((us - m_anchor) / m_period - 1e-6) * m_period; }
    double period() const { return m_period; }

private:
    double m_nominal = kFallbackPeriodUs;
    double m_period = kFallbackPeriodUs;
    double m_anchor = 0.0;
};

class CommitLead {
public:
    static constexpr double kFirstUs = 4000.0;
    static constexpr double kShortestUs = 2500.0;
    static constexpr double kLongestShareOfPeriod = 0.6;
    static constexpr double kGrowthOnMiss = 1.5;
    static constexpr double kShrinkPerHit = 0.998;

    double us(double periodUs) const { return std::min(m_us, periodUs * kLongestShareOfPeriod); }
    void landed(bool onTarget) { m_us = onTarget ? std::max(kShortestUs, m_us * kShrinkPerHit) : std::min(kLongestUs, m_us * kGrowthOnMiss); }

private:
    static constexpr double kLongestUs = 20000.0;
    double m_us = kFirstUs;
};

}

#endif

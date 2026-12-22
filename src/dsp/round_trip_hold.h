#ifndef ALOOP_ROUND_TRIP_HOLD_H
#define ALOOP_ROUND_TRIP_HOLD_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

class RoundTripHold {
public:
    static constexpr double kRiseFrames = 10.0;
    static constexpr double kStartTrimFrames = 8.0;
    static constexpr double kStopTrimFrames = 1.0;
    static constexpr int kTrimsPerWindow = 32;
    static constexpr int kCrowdedRises = 3;
    static constexpr int kCrowdedWindows = 60;
    static constexpr int kCalmWindows = 600;
    static constexpr int kLongestCalmWindows = 1 << 20;
    static constexpr double kGiveFrames = 8.0;

    static int heldFrames(int ringFrames, int periodFrames, int configuredFrames) {
        return configuredFrames > 0 ? configuredFrames : ringFrames + periodFrames * 3 / 4;
    }

    RoundTripHold(int windowBlocks, int heldFrames)
        : m_windowBlocks(std::max(kTrimsPerWindow, windowBlocks)), m_held((double)heldFrames) {}

    void streamsStarted(int heldFrames) {
        m_held = (double)heldFrames;
        m_give = 0.0;
        m_started = 0.0;
        m_haveStarted = false;
        m_rises = 0;
        streamBroke();
    }

    void streamBroke() {
        m_sum = 0.0;
        m_blocks = 0;
        m_droppedInWindow = 0;
        m_haveLevel = false;
        m_rising = false;
        m_toDrop = 0;
    }

    bool dropsFrame() {
        if (m_toDrop <= 0 || m_blocks % (m_windowBlocks / kTrimsPerWindow) != 0) return false;
        --m_toDrop;
        ++m_droppedInWindow;
        ++m_dropped;
        return true;
    }

    void observe(double roundTripFrames) {
        m_sum += roundTripFrames;
        if (++m_blocks < m_windowBlocks) return;
        const double level = m_sum / (double)m_blocks - 0.5 * (double)m_droppedInWindow;
        const double rise = m_haveLevel ? level - (m_level - (double)m_droppedInWindow) : 0.0;
        m_sum = 0.0;
        m_blocks = 0;
        m_droppedInWindow = 0;
        noteRise(rise);
        if (!m_haveStarted) {
            m_haveStarted = true;
            m_started = level;
        }
        m_level = level;
        m_haveLevel = true;
        const double excess = level - target();
        const bool trims = excess >= (m_trimming ? kStopTrimFrames : kStartTrimFrames);
        m_trimming = trims;
        m_toDrop = trims ? std::min(kTrimsPerWindow, (int)std::lround(excess)) : 0;
    }

    double target() const { return std::max(m_held, std::min(m_started, m_held + m_give)); }
    uint64_t silentGaps() const { return m_gaps; }
    double silentGapFrames() const { return m_gapFrames; }
    uint64_t droppedFrames() const { return m_dropped; }

private:
    void noteRise(double rise) {
        ++m_windowsSinceCrowd;
        ++m_windowsSinceRise;
        if (rise < kRiseFrames) {
            m_rising = false;
            if (m_give > 0.0 && m_windowsSinceRise >= m_calmWindows) {
                m_give = std::max(0.0, m_give - kGiveFrames);
                m_windowsSinceRise = 0;
            }
            return;
        }
        m_gapFrames += rise;
        m_windowsSinceRise = 0;
        if (m_rising) return;
        m_rising = true;
        ++m_gaps;
        if (!m_trimming && m_level > target() + kStartTrimFrames) return;
        if (m_rises == 0 || m_windowsSinceCrowd > kCrowdedWindows) {
            m_rises = 0;
            m_windowsSinceCrowd = 0;
        }
        if (++m_rises < kCrowdedRises) return;
        m_rises = 0;
        m_calmWindows = std::min(m_calmWindows * 2, kLongestCalmWindows);
        m_give = std::min(m_give + kGiveFrames, std::max(0.0, m_started - m_held));
    }

    int m_windowBlocks;
    double m_held;
    double m_give = 0.0;
    double m_started = 0.0;
    bool m_haveStarted = false;
    double m_sum = 0.0;
    int m_blocks = 0;
    int m_droppedInWindow = 0;
    int m_toDrop = 0;
    double m_level = 0.0;
    bool m_haveLevel = false;
    bool m_trimming = false;
    bool m_rising = false;
    int m_rises = 0;
    int m_calmWindows = kCalmWindows;
    int m_windowsSinceCrowd = 0;
    int m_windowsSinceRise = 0;
    uint64_t m_gaps = 0;
    double m_gapFrames = 0.0;
    uint64_t m_dropped = 0;
};

}

#endif

#ifndef ALOOP_ROUND_TRIP_HOLD_H
#define ALOOP_ROUND_TRIP_HOLD_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

class RoundTripHold {
public:
    static constexpr double kReadingSwingFrames = 32.0;
    static constexpr double kRiseFrames = 16.0;
    static constexpr int kWindowsPerMean = 4;
    static constexpr double kStartTrimFrames = 8.0;
    static constexpr double kStopTrimFrames = 1.0;
    static constexpr double kStartFillFrames = 2.0;
    static constexpr double kStopFillFrames = -1.0;
    static constexpr int kTrimsPerWindow = 32;
    static constexpr int kCrowdedRises = 3;
    static constexpr int kCrowdedWindows = 60;
    static constexpr int kSameStallWindows = 10;
    static constexpr int kCalmWindows = 600;
    static constexpr int kLongestCalmWindows = 1 << 20;
    static constexpr double kGiveFrames = 8.0;
    static constexpr int kFirstLookShareOfWindow = 8;
    static constexpr double kThinStartFrames = 18.0;

    static int heldFrames(int ringFrames, int periodFrames, int configuredFrames) {
        return configuredFrames > 0 ? configuredFrames : ringFrames + periodFrames * 3 / 4;
    }

    static int landingFrames(int ringFrames, int periodFrames, int configuredFrames) {
        return configuredFrames > 0 ? configuredFrames : ringFrames + periodFrames * 3 / 16;
    }

    RoundTripHold(int windowBlocks, int heldFrames, int landingFrames)
        : m_windowBlocks(std::max(kTrimsPerWindow, windowBlocks)), m_held((double)heldFrames), m_landing((double)std::min(landingFrames, heldFrames)) {}

    void streamsStarted(int heldFrames, int landingFrames) {
        m_held = (double)heldFrames;
        m_landing = (double)std::min(landingFrames, heldFrames);
        m_give = 0.0;
        m_landed = false;
        m_rises = 0;
        forgetReadings();
        m_justStarted = true;
    }

    void streamBroke() {
        const bool ranDryAtTarget = m_haveUndrained && level() <= target() + kStartTrimFrames;
        if (ranDryAtTarget) {
            m_windowsSinceRise = 0;
            give();
        }
        forgetReadings();
    }

    int nextMove(bool roomForOneMore) {
        if (m_toMove == 0 || m_blocks % (m_windowBlocks / kTrimsPerWindow) != 0) return 0;
        if (m_toMove > 0) {
            --m_toMove;
            ++m_droppedInWindow;
            ++m_dropped;
            return -1;
        }
        if (!roomForOneMore) return 0;
        ++m_toMove;
        --m_droppedInWindow;
        ++m_added;
        return 1;
    }

    void observe(double roundTripFrames) {
        m_sum += roundTripFrames;
        ++m_blocks;
        if (m_justStarted && m_blocks == m_windowBlocks / kFirstLookShareOfWindow) fillAThinStart(m_sum / (double)m_blocks);
        if (m_blocks < m_windowBlocks) return;
        const double undrained = m_sum / (double)m_blocks + 0.5 * (double)m_droppedInWindow + m_droppedSinceBreak;
        m_droppedSinceBreak += (double)m_droppedInWindow;
        m_sum = 0.0;
        m_blocks = 0;
        m_droppedInWindow = 0;
        followUndrained(undrained);
        planDrops();
    }

    double target() const { return m_landing + m_give; }
    uint64_t silentGaps() const { return m_gaps; }
    double silentGapFrames() const { return m_gapFrames; }
    uint64_t droppedFrames() const { return m_dropped; }
    uint64_t addedFrames() const { return m_added; }

private:
    void fillAThinStart(double seen) {
        m_justStarted = false;
        const double lacking = m_landing - seen;
        if (lacking < kThinStartFrames) return;
        m_toMove = -std::min(kTrimsPerWindow, (int)std::lround(lacking - 0.5 * kThinStartFrames));
    }

    void forgetReadings() {
        m_justStarted = false;
        m_sum = 0.0;
        m_blocks = 0;
        m_meanSum = 0.0;
        m_meanWindows = 0;
        m_droppedInWindow = 0;
        m_droppedSinceBreak = 0.0;
        m_haveUndrained = false;
        m_rising = false;
        m_trimming = false;
        m_filling = false;
        m_toMove = 0;
    }

    double level() const { return m_undrained - m_droppedSinceBreak; }
    void give() { m_give = std::min(m_give + kGiveFrames, m_held - m_landing); }

    void followUndrained(double undrained) {
        ++m_windowsSinceCrowd;
        ++m_windowsSinceRise;
        ++m_windowsSinceCounted;
        ++m_windowsSinceLowered;
        if (m_haveUndrained && undrained - m_undrained > kReadingSwingFrames) {
            const double least = undrained - 0.5 * kReadingSwingFrames;
            noteRise(least - m_undrained);
            m_rising = true;
            m_undrained = least;
            m_meanSum = 0.0;
            m_meanWindows = 0;
            return;
        }
        m_meanSum += undrained;
        if (++m_meanWindows < kWindowsPerMean) return;
        const double mean = m_meanSum / (double)kWindowsPerMean;
        m_meanSum = 0.0;
        m_meanWindows = 0;
        if (m_haveUndrained && (m_rising || mean - m_undrained > kRiseFrames)) noteRise(mean - m_undrained);
        m_rising = false;
        m_undrained = mean;
        m_haveUndrained = true;
        tryLower();
    }

    void planDrops() {
        const double excess = m_haveUndrained ? level() - target() : 0.0;
        m_trimming = excess >= (m_trimming ? kStopTrimFrames : kStartTrimFrames);
        const double lacking = m_haveUndrained ? m_landing - level() : 0.0;
        if (m_haveUndrained && !m_filling && lacking < kStartFillFrames) m_landed = true;
        m_filling = m_haveUndrained && lacking >= (m_filling ? kStopFillFrames : m_landed ? kStartTrimFrames : kStartFillFrames);
        m_toMove = m_trimming ? std::min(kTrimsPerWindow, (int)std::lround(excess)) : m_filling ? -std::min(kTrimsPerWindow, (int)std::lround(lacking - kStopFillFrames)) : 0;
    }

    void noteRise(double rise) {
        m_gapFrames = std::max(0.0, m_gapFrames + rise);
        if (m_rising) return;
        ++m_gaps;
        m_windowsSinceRise = 0;
        if (!m_trimming && level() > target() + kStartTrimFrames) return;
        const bool lowerWasTooLow = m_windowsSinceLowered <= kCrowdedWindows;
        if (!lowerWasTooLow && !crowded()) return;
        m_rises = 0;
        m_windowsSinceLowered = kCrowdedWindows + 1;
        m_calmWindows = std::min(m_calmWindows * 2, kLongestCalmWindows);
        give();
    }

    bool crowded() {
        if (m_rises > 0 && m_windowsSinceCounted < kSameStallWindows) return false;
        if (m_rises == 0 || m_windowsSinceCrowd > kCrowdedWindows) {
            m_rises = 0;
            m_windowsSinceCrowd = 0;
        }
        m_windowsSinceCounted = 0;
        return ++m_rises >= kCrowdedRises;
    }

    void tryLower() {
        if (!(m_give > 0.0) || m_windowsSinceRise < m_calmWindows) return;
        m_give = std::max(0.0, m_give - kGiveFrames);
        m_windowsSinceRise = 0;
        m_windowsSinceLowered = 0;
    }

    int m_windowBlocks;
    double m_held;
    double m_landing;
    double m_give = 0.0;
    double m_sum = 0.0;
    int m_blocks = 0;
    double m_meanSum = 0.0;
    int m_meanWindows = 0;
    int m_droppedInWindow = 0;
    double m_droppedSinceBreak = 0.0;
    int m_toMove = 0;
    double m_undrained = 0.0;
    bool m_haveUndrained = false;
    bool m_trimming = false;
    bool m_filling = false;
    bool m_landed = false;
    bool m_justStarted = false;
    bool m_rising = false;
    int m_rises = 0;
    int m_calmWindows = kCalmWindows;
    int m_windowsSinceCrowd = 0;
    int m_windowsSinceRise = 0;
    int m_windowsSinceCounted = 0;
    int m_windowsSinceLowered = kCrowdedWindows + 1;
    uint64_t m_gaps = 0;
    double m_gapFrames = 0.0;
    uint64_t m_dropped = 0;
    uint64_t m_added = 0;
};

}

#endif

#ifndef ALOOP_PLAYBACK_PACING_H
#define ALOOP_PLAYBACK_PACING_H

#include <algorithm>
#include <array>
#include <limits>

namespace aloop {

constexpr int kPlaybackGateFrames = 192;
constexpr int kPlaybackGateCeilingFrames = 960;
constexpr int kComfortGateFrames = 640;
constexpr int kComfortRecurrences = 2;
constexpr double kComfortHoldSeconds = 180.0;
constexpr int kStormStallFrames = 576;
constexpr int kStormRecurrences = 4;
constexpr double kStormHoldSeconds = 20.0;
constexpr double kGateMarginPeriods = 2.5;
constexpr double kSameStallSeconds = 0.05;
constexpr double kGateDecayStepSeconds = 2.0;

constexpr int kPlaybackPaceAttempts = 8;

inline int playbackGateFrames(int ringFrames, int blockFrames, int gateFrames) {
    return std::max(0, std::min(gateFrames, ringFrames - blockFrames));
}

inline int pacedSetpointFrames(int gateFrames, int blockFrames) {
    return gateFrames + blockFrames;
}

inline bool ringBoundsPlayback(int ringFrames, int blockFrames, int periodFrames) {
    return ringFrames < blockFrames + 2 * periodFrames;
}

inline int ringRefillFrames(int ringFrames, int blockFrames, int captureBacklogFrames) {
    return std::max(0, ringFrames - blockFrames - std::max(0, captureBacklogFrames));
}

inline int ringOverflowFrames(int ringFrames, int blockFrames, int captureBacklogFrames) {
    return std::max(0, captureBacklogFrames - (ringFrames - blockFrames));
}

inline int playbackWaitFrames(int fillFrames, int gateFrames, int periodFrames) {
    const int over = fillFrames - gateFrames;
    if (over <= 0) return 0;
    if (periodFrames <= 0) return over;
    return ((over + periodFrames - 1) / periodFrames) * periodFrames;
}

inline int risingCeilingFrames(int floorFrames, int ceilingFrames, int periodFrames) {
    return ceilingFrames < 2 * periodFrames ? floorFrames : std::max(floorFrames, ceilingFrames);
}

class AdaptivePlaybackGate {
public:
    AdaptivePlaybackGate(int floorFrames, int ceilingFrames, int periodFrames, double blocksPerSecond)
        : m_floor(floorFrames),
          m_ceiling(risingCeilingFrames(floorFrames, ceilingFrames, periodFrames)),
          m_period(std::max(1, periodFrames)),
          m_comfort(std::clamp(kComfortGateFrames, m_floor, m_ceiling)),
          m_comfortBlocks((long long)(kComfortHoldSeconds * blocksPerSecond)),
          m_stormBlocks((long long)(kStormHoldSeconds * blocksPerSecond)),
          m_stepBlocks(std::max(1LL, (long long)(kGateDecayStepSeconds * blocksPerSecond))),
          m_sameStallBlocks(std::max(1LL, (long long)(kSameStallSeconds * blocksPerSecond))),
          m_levelFrames(std::max(m_period, (m_ceiling + kLevels - 1) / kLevels)),
          m_gate(floorFrames) {
        m_levels.fill(kQuiet);
    }

    int gate() const { return m_gate; }

    int coverFrames(int lateFrames) const {
        const int need = std::min(m_ceiling, lateFrames + (int)(kGateMarginPeriods * m_period));
        return std::min(m_ceiling, ((need + m_period - 1) / m_period) * m_period);
    }

    bool observe(int lateFrames, bool xrun) {
        if (m_ceiling == m_floor) return false;
        const int before = m_gate;
        ++m_block;
        const int stall = xrun ? std::max(lateFrames, m_gate) : lateFrames;
        if (stall + m_period > m_floor) noteStall(levelOf(coverFrames(stall)));
        if (m_block >= m_rescanBlock) rescanNeeded();
        const int needed = m_needed;
        if (m_gate < needed) {
            m_gate = needed;
            m_blocksAbove = 0;
        } else if (m_gate == needed) {
            m_blocksAbove = 0;
        } else if (++m_blocksAbove % m_stepBlocks == 0) {
            m_gate = std::max(needed, m_gate - m_period);
        }
        return m_gate != before;
    }

private:
    static constexpr int kLevels = 32;
    static constexpr long long kNever = -(1LL << 60);
    static constexpr long long kNoAgeOut = std::numeric_limits<long long>::max();

    using Level = std::array<long long, kStormRecurrences>;
    static constexpr Level kQuiet{kNever, kNever, kNever, kNever};

    int levelOf(int frames) const { return std::min(kLevels - 1, std::max(0, (frames - 1) / m_levelFrames)); }

    void noteStall(int level) {
        if (m_block - m_stallBlock <= m_sameStallBlocks) {
            if (level <= m_stallLevel) return;
            m_levels[m_stallLevel] = m_levelBeforeStall;
        } else {
            m_stallBlock = m_block;
        }
        m_stallLevel = level;
        m_levelBeforeStall = m_levels[level];
        m_levels[level] = Level{m_block, m_levelBeforeStall[0], m_levelBeforeStall[1], m_levelBeforeStall[2]};
        m_rescanBlock = m_block;
    }

    void rescanNeeded() {
        m_needed = storming() ? m_ceiling : std::min(m_comfort, recurringNeedFrames(kComfortRecurrences, m_comfortBlocks));
        m_rescanBlock = nextAgeOutBlock();
    }

    long long nextAgeOutBlock() const {
        long long next = kNoAgeOut;
        const int stormLevel = levelOf(std::min(kStormStallFrames, m_ceiling));
        for (int level = 0; level < kLevels; ++level) {
            for (const long long at : m_levels[level]) {
                if (at + m_comfortBlocks > m_block) next = std::min(next, at + m_comfortBlocks);
                if (level >= stormLevel && at + m_stormBlocks > m_block) next = std::min(next, at + m_stormBlocks);
            }
        }
        return next;
    }

    bool storming() const {
        int stalls = 0;
        for (int level = levelOf(std::min(kStormStallFrames, m_ceiling)); level < kLevels; ++level) {
            for (const long long at : m_levels[level]) stalls += m_block - at < m_stormBlocks;
        }
        return stalls >= kStormRecurrences;
    }

    int recurringNeedFrames(int recurrences, long long holdBlocks) const {
        int stalls = 0;
        for (int level = kLevels - 1; level >= 0; --level) {
            for (const long long at : m_levels[level]) stalls += m_block - at < holdBlocks;
            if (stalls >= recurrences) return std::max(m_floor, std::min(m_ceiling, (level + 1) * m_levelFrames));
        }
        return m_floor;
    }

    int m_floor;
    int m_ceiling;
    int m_period;
    int m_comfort;
    long long m_comfortBlocks;
    long long m_stormBlocks;
    long long m_stepBlocks;
    long long m_sameStallBlocks;
    int m_levelFrames;
    int m_gate;
    std::array<Level, kLevels> m_levels;
    Level m_levelBeforeStall = kQuiet;
    int m_stallLevel = 0;
    long long m_stallBlock = kNever;
    long long m_block = 0;
    long long m_blocksAbove = 0;
    int m_needed = 0;
    long long m_rescanBlock = 0;
};

inline int captureLateFrames(int backlogFrames, int blockFrames, int periodFrames, int pacedFrames) {
    return std::max(0, backlogFrames - blockFrames - (std::max(1, periodFrames) - 1) - pacedFrames);
}

inline int playbackRoomFrames(int fillFrames, int gateFrames) {
    return std::max(0, gateFrames - fillFrames);
}

inline int captureDiscardFrames(int backlogFrames, int blockFrames, int periodFrames, int playbackRoomFrames) {
    if (periodFrames <= 0) return 0;
    return std::max(0, backlogFrames - playbackRoomFrames - blockFrames - (periodFrames - 1));
}

}

#endif

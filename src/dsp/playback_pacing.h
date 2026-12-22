#ifndef ALOOP_PLAYBACK_PACING_H
#define ALOOP_PLAYBACK_PACING_H

#include <algorithm>
#include <array>

namespace aloop {

constexpr int kPlaybackGateFrames = 192;
constexpr int kPlaybackGateCeilingFrames = 960;
constexpr double kGateCoverFactor = 2.0;
constexpr double kGateHoldSeconds = 20.0;
constexpr double kGateDecayStepSeconds = 2.0;

constexpr int kPlaybackPaceAttempts = 8;

inline int playbackGateFrames(int ringFrames, int blockFrames, int gateFrames) {
    return std::max(0, std::min(gateFrames, ringFrames - blockFrames));
}

inline int pacedSetpointFrames(int gateFrames, int blockFrames) {
    return gateFrames + blockFrames;
}

inline int playbackWaitFrames(int fillFrames, int gateFrames, int periodFrames) {
    const int over = fillFrames - gateFrames;
    if (over <= 0) return 0;
    if (periodFrames <= 0) return over;
    return ((over + periodFrames - 1) / periodFrames) * periodFrames;
}

class AdaptivePlaybackGate {
public:
    AdaptivePlaybackGate(int floorFrames, int ceilingFrames, int periodFrames, double blocksPerSecond)
        : m_floor(floorFrames),
          m_ceiling(std::max(floorFrames, ceilingFrames)),
          m_period(std::max(1, periodFrames)),
          m_stallFrames(std::max(1, floorFrames / 2)),
          m_holdBlocks((long long)(kGateHoldSeconds * blocksPerSecond)),
          m_stepBlocks(std::max(1LL, (long long)(kGateDecayStepSeconds * blocksPerSecond))),
          m_levelFrames(std::max(m_period, (m_ceiling + kLevels - 1) / kLevels)),
          m_gate(floorFrames) {
        m_neededUntil.fill(0);
    }

    int gate() const { return m_gate; }
    int stallFrames() const { return m_stallFrames; }

    bool observe(int lateFrames, bool xrun) {
        const int before = m_gate;
        ++m_block;
        if (xrun || lateFrames > m_stallFrames) {
            const double need = xrun ? 2.0 * m_gate : kGateCoverFactor * lateFrames + m_period;
            const int covered = std::min(m_ceiling, roundUpToPeriod((int)std::min(need, (double)m_ceiling)));
            m_neededUntil[levelOf(covered)] = m_block + m_holdBlocks;
            m_gate = std::max(m_gate, covered);
        }
        const int needed = m_gate > m_floor ? recentNeedFrames() : m_floor;
        if (m_gate <= needed) {
            m_blocksAbove = 0;
        } else if (m_blocksAbove++ % m_stepBlocks == 0) {
            m_gate = std::max(needed, m_gate - m_period);
        }
        return m_gate != before;
    }

private:
    static constexpr int kLevels = 32;

    int roundUpToPeriod(int frames) const { return ((frames + m_period - 1) / m_period) * m_period; }
    int levelOf(int frames) const { return std::min(kLevels - 1, std::max(0, (frames - 1) / m_levelFrames)); }

    int recentNeedFrames() const {
        for (int level = kLevels - 1; level >= 0; --level) {
            if (m_neededUntil[level] > m_block) return std::max(m_floor, std::min(m_ceiling, (level + 1) * m_levelFrames));
        }
        return m_floor;
    }

    int m_floor;
    int m_ceiling;
    int m_period;
    int m_stallFrames;
    long long m_holdBlocks;
    long long m_stepBlocks;
    int m_levelFrames;
    int m_gate;
    std::array<long long, kLevels> m_neededUntil;
    long long m_block = 0;
    long long m_blocksAbove = 0;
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

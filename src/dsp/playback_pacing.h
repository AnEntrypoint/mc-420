#ifndef ALOOP_PLAYBACK_PACING_H
#define ALOOP_PLAYBACK_PACING_H

#include <algorithm>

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
          m_holdBlocks((long)(kGateHoldSeconds * blocksPerSecond)),
          m_stepBlocks(std::max(1L, (long)(kGateDecayStepSeconds * blocksPerSecond))),
          m_gate(floorFrames) {}

    int gate() const { return m_gate; }
    int stallFrames() const { return m_stallFrames; }

    bool observe(int lateFrames, bool xrun) {
        const int before = m_gate;
        if (xrun || lateFrames > m_stallFrames) {
            m_quietBlocks = 0;
            const double need = xrun ? 2.0 * m_gate : kGateCoverFactor * lateFrames + m_period;
            m_gate = std::max(m_gate, std::min(m_ceiling, roundUpToPeriod((int)need)));
        } else if (++m_quietBlocks >= m_holdBlocks && (m_quietBlocks - m_holdBlocks) % m_stepBlocks == 0) {
            m_gate = std::max(m_floor, m_gate - m_period);
        }
        return m_gate != before;
    }

private:
    int roundUpToPeriod(int frames) const { return ((frames + m_period - 1) / m_period) * m_period; }

    int m_floor;
    int m_ceiling;
    int m_period;
    int m_stallFrames;
    long m_holdBlocks;
    long m_stepBlocks;
    int m_gate;
    long m_quietBlocks = 0;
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

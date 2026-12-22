#ifndef ALOOP_CLOCK_FOLLOWER_H
#define ALOOP_CLOCK_FOLLOWER_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace aloop {

constexpr int kClockPulsesPerBeat = 24;

struct ClockTimeline {
    bool    valid     = false;
    double  beat      = 0.0;
    int64_t atMicros  = 0;
    double  bpm       = 120.0;
    double  loopBeats = 16.0;

    double pulseAt(int64_t micros) const {
        return (beat + (double)(micros - atMicros) * 1e-6 * bpm / 60.0) * kClockPulsesPerBeat;
    }
    double microsOfPulse(double pulse) const {
        return (double)atMicros + (pulse / kClockPulsesPerBeat - beat) * 60.0e6 / bpm;
    }
    double pulseMicros() const { return 60.0e6 / bpm / kClockPulsesPerBeat; }
};

inline int64_t restartPulses(double loopBeats) {
    constexpr int kBar = 4, kLongest = 16;
    const int beats = std::max(1, (int)std::lround(loopBeats));
    if (beats >= kLongest && beats % kLongest == 0) return (int64_t)kLongest * kClockPulsesPerBeat;
    return (int64_t)std::lcm(beats, kBar) * kClockPulsesPerBeat;
}

class ClockFollower {
public:
    enum class Send { Nothing, Tick, RestartAndTick };

    static constexpr double kFastestInterval = 2.0 / 3.0;
    static constexpr double kSlowestInterval = 3.0 / 2.0;
    static constexpr double kSteerablePulses = kClockPulsesPerBeat;

    int64_t deadline(const ClockTimeline& line, int64_t now) {
        if (!m_primed) prime(line, now);
        if (std::fabs(line.pulseAt(now) - (double)m_next) > kSteerablePulses + 1.0) relocate(line, now);
        const int64_t top = restartPulses(line.loopBeats);
        if (top != m_top) {
            m_top = top;
            if (m_playing && floorMod(m_startPulse, m_top) != 0) m_aligned = false;
        }
        const double due = line.microsOfPulse((double)m_next);
        if (m_lastMicros < 0) return (int64_t)std::ceil(due);
        const double interval = line.pulseMicros();
        const double soonest = (double)m_lastMicros + interval * kFastestInterval;
        const double latest = (double)m_lastMicros + interval * kSlowestInterval;
        return (int64_t)std::ceil(std::min(std::max(due, soonest), latest));
    }

    Send due() const {
        return (!m_playing || !m_aligned) && floorMod(m_next, m_top) == 0 ? Send::RestartAndTick : Send::Tick;
    }

    void sent(Send what, int64_t now) {
        if (what == Send::RestartAndTick) {
            m_playing = true;
            m_aligned = true;
            m_startPulse = m_next;
            m_restarts++;
        }
        m_next++;
        m_lastMicros = now;
    }

    bool playing() const { return m_playing; }
    uint32_t restarts() const { return m_restarts; }

private:
    static int64_t floorMod(int64_t a, int64_t b) { return ((a % b) + b) % b; }

    void prime(const ClockTimeline& line, int64_t now) {
        m_top = restartPulses(line.loopBeats);
        m_next = (int64_t)std::floor(line.pulseAt(now)) + 1;
        m_primed = true;
    }

    void relocate(const ClockTimeline& line, int64_t now) {
        m_next = (int64_t)std::floor(line.pulseAt(now)) + 1;
        m_aligned = false;
    }

    bool     m_primed = false;
    bool     m_playing = false;
    bool     m_aligned = true;
    int64_t  m_next = 0;
    int64_t  m_startPulse = 0;
    int64_t  m_top = 16 * kClockPulsesPerBeat;
    int64_t  m_lastMicros = -1;
    uint32_t m_restarts = 0;
};

}

#endif

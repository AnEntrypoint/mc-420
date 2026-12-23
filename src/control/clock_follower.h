#ifndef ALOOP_CLOCK_FOLLOWER_H
#define ALOOP_CLOCK_FOLLOWER_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

constexpr int kClockPulsesPerBeat = 24;
constexpr int kBarBeats = 4;
constexpr int64_t kBarPulses = (int64_t)kBarBeats * kClockPulsesPerBeat;

struct ClockTimeline {
    bool    valid     = false;
    double  beat      = 0.0;
    int64_t atMicros  = 0;
    double  bpm       = 120.0;
    double  loopBeats = 0.0;
    int     gridSeq   = 0;

    bool   loopsPlay() const { return loopBeats >= 1.0; }
    int64_t topPulses() const { return loopsPlay() ? std::llround(loopBeats * kClockPulsesPerBeat) : kBarPulses; }
    double pulseAt(int64_t micros) const {
        return (beat + (double)(micros - atMicros) * 1e-6 * bpm / 60.0) * kClockPulsesPerBeat;
    }
    double microsOfPulse(double pulse) const {
        return (double)atMicros + (pulse / kClockPulsesPerBeat - beat) * 60.0e6 / bpm;
    }
    double pulseMicros() const { return 60.0e6 / bpm / kClockPulsesPerBeat; }
};

class ClockFollower {
public:
    enum class Send { Nothing, Tick, RestartAndTick, JoinAndTick, StopAndTick };
    enum class Join { AtThePressThenFast, AtThePressThenOverABeat, OnTheNextBeatInPlace };
    enum class Transport { Stopped, OnTheNextBar, WithTheFirstLoop };

    static constexpr double kFastestInterval = 2.0 / 3.0;
    static constexpr double kSlowestInterval = 3.0 / 2.0;
    static constexpr double kCaughtUpMicros = 200.0;
    static constexpr double kSteerablePulses = kClockPulsesPerBeat;
    static constexpr double kSameGridPulses = 1.0;
    static constexpr double kSameTempoBpm = 0.02;
    static constexpr double kStillOnTheTopMicros = 15000.0;
    static constexpr int kPulsesPerSixteenth = kClockPulsesPerBeat / 4;
    static constexpr int64_t kEchoOfOurStartMicros = 250000;

    void setLeadMicros(int64_t leadMicros) { m_leadMicros = leadMicros; }
    void setJoin(Join join) { m_join = join; }

    int64_t deadline(const ClockTimeline& line, int64_t now) {
        if (!m_primed) prime(line, now);
        const bool jumped = std::fabs(line.pulseAt(now) - m_line.pulseAt(now)) > kSteerablePulses;
        if (line.gridSeq != m_line.gridSeq || jumped) meetNewGrid(line, now);
        if (std::fabs(line.pulseAt(now) - (double)m_next) > kSteerablePulses + 1.0) relocate(line, now);
        m_line = line;
        const double due = dueMicros(line, m_next);
        if (m_lastMicros < 0 || m_nextIsAFreshTop) return (int64_t)std::ceil(due);
        const double interval = line.pulseMicros();
        const double soonest = (double)m_lastMicros + interval * m_fastest;
        const double latest = (double)m_lastMicros + interval * kSlowestInterval;
        return (int64_t)std::ceil(std::min(std::max(due, soonest), latest));
    }

    Send due(bool receiversStopped = false) { return due(receiversStopped ? Transport::Stopped : Transport::OnTheNextBar); }

    Send due(Transport wanted) {
        if (wanted == Transport::Stopped) return m_toldToStop ? Send::Tick : Send::StopAndTick;
        m_toldToStop = false;
        const bool mayStart = wanted == Transport::OnTheNextBar || m_line.loopsPlay();
        const bool wantsStart = m_playing ? !m_aligned && !m_startedByHand : mayStart;
        if (!wantsStart) return Send::Tick;
        if (!m_playing && wanted == Transport::OnTheNextBar) return floorMod(m_next, kBarPulses) == 0 ? Send::RestartAndTick : Send::Tick;
        const int64_t place = floorMod(m_next, m_line.topPulses());
        if (place == 0) return Send::RestartAndTick;
        if (m_join == Join::OnTheNextBeatInPlace) return place % kClockPulsesPerBeat == 0 ? Send::JoinAndTick : Send::Tick;
        return place % kBarPulses == 0 ? Send::RestartAndTick : Send::Tick;
    }

    void startedOnTheDevice(int64_t now) {
        if (m_startedMicros >= 0 && now - m_startedMicros < kEchoOfOurStartMicros) return;
        m_playing = true;
        m_startedByHand = true;
    }

    void stoppedOnTheDevice() { m_startedByHand = false; }

    int sixteenthsIntoTheLoop() const { return (int)(floorMod(m_next, m_line.topPulses()) / kPulsesPerSixteenth); }

    void sent(Send what, int64_t now) {
        const double late = (double)now - dueMicros(m_line, m_next);
        if (late < kCaughtUpMicros) m_fastest = kFastestInterval;
        if (what == Send::RestartAndTick || what == Send::JoinAndTick) {
            if (m_join == Join::AtThePressThenOverABeat) m_fastest = std::clamp(1.0 - late / m_line.pulseMicros() / kClockPulsesPerBeat, kFastestInterval, 1.0);
            m_playing = true;
            m_aligned = true;
            m_startedByHand = false;
            m_startPulse = what == Send::JoinAndTick ? m_next - floorMod(m_next, m_line.topPulses()) : m_next;
            m_startedMicros = now;
            m_startLateMicros = (int64_t)late;
            m_restarts++;
        }
        if (what == Send::StopAndTick) {
            m_playing = false;
            m_toldToStop = true;
            m_startedByHand = false;
        }
        m_nextIsAFreshTop = false;
        m_next++;
        m_lastMicros = now;
    }

    bool playing() const { return m_playing; }
    uint32_t restarts() const { return m_restarts; }
    int64_t startLateMicros() const { return m_startLateMicros; }
    int64_t startPulse() const { return m_startPulse; }
    int64_t nextPulse() const { return m_next; }
    bool beatJumped() const { return !m_aligned; }

private:
    static int64_t floorMod(int64_t a, int64_t b) { return ((a % b) + b) % b; }

    double dueMicros(const ClockTimeline& line, int64_t pulse) const { return line.microsOfPulse((double)pulse) - (double)m_leadMicros; }

    void prime(const ClockTimeline& line, int64_t now) {
        m_next = (int64_t)std::floor(line.pulseAt(now)) + 1;
        m_line = line;
        m_primed = true;
    }

    void meetNewGrid(const ClockTimeline& line, int64_t now) {
        const double moved = line.pulseAt(now) - m_line.pulseAt(now);
        const int64_t wholeTops = std::llround(moved / (double)line.topPulses()) * line.topPulses();
        const bool sameGrid = std::fabs(moved - (double)wholeTops) <= kSameGridPulses && std::fabs(line.bpm - m_line.bpm) < kSameTempoBpm;
        if (!sameGrid) { relocate(line, now); return; }
        m_next += wholeTops;
        m_startPulse += wholeTops;
    }

    bool startsAtOnce(const ClockTimeline& line, int64_t now, int64_t top) const {
        const double from = m_join == Join::OnTheNextBeatInPlace ? dueMicros(line, top) : line.microsOfPulse((double)top);
        return (double)now - from <= kStillOnTheTopMicros;
    }

    void relocate(const ClockTimeline& line, int64_t now) {
        m_aligned = false;
        const int64_t passed = (int64_t)std::floor(line.pulseAt(now));
        const int64_t top = passed - floorMod(passed, line.topPulses());
        m_nextIsAFreshTop = line.loopsPlay() && startsAtOnce(line, now, top);
        m_next = m_nextIsAFreshTop ? top : passed + 1;
    }

    ClockTimeline m_line;
    Join     m_join = Join::AtThePressThenOverABeat;
    double   m_fastest = kFastestInterval;
    bool     m_primed = false;
    bool     m_startedByHand = false;
    bool     m_nextIsAFreshTop = false;
    int64_t  m_startedMicros = -1;
    int64_t  m_startLateMicros = 0;
    bool     m_playing = false;
    bool     m_toldToStop = false;
    bool     m_aligned = true;
    int64_t  m_next = 0;
    int64_t  m_startPulse = 0;
    int64_t  m_lastMicros = -1;
    int64_t  m_leadMicros = 0;
    uint32_t m_restarts = 0;
};

}

#endif

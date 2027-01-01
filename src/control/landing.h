#ifndef ALOOP_LANDING_H
#define ALOOP_LANDING_H

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>

namespace aloop {

constexpr double kBeatsInABar = 4.0;
constexpr double kLandsThisMsEarly = 7.0;
constexpr double kTooCloseToTheBar = 0.12;

constexpr int kRideLengths = 3;
constexpr int kRideBars[kRideLengths] = { 4, 8, 16 };

inline double nextBarAfter(double beat) { return std::ceil((beat + kTooCloseToTheBar) / kBeatsInABar) * kBeatsInABar; }

inline double rideEndsAt(double beat, int bars) {
    return (std::floor(beat / kBeatsInABar + 0.5) + (double)bars) * kBeatsInABar;
}

class Landing {
public:
    void hold() { m_collects = true; m_used = false; }
    bool collects() const { return m_collects; }
    bool used() const { return m_used; }

    void turn(int loop) {
        m_loops ^= 1u << loop;
        took();
    }
    void choose(int preset) {
        m_preset = m_preset == preset ? -1 : preset;
        took();
    }

    void letGo(double beat) {
        m_collects = false;
        if (!anything()) return;
        m_waits = true;
        m_beat = nextBarAfter(beat);
    }
    void landAt(double beat) { if (m_waits) m_beat = beat; }

    bool anything() const { return m_loops != 0 || m_preset >= 0; }
    bool waits() const { return m_waits; }
    double beat() const { return m_beat; }
    uint32_t loops() const { return m_loops; }
    int preset() const { return m_preset; }

    bool isDue(double beat, double bpm) const { return m_waits && beat >= m_beat - kLandsThisMsEarly * bpm / 60000.0; }
    unsigned msUntilDue(double beat, double bpm) const {
        if (!m_waits || bpm <= 1.0) return UINT_MAX;
        const double ms = (m_beat - beat) * 60000.0 / bpm - kLandsThisMsEarly;
        return ms <= 0.0 ? 0u : (unsigned)ms;
    }

    void forget() { *this = Landing(); }

private:
    void took() {
        m_used = true;
        m_waits = false;
    }

    bool m_collects = false;
    bool m_used = false;
    bool m_waits = false;
    double m_beat = 0.0;
    uint32_t m_loops = 0;
    int m_preset = -1;
};

class LoopBeat {
public:
    void hear(int64_t atMicros, double placeInBeats, double loopBeats, double bpm) {
        if (loopBeats <= 0.0 || bpm <= 1.0) return lose();
        const double expected = m_bpm > 0.0 ? at(atMicros) : placeInBeats;
        m_beat = placeInBeats + loopBeats * std::round((expected - placeInBeats) / loopBeats);
        m_bpm = bpm;
        m_atMicros = atMicros;
    }
    void lose() { *this = LoopBeat(); }
    bool runs() const { return m_bpm > 0.0; }
    double bpm() const { return m_bpm; }
    double at(int64_t micros) const { return m_beat + (double)std::max<int64_t>(0, micros - m_atMicros) * m_bpm / 60e6; }

private:
    double m_beat = 0.0;
    double m_bpm = 0.0;
    int64_t m_atMicros = 0;
};

class RideClock {
public:
    void start(double beat, int bars) {
        m_end = rideEndsAt(beat, bars);
        m_runs = true;
    }
    void end() { m_runs = false; }
    void follow(double beat) { if (m_runs && beat >= m_end) m_runs = false; }
    bool runs() const { return m_runs; }
    double endBeat() const { return m_end; }
    double barsLeft(double beat) const { return m_runs ? std::max(0.0, (m_end - beat) / kBeatsInABar) : 0.0; }

private:
    bool m_runs = false;
    double m_end = 0.0;
};

}

#endif

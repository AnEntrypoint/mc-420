#ifndef ALOOP_KEYBOARD_CLOCK_H
#define ALOOP_KEYBOARD_CLOCK_H

#include "clock_follower.h"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>

namespace aloop {

class KeyboardClock {
public:
    static constexpr int64_t kLookAgainMicros = 20000;

    template <class Send>
    void serve(int64_t nowMicros, const ClockTimeline& line, int64_t leadMicros, bool patternWanted, bool stoppedByItself, Send&& send) {
        m_wakeMicros = nowMicros + kLookAgainMicros;
        if (!line.valid || line.bpm <= 1.0) return;
        m_follower.setLeadMicros(leadMicros);
        int64_t due = m_follower.deadline(line, nowMicros);
        if (due <= nowMicros) {
            const ClockFollower::Send what = m_follower.due(!patternWanted);
            const uint8_t starts[] = { 0xFA, 0xF8 }, stops[] = { 0xFC, 0xF8 }, pulse[] = { 0xF8 };
            if (what == ClockFollower::Send::RestartAndTick) send(starts, sizeof starts, nowMicros - due);
            else if (what == ClockFollower::Send::StopAndTick && !stoppedByItself) send(stops, sizeof stops, nowMicros - due);
            else send(pulse, sizeof pulse, nowMicros - due);
            m_follower.sent(what, nowMicros);
            due = m_follower.deadline(line, nowMicros);
        }
        m_wakeMicros = std::min(due, m_wakeMicros);
    }

    int64_t nextWakeMicros() const { return m_wakeMicros; }

private:
    ClockFollower m_follower;
    int64_t       m_wakeMicros = 0;
};

}

#endif

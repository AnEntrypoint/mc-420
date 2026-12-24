#ifndef ALOOP_SECOND_TAP_H
#define ALOOP_SECOND_TAP_H

#include "press_times.h"

namespace aloop {

enum class TapTurn { First, Second, TakesTheSecondBack };

class SecondTap {
public:
    static constexpr unsigned kWithinMs = pressTime(400);

    TapTurn press(unsigned nowMs) {
        const bool soonAfter = m_taps > 0 && nowMs - m_lastMs <= kWithinMs;
        const TapTurn turn = !soonAfter ? TapTurn::First : m_taps == 1 ? TapTurn::Second : TapTurn::TakesTheSecondBack;
        m_taps = turn == TapTurn::Second ? 2 : 1;
        m_lastMs = nowMs;
        return turn;
    }
    void forget() { m_taps = 0; }

private:
    unsigned m_lastMs = 0;
    int m_taps = 0;
};

}

#endif

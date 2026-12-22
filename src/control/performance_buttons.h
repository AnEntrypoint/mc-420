#ifndef ALOOP_PERFORMANCE_BUTTONS_H
#define ALOOP_PERFORMANCE_BUTTONS_H

#include "preset_buttons.h"

namespace aloop {

class PerformanceButtons {
public:
    void press(int button, unsigned nowMs) {
        if (m_held >= 0) return;
        m_held = button;
        m_pressMs = nowMs;
        m_spent = false;
    }

    bool releaseLoads(int button) {
        if (button != m_held) return false;
        m_held = -1;
        return !m_spent;
    }

    bool holds(int button) const { return button == m_held; }

    int heldLongEnoughToRemove(unsigned nowMs) {
        if (m_held < 0 || m_spent || nowMs - m_pressMs < kPresetClearHoldMs) return -1;
        m_spent = true;
        return m_held;
    }

    unsigned msUntilRemove(unsigned nowMs) const {
        if (m_held < 0 || m_spent) return UINT_MAX;
        const unsigned held = nowMs - m_pressMs;
        return held < kPresetClearHoldMs ? kPresetClearHoldMs - held : 0;
    }

private:
    int m_held = -1;
    unsigned m_pressMs = 0;
    bool m_spent = false;
};

}

#endif

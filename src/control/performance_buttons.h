#ifndef ALOOP_PERFORMANCE_BUTTONS_H
#define ALOOP_PERFORMANCE_BUTTONS_H

#include "press_times.h"
#include "preset_buttons.h"

namespace aloop {

constexpr unsigned kPerformanceLoadConfirmMs = pressTime(3000);

enum class PerformancePress : uint8_t { None, Armed, Load };

class PerformanceButtons {
public:
    PerformancePress press(int button, unsigned nowMs, bool saved) {
        if (m_armed >= 0 && m_armed != button) m_armed = -1;
        m_held = button;
        m_pressMs = nowMs;
        m_spent = !saved;
        if (!saved) return PerformancePress::None;
        if (armed(nowMs) == button) {
            m_armed = -1;
            m_spent = true;
            return PerformancePress::Load;
        }
        m_armed = button;
        m_armedMs = nowMs;
        return PerformancePress::Armed;
    }

    void release(int button) {
        if (button == m_held) m_held = -1;
    }

    bool holds(int button) const { return button == m_held; }

    int armed(unsigned nowMs) const {
        if (m_armed < 0 || nowMs - m_armedMs > kPerformanceLoadConfirmMs) return -1;
        return m_armed;
    }

    int heldLongEnoughToRemove(unsigned nowMs) {
        if (m_held < 0 || m_spent || nowMs - m_pressMs < kPresetClearHoldMs) return -1;
        m_spent = true;
        m_armed = -1;
        return m_held;
    }

    unsigned msUntilRemove(unsigned nowMs) const {
        if (m_held < 0 || m_spent) return UINT_MAX;
        const unsigned held = nowMs - m_pressMs;
        return held < kPresetClearHoldMs ? kPresetClearHoldMs - held : 0;
    }

    unsigned msUntilDisarm(unsigned nowMs) const {
        if (m_armed < 0) return UINT_MAX;
        const unsigned since = nowMs - m_armedMs;
        return since <= kPerformanceLoadConfirmMs ? kPerformanceLoadConfirmMs + 1 - since : 0;
    }

    void interruptHold(int exceptButton) {
        if (m_held >= 0 && m_held != exceptButton) m_spent = true;
        if (m_armed >= 0 && m_armed != exceptButton) m_armed = -1;
    }

    void cancelHold() { m_spent = true; }

    void abandon() {
        m_held = -1;
        m_spent = true;
        m_armed = -1;
    }

private:
    int m_held = -1;
    int m_armed = -1;
    unsigned m_pressMs = 0;
    unsigned m_armedMs = 0;
    bool m_spent = true;
};

}

#endif

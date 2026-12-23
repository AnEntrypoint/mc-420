#ifndef ALOOP_FROM_THE_TOP_H
#define ALOOP_FROM_THE_TOP_H

#include <algorithm>
#include <cmath>

#include "loop_engine.h"

namespace aloop {

class FromTheTop {
public:
    void hear(float presses) {
        if (presses == m_presses) return;
        const bool oneMore = presses == m_presses + 1.0f;
        const bool putBack = presses == m_fellFrom;
        if (m_listening && oneMore && !putBack) m_waiting = true;
        m_fellFrom = m_listening && presses < m_presses ? m_presses : kNever;
        m_presses = presses;
        m_listening = true;
    }
    bool waiting() const { return m_waiting; }
    void forget() { m_waiting = false; }

    struct Beat {
        double phase;
        double slope;
        double beatLength;
        double masterLength;
        int frames;
    };

    bool beatIsInThisBlock(const Beat& b, bool barIsShared) {
        if (!m_waiting || b.slope <= 0.0 || b.beatLength <= 0.0) return false;
        const double nextBeat = std::ceil(b.phase / b.beatLength - kOnTheBeat) * b.beatLength;
        m_samplesToBeat = std::max(0.0, (nextBeat - b.phase) / b.slope);
        if (m_samplesToBeat >= (double)b.frames) return false;
        m_waiting = false;
        m_top.phaseBefore = b.phase;
        if (barIsShared) {
            m_top.phaseNow = b.phase;
            m_top.phaseAtTop = b.phase + m_samplesToBeat * b.slope;
        } else {
            const double beforeTheTop = m_samplesToBeat * b.slope;
            m_top.phaseNow = beforeTheTop > 0.0 ? b.masterLength - beforeTheTop : 0.0;
            m_top.phaseAtTop = beforeTheTop > 0.0 ? b.masterLength : 0.0;
        }
        return true;
    }
    const LoopEngine::Top& top() const { return m_top; }
    double samplesToBeat() const { return m_samplesToBeat; }

private:
    static constexpr double kOnTheBeat = 1.0e-6;

    static constexpr float kNever = -1.0f;

    float m_presses = kNever;
    float m_fellFrom = kNever;
    bool m_listening = false;
    bool m_waiting = false;
    double m_samplesToBeat = 0.0;
    LoopEngine::Top m_top{ 0.0, 0.0, 0.0 };
};

}

#endif

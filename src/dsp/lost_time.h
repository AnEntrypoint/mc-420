#ifndef ALOOP_LOST_TIME_H
#define ALOOP_LOST_TIME_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

class LostTime {
public:
    static constexpr double kFollow = 1.0 / 256.0;

    void discarded(int frames) { m_discarded += std::max(0, frames); }
    void streamBroke() { m_broke = true; }

    int64_t settle(double capturedFrames, int64_t handledFrames) {
        const double lead = capturedFrames - (double)handledFrames;
        if (!m_primed) {
            m_primed = true;
            m_lead = lead;
            m_discarded = 0;
            m_broke = false;
            return 0;
        }
        const int64_t lost = m_broke ? std::max<int64_t>(0, std::llround(lead - m_lead)) : m_discarded;
        m_discarded = 0;
        m_broke = false;
        m_lead += kFollow * (lead - (double)lost - m_lead);
        return lost;
    }

private:
    bool    m_primed = false;
    bool    m_broke = false;
    int64_t m_discarded = 0;
    double  m_lead = 0.0;
};

}

#endif

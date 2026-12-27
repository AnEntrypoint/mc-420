#ifndef ALOOP_LOST_GRID_H
#define ALOOP_LOST_GRID_H

#include <cmath>
#include <cstdint>

namespace aloop {

class LostGrid {
public:
    void keep(double length, double phase, int64_t at) {
        m_length = length;
        m_phase = phase;
        m_at = at;
    }

    bool resume(double length, int64_t pressed, int64_t now, double speed, double& phase) const {
        if (m_length <= 0.0 || length != m_length || pressed >= m_at) return false;
        phase = std::fmod(m_phase + (double)(now - m_at) * speed, length);
        if (phase < 0.0) phase += length;
        return true;
    }

private:
    double m_length = 0.0;
    double m_phase = 0.0;
    int64_t m_at = 0;
};

}

#endif

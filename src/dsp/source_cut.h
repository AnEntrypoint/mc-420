#ifndef ALOOP_SOURCE_CUT_H
#define ALOOP_SOURCE_CUT_H

#include <algorithm>
#include <cstddef>
#include <vector>

namespace aloop {

class SourceCut {
public:
    void init(int sampleRate, int blockSize) {
        m_step = 1.0f / (kFadeSeconds * (float)sampleRate);
        m_ringSamples = (int)(kRingSeconds * (float)sampleRate);
        m_gain.assign((size_t)blockSize, 1.0f);
        m_live.assign((size_t)blockSize, 0.0f);
        m_harmony.assign((size_t)blockSize, 0.0f);
        m_loops.assign((size_t)blockSize, 0.0f);
    }

    bool cutting() const { return m_cutting; }
    float* removedLive() { return m_ringLeft > 0 ? m_live.data() : nullptr; }

    void cutBeforeTheSends(bool held, float* live, float* loops, float* harmony, int n) {
        m_cutting = held || m_open < 1.0f;
        m_ringLeft = m_cutting ? m_ringSamples : std::max(0, m_ringLeft - n);
        if (!m_cutting) {
            if (m_ringLeft == 0) return;
            std::fill(m_live.begin(), m_live.end(), 0.0f);
            std::fill(m_harmony.begin(), m_harmony.end(), 0.0f);
            return;
        }
        std::copy(live, live + n, m_live.begin());
        std::copy(harmony, harmony + n, m_harmony.begin());
        std::copy(loops, loops + n, m_loops.begin());
        for (int i = 0; i < n; i++) {
            m_open = held ? std::max(0.0f, m_open - m_step) : std::min(1.0f, m_open + m_step);
            m_gain[(size_t)i] = m_open * m_open * (3.0f - 2.0f * m_open);
        }
        silence(live, n);
        silence(loops, n);
        silence(harmony, n);
        for (int i = 0; i < n; i++) {
            m_live[(size_t)i] -= live[i];
            m_harmony[(size_t)i] -= harmony[i];
        }
    }

    void silence(float* x, int n) const {
        if (!m_cutting) return;
        for (int i = 0; i < n; i++) x[i] *= m_gain[(size_t)i];
    }

    void giveBackToTheTake(float* recordTap, int n) const {
        if (m_ringLeft == 0) return;
        for (int i = 0; i < n; i++) recordTap[i] += m_live[(size_t)i] + m_harmony[(size_t)i];
    }

    void giveBackToTheResample(float* loops, int n) const {
        if (m_cutting) std::copy(m_loops.begin(), m_loops.begin() + n, loops);
    }

private:
    static constexpr float kFadeSeconds = 0.008f;
    static constexpr float kRingSeconds = 0.02f;

    float m_step = 0.0f;
    float m_open = 1.0f;
    bool m_cutting = false;
    int m_ringSamples = 0;
    int m_ringLeft = 0;
    std::vector<float> m_gain, m_live, m_harmony, m_loops;
};

}

#endif

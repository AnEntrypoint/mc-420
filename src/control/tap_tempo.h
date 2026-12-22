#ifndef ALOOP_TAP_TEMPO_H
#define ALOOP_TAP_TEMPO_H

#include <algorithm>
#include <cstdint>

namespace aloop {

class TapTempo {
public:
    static constexpr int kTapsNeeded = 4;
    static constexpr int kTapsKept = 8;
    static constexpr double kSlowestBpm = 40.0;
    static constexpr double kFastestBpm = 240.0;

    double tap(int64_t atMicros) {
        static constexpr double kJitter = 1.05;
        const int64_t gap = atMicros - m_at[newest()];
        if (m_count > 0 && (gap > (int64_t)(60.0e6 * kJitter / kSlowestBpm) || gap < (int64_t)(60.0e6 / (kJitter * kFastestBpm)) || !steady(gap))) m_count = 0;
        if (m_count == kTapsKept) {
            for (int i = 1; i < kTapsKept; i++) m_at[i - 1] = m_at[i];
            m_count--;
        }
        m_at[m_count++] = atMicros;
        if (m_count < kTapsNeeded) return 0.0;
        return std::clamp(60.0e6 * (double)(m_count - 1) / (double)(m_at[m_count - 1] - m_at[0]), kSlowestBpm, kFastestBpm);
    }

private:
    int newest() const { return m_count > 0 ? m_count - 1 : 0; }
    bool steady(int64_t gap) const {
        if (m_count < 2) return true;
        const int64_t usual = (m_at[m_count - 1] - m_at[0]) / (m_count - 1);
        return gap * 4 > usual * 3 && gap * 3 < usual * 4;
    }

    int64_t m_at[kTapsKept] = {};
    int m_count = 0;
};

}

#endif

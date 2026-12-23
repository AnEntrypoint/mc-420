#ifndef ALOOP_GAP_WITNESS_H
#define ALOOP_GAP_WITNESS_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace aloop {

struct GapReport {
    uint64_t atSample = 0;
    int secondsAfterStart = 0;
    float delayBefore = 0.0f;
    int lowestQueueFrames = 0;
    int longestIntervalUs = 0;
    int workInItUs = 0;
};

class GapWitness {
public:
    static constexpr int kSecondsKept = 6;

    explicit GapWitness(int blocksPerSecond) : m_blocksPerSecond(std::max(1, blocksPerSecond)) { streamsStarted(); }

    void streamsStarted() {
        m_seconds.fill(Second{});
        m_at = 0;
        m_blocks = 0;
        m_secondsRun = 0;
        m_haveWrite = false;
    }

    void block(double writeMicros, double workMicros, int queuedFrames, double roundTripFrames) {
        if (m_blocks == m_blocksPerSecond) {
            m_blocks = 0;
            ++m_secondsRun;
            m_at = (m_at + 1) % m_seconds.size();
            m_seconds[m_at] = Second{};
        }
        Second& now = m_seconds[m_at];
        const double interval = m_haveWrite ? writeMicros - m_lastWriteMicros : 0.0;
        if (interval > now.longestMicros) {
            now.longestMicros = interval;
            now.workMicros = workMicros;
        }
        now.lowestQueue = now.blocks == 0 ? queuedFrames : std::min(now.lowestQueue, queuedFrames);
        now.delaySum += roundTripFrames;
        ++now.blocks;
        ++m_blocks;
        m_lastWriteMicros = writeMicros;
        m_haveWrite = true;
    }

    GapReport report(uint64_t atSample) const {
        GapReport gap;
        gap.atSample = atSample;
        gap.secondsAfterStart = m_secondsRun;
        bool first = true;
        double longest = 0.0;
        for (size_t k = 1; k <= m_seconds.size(); k++) {
            const Second& s = m_seconds[(m_at + k) % m_seconds.size()];
            if (s.blocks == 0) continue;
            if (first) gap.delayBefore = (float)(s.delaySum / (double)s.blocks);
            gap.lowestQueueFrames = first ? s.lowestQueue : std::min(gap.lowestQueueFrames, s.lowestQueue);
            first = false;
            if (s.longestMicros <= longest) continue;
            longest = s.longestMicros;
            gap.longestIntervalUs = (int)s.longestMicros;
            gap.workInItUs = (int)s.workMicros;
        }
        return gap;
    }

private:
    struct Second {
        double longestMicros = 0.0;
        double workMicros = 0.0;
        double delaySum = 0.0;
        int lowestQueue = 0;
        int blocks = 0;
    };

    std::array<Second, (size_t)kSecondsKept> m_seconds{};
    size_t m_at = 0;
    int m_blocksPerSecond;
    int m_blocks = 0;
    int m_secondsRun = 0;
    double m_lastWriteMicros = 0.0;
    bool m_haveWrite = false;
};

}

#endif

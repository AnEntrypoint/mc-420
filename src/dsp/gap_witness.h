#ifndef ALOOP_GAP_WITNESS_H
#define ALOOP_GAP_WITNESS_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace aloop {

struct LateBlocks {
    static constexpr int kBounds = 6;
    static constexpr int kUpToMicros[kBounds] = {1600, 1900, 2050, 2300, 3000, 4000};
    uint32_t longerThan[kBounds] = {};
    int lowestQueueOfTheMinute = 0;
    int lastSeconds = 0;
    int lastMicros = 0;
};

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
        m_late = LateBlocks{};
        m_lowestSoFar = kNoQueue;
    }

    const LateBlocks& late() const { return m_late; }

    void block(double writeMicros, double workMicros, int queuedFrames, double roundTripFrames) {
        if (m_blocks == m_blocksPerSecond) {
            m_blocks = 0;
            ++m_secondsRun;
            if (m_secondsRun % 60 == 0) {
                m_late.lowestQueueOfTheMinute = m_lowestSoFar;
                m_lowestSoFar = kNoQueue;
            }
            m_at = (m_at + 1) % m_seconds.size();
            m_seconds[m_at] = Second{};
        }
        Second& now = m_seconds[m_at];
        const double interval = m_haveWrite ? writeMicros - m_lastWriteMicros : 0.0;
        m_lowestSoFar = std::min(m_lowestSoFar, queuedFrames);
        if (interval > (double)LateBlocks::kUpToMicros[0]) countLate(interval);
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
    static constexpr int kNoQueue = 1 << 20;

    void countLate(double interval) {
        for (int k = 0; k < LateBlocks::kBounds && interval > (double)LateBlocks::kUpToMicros[k]; k++) ++m_late.longerThan[k];
        if (interval <= (double)LateBlocks::kUpToMicros[2]) return;
        m_late.lastSeconds = m_secondsRun;
        m_late.lastMicros = (int)interval;
    }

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
    LateBlocks m_late;
    int m_lowestSoFar = kNoQueue;
};

}

#endif

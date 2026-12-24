#ifndef ALOOP_BLOCK_FLIGHT_H
#define ALOOP_BLOCK_FLIGHT_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aloop {

enum class BlockMark : uint16_t {
    CaptureBroke = 1,
    PlaybackBroke = 2,
    FramesSkipped = 4,
    Concealed = 8,
    RanOver = 16,
    ClockHeld = 32,
    SynthFellBack = 64,
    LoopsRecording = 128,
    Playing = 256,
    All = 511
};

struct BlockTimes {
    static constexpr int kMicrosBits = 13, kPressBits = 16, kMarkBits = 9;
    static constexpr uint32_t kMostMicros = (1u << kMicrosBits) - 1;
    static_assert(3 * kMicrosBits + kPressBits + kMarkBits == 64);

    uint32_t workMicros = 0;
    uint32_t cpuMicros = 0;
    uint32_t lateMicros = 0;
    uint16_t pressesWritten = 0;
    uint16_t marks = 0;

    void mark(BlockMark m) { marks |= (uint16_t)m; }
    bool marked(BlockMark m) const { return (marks & (uint16_t)m) != 0; }
    uint32_t heldUpMicros() const { return workMicros > cpuMicros ? workMicros - cpuMicros : 0; }

    void write(uint8_t (&said)[8]) const {
        const uint64_t packed = (uint64_t)std::min(workMicros, kMostMicros)
            | (uint64_t)std::min(cpuMicros, kMostMicros) << kMicrosBits
            | (uint64_t)std::min(lateMicros, kMostMicros) << (2 * kMicrosBits)
            | (uint64_t)pressesWritten << (3 * kMicrosBits)
            | (uint64_t)(marks & (uint16_t)BlockMark::All) << (3 * kMicrosBits + kPressBits);
        for (int i = 0; i < 8; i++) said[i] = (uint8_t)(packed >> (8 * i));
    }

    static BlockTimes read(const uint8_t (&said)[8]) {
        uint64_t packed = 0;
        for (int i = 0; i < 8; i++) packed |= (uint64_t)said[i] << (8 * i);
        BlockTimes t;
        t.workMicros = (uint32_t)packed & kMostMicros;
        t.cpuMicros = (uint32_t)(packed >> kMicrosBits) & kMostMicros;
        t.lateMicros = (uint32_t)(packed >> (2 * kMicrosBits)) & kMostMicros;
        t.pressesWritten = (uint16_t)(packed >> (3 * kMicrosBits));
        t.marks = (uint16_t)(packed >> (3 * kMicrosBits + kPressBits)) & (uint16_t)BlockMark::All;
        return t;
    }
};

struct LongestBlocks {
    struct One {
        uint32_t workMicros = 0;
        uint32_t cpuMicros = 0;
        uint64_t frame = 0;
    };
    One sinceStart;
    One lastMinute;
    uint32_t latestStartMicros = 0;
    uint32_t latestStartLastMinute = 0;
    uint64_t ranOver = 0;
    uint64_t blocks = 0;
};

class BlockRecord {
public:
    static constexpr int kSeconds = 60;

    void configure(int sampleRate, int blockFrames) {
        m_blocksPerSecond = std::max(1, sampleRate / std::max(1, blockFrames));
        m_allowedMicros = (uint32_t)((uint64_t)blockFrames * 1000000u / (uint32_t)std::max(1, sampleRate));
        m_seconds.fill(Second{});
        m_at = 0;
        m_blocks = 0;
        m_told = LongestBlocks{};
    }

    bool observe(BlockTimes& t, uint64_t frame) {
        if (t.workMicros > m_allowedMicros) {
            t.mark(BlockMark::RanOver);
            m_told.ranOver++;
        }
        m_told.blocks++;
        const LongestBlocks::One now{ t.workMicros, t.cpuMicros, frame };
        Second& s = m_seconds[(size_t)m_at];
        longer(m_told.sinceStart, now);
        longer(m_told.lastMinute, now);
        longer(s.longest, now);
        m_told.latestStartMicros = std::max(m_told.latestStartMicros, t.lateMicros);
        m_told.latestStartLastMinute = std::max(m_told.latestStartLastMinute, t.lateMicros);
        s.latest = std::max(s.latest, t.lateMicros);
        if (++m_blocks < m_blocksPerSecond) return false;
        m_blocks = 0;
        m_at = (m_at + 1) % kSeconds;
        m_seconds[(size_t)m_at] = Second{};
        m_told.lastMinute = LongestBlocks::One{};
        m_told.latestStartLastMinute = 0;
        for (const Second& kept : m_seconds) {
            longer(m_told.lastMinute, kept.longest);
            m_told.latestStartLastMinute = std::max(m_told.latestStartLastMinute, kept.latest);
        }
        return true;
    }

    const LongestBlocks& told() const { return m_told; }
    uint32_t allowedMicros() const { return m_allowedMicros; }

private:
    struct Second {
        LongestBlocks::One longest;
        uint32_t latest = 0;
    };

    static void longer(LongestBlocks::One& kept, const LongestBlocks::One& now) {
        if (now.workMicros > kept.workMicros) kept = now;
    }

    std::array<Second, (size_t)kSeconds> m_seconds{};
    LongestBlocks m_told;
    int m_at = 0;
    int m_blocks = 0;
    int m_blocksPerSecond = 750;
    uint32_t m_allowedMicros = 1333;
};

class StateSum {
public:
    void add(uint32_t v) {
        for (int i = 0; i < 4; i++) {
            m_hash ^= (v >> (8 * i)) & 0xffu;
            m_hash *= 16777619u;
        }
    }
    void addSound(const float* x, int n) {
        for (int i = 0; i < n; i++) m_energy += (double)x[i] * (double)x[i];
        m_frames += (uint64_t)n;
    }

    void write(uint8_t (&said)[8]) const {
        const float loud = level();
        std::memcpy(said, &m_hash, sizeof m_hash);
        std::memcpy(said + 4, &loud, sizeof loud);
    }
    float level() const { return m_frames ? (float)std::sqrt(m_energy / (double)m_frames) : 0.0f; }
    uint32_t hash() const { return m_hash; }
    void restart() { *this = StateSum{}; }

private:
    uint32_t m_hash = 2166136261u;
    double m_energy = 0.0;
    uint64_t m_frames = 0;
};

}

#endif

#ifndef ALOOP_LOOP_STRIP_H
#define ALOOP_LOOP_STRIP_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aloop {

enum class LoopValue : uint8_t { Level, Filter, Delay, Reverb, Pitch, Decay, Drive, Start };
inline constexpr int kLoopValues = 8;
inline constexpr int kLoopsWithValues = 20;
inline constexpr std::array<float, (size_t)kLoopValues> kLoopValueRests{ 1.0f, 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f };

constexpr bool isASend(LoopValue v) { return v == LoopValue::Delay || v == LoopValue::Reverb; }

inline constexpr const char* kLoopValueNames[kLoopValues] = { "level", "filter", "delay", "reverb", "pitch", "decay", "drive", "start" };

class LoopStrip {
public:
    LoopStrip() {
        for (auto& loop : m_now) for (int v = 0; v < kLoopValues; v++) loop[(size_t)v].store(kLoopValueRests[(size_t)v], std::memory_order_relaxed);
    }

    void set(int loop, LoopValue v, float now) {
        m_now[(size_t)loop][(size_t)v].store(now, std::memory_order_relaxed);
        if (anyButTheLevelIsAway(loop)) m_away.fetch_or(1u << loop, std::memory_order_release);
        else m_away.fetch_and(~(1u << loop), std::memory_order_release);
    }
    void copyFrom(const LoopStrip& other) {
        m_away.store(other.loopsAwayFromRest(), std::memory_order_release);
        for (int loop = 0; loop < kLoopsWithValues; loop++) for (int v = 0; v < kLoopValues; v++) m_now[(size_t)loop][(size_t)v].store(other.now(loop, (LoopValue)v), std::memory_order_relaxed);
    }
    uint32_t loopsAwayFromRest() const { return m_away.load(std::memory_order_acquire); }
    float now(int loop, LoopValue v) const { return m_now[(size_t)loop][(size_t)v].load(std::memory_order_relaxed); }

    void audioPlays(LoopValue v) { m_heard.fetch_or(1u << (int)v, std::memory_order_release); }
    bool isHeard(LoopValue v) const { return m_heard.load(std::memory_order_acquire) >> (int)v & 1u; }

private:
    bool anyButTheLevelIsAway(int loop) const {
        for (int v = (int)LoopValue::Level + 1; v < kLoopValues; v++) if (now(loop, (LoopValue)v) != kLoopValueRests[(size_t)v]) return true;
        return false;
    }

    std::array<std::array<std::atomic<float>, (size_t)kLoopValues>, (size_t)kLoopsWithValues> m_now;
    std::atomic<uint32_t> m_away{ 0 };
    std::atomic<uint32_t> m_heard{ 1u << (int)LoopValue::Level };
};

inline LoopStrip& loopStrip() {
    static LoopStrip strip;
    return strip;
}

}

#endif

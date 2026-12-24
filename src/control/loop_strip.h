#ifndef ALOOP_LOOP_STRIP_H
#define ALOOP_LOOP_STRIP_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aloop {

enum class LoopValue : uint8_t { Level, Filter, Delay, Reverb, Pitch, Decay, Pan, Start };
inline constexpr int kLoopValues = 8;
inline constexpr int kLoopsWithValues = 20;
inline constexpr std::array<float, (size_t)kLoopValues> kLoopValueRests{ 1.0f, 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 0.5f, 0.0f };

constexpr bool isASend(LoopValue v) { return v == LoopValue::Delay || v == LoopValue::Reverb; }

inline constexpr const char* kLoopValueNames[kLoopValues] = { "level", "filter", "delay", "reverb", "pitch", "decay", "pan", "start" };

class LoopStrip {
public:
    LoopStrip() { for (int loop = 0; loop < kLoopsWithValues; loop++) for (int v = 0; v < kLoopValues; v++) set(loop, (LoopValue)v, kLoopValueRests[(size_t)v]); }

    void set(int loop, LoopValue v, float now) { m_now[(size_t)loop][(size_t)v].store(now, std::memory_order_relaxed); }
    float now(int loop, LoopValue v) const { return m_now[(size_t)loop][(size_t)v].load(std::memory_order_relaxed); }

    void audioPlays(LoopValue v) { m_heard.fetch_or(1u << (int)v, std::memory_order_release); }
    bool isHeard(LoopValue v) const { return m_heard.load(std::memory_order_acquire) >> (int)v & 1u; }

private:
    std::array<std::array<std::atomic<float>, (size_t)kLoopValues>, (size_t)kLoopsWithValues> m_now;
    std::atomic<uint32_t> m_heard{ 1u << (int)LoopValue::Level };
};

inline LoopStrip& loopStrip() {
    static LoopStrip strip;
    return strip;
}

}

#endif

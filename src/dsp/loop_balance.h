#ifndef ALOOP_LOOP_BALANCE_H
#define ALOOP_LOOP_BALANCE_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aloop {

struct LoopRide {
    static constexpr float kJoinsAt = 0.25f;

    float at = 1.0f;
    float volume = 1.0f;
    float top = 1.0f;
    bool joined = true;

    static constexpr LoopRide inBalance(float share) { return LoopRide{ 1.0f, share, share, true }; }
    static constexpr LoopRide louderThanTheRest(float volume, float allLoops) {
        return LoopRide{ allLoops < kJoinsAt ? kJoinsAt : allLoops, volume, 1.0f, allLoops >= kJoinsAt };
    }
    constexpr void joinAbove(float allLoops) { joined = joined || allLoops >= at; }
    constexpr float volumeWith(float allLoops) const {
        if (allLoops > at) return volume + (top - volume) * (allLoops - at) / (1.0f - at);
        return joined ? volume * (allLoops / at) : volume;
    }
    constexpr bool plausible() const { return at > 0.0f && at <= 1.0f && volume >= 0.0f && volume <= 1.0f && top >= 0.0f && top <= 1.0f; }
};

struct LoopBalance {
    static constexpr int kLoops = 20;
    static constexpr float kUnknown = -1.0f;

    float allLoops = kUnknown;
    std::array<LoopRide, kLoops> ride{};

    bool known() const {
        if (!(allLoops >= 0.0f && allLoops <= 1.0f)) return false;
        for (const LoopRide& r : ride) if (!r.plausible()) return false;
        return true;
    }
};

class SharedLoopBalance {
public:
    void write(const LoopBalance& b) {
        const uint32_t before = m_version.load(std::memory_order_relaxed);
        m_version.store(before + 1u, std::memory_order_relaxed);
        size_t at = 0;
        m_values[at++].store(b.allLoops, std::memory_order_release);
        for (const LoopRide& r : b.ride)
            for (const float v : { r.at, r.volume, r.top, r.joined ? 1.0f : 0.0f }) m_values[at++].store(v, std::memory_order_release);
        m_version.store(before + 2u, std::memory_order_release);
    }

    uint32_t version() const { return m_version.load(std::memory_order_relaxed); }

    bool read(LoopBalance& out, uint32_t& version) const {
        const uint32_t before = m_version.load(std::memory_order_acquire);
        if (before & 1u) return false;
        LoopBalance b;
        size_t at = 0;
        b.allLoops = m_values[at++].load(std::memory_order_acquire);
        for (LoopRide& r : b.ride) {
            r.at = m_values[at++].load(std::memory_order_acquire);
            r.volume = m_values[at++].load(std::memory_order_acquire);
            r.top = m_values[at++].load(std::memory_order_acquire);
            r.joined = m_values[at++].load(std::memory_order_acquire) >= 0.5f;
        }
        if (m_version.load(std::memory_order_relaxed) != before) return false;
        out = b;
        version = before;
        return true;
    }

private:
    std::atomic<uint32_t> m_version{0};
    std::array<std::atomic<float>, 1 + 4 * LoopBalance::kLoops> m_values{};
};

inline SharedLoopBalance& liveLoopBalance() {
    static SharedLoopBalance balance;
    return balance;
}

}

#endif

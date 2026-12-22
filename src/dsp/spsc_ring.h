#ifndef ALOOP_SPSC_RING_H
#define ALOOP_SPSC_RING_H

#include <atomic>
#include <cstdint>

namespace aloop {

template <typename T, uint32_t kSize>
class SpscRing {
    static_assert(kSize > 0 && (kSize & (kSize - 1)) == 0, "the index wraps at 2^32, so the size must divide it");

public:
    bool push(const T& v) {
        const uint32_t h = m_head.load(std::memory_order_relaxed);
        if (h - m_tail.load(std::memory_order_acquire) >= kSize) return false;
        m_slot[h % kSize] = v;
        m_head.store(h + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        const uint32_t t = m_tail.load(std::memory_order_relaxed);
        if (t == m_head.load(std::memory_order_acquire)) return false;
        v = m_slot[t % kSize];
        m_tail.store(t + 1, std::memory_order_release);
        return true;
    }
    bool empty() const { return m_tail.load(std::memory_order_relaxed) == m_head.load(std::memory_order_acquire); }

private:
    T m_slot[kSize] = {};
    std::atomic<uint32_t> m_head{0};
    std::atomic<uint32_t> m_tail{0};
};

}

#endif

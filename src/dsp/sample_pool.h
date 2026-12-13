#ifndef ALOOP_SAMPLE_POOL_H
#define ALOOP_SAMPLE_POOL_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace aloop {

class SamplePool {
public:
    static constexpr int kChunkShift = 12;
    static constexpr int kChunkSamples = 1 << kChunkShift;
    static constexpr int kChunkMask = kChunkSamples - 1;
    static constexpr uint32_t kNone = 0xFFFFFFFFu;

    SamplePool() = default;
    SamplePool(const SamplePool&) = delete;
    SamplePool& operator=(const SamplePool&) = delete;
    ~SamplePool() { destroy(); }

    bool init(size_t bytes, bool futureLocked = false);
    void destroy();
    void populate();

    uint32_t acquire() {
        uint64_t head = m_head.load(std::memory_order_acquire);
        for (;;) {
            uint32_t idx = (uint32_t)head;
            if (idx == kNone) { m_exhausted.fetch_add(1, std::memory_order_relaxed); return kNone; }
            uint32_t nxt = m_next[idx].load(std::memory_order_relaxed);
            uint64_t want = ((head >> 32) + 1) << 32 | nxt;
            if (m_head.compare_exchange_weak(head, want, std::memory_order_acq_rel, std::memory_order_acquire)) {
                m_free.fetch_sub(1, std::memory_order_relaxed);
                std::memset(chunk(idx), 0, sizeof(float) * kChunkSamples);
                return idx;
            }
        }
    }

    void release(uint32_t idx) {
        if (idx >= m_count) return;
        uint64_t head = m_head.load(std::memory_order_acquire);
        for (;;) {
            m_next[idx].store((uint32_t)head, std::memory_order_relaxed);
            uint64_t want = ((head >> 32) + 1) << 32 | idx;
            if (m_head.compare_exchange_weak(head, want, std::memory_order_acq_rel, std::memory_order_acquire)) {
                m_free.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
    }

    float* chunk(uint32_t idx) const { return m_base + ((size_t)idx << kChunkShift); }
    uint32_t totalChunks() const { return m_count; }
    uint32_t freeChunks() const { return m_free.load(std::memory_order_relaxed); }
    uint64_t exhaustedCount() const { return m_exhausted.load(std::memory_order_relaxed); }
    bool locked() const { return m_locked; }
    size_t bytes() const { return (size_t)m_count * sizeof(float) * kChunkSamples; }

private:
    float* m_base = nullptr;
    size_t m_mapBytes = 0;
    bool m_mapped = false;
    std::atomic<bool> m_locked{false};
    uint32_t m_count = 0;
    std::atomic<uint32_t>* m_next = nullptr;
    std::atomic<uint64_t> m_head{kNone};
    std::atomic<uint32_t> m_free{0};
    std::atomic<uint64_t> m_exhausted{0};
};

void samplePoolConfigure(size_t bytes, bool futureLocked = false);

SamplePool& samplePool();

size_t samplePoolDefaultBytes();

class PoolTrack {
public:
    PoolTrack() = default;
    PoolTrack(const PoolTrack&) = delete;
    PoolTrack& operator=(const PoolTrack&) = delete;
    ~PoolTrack() { clear(); delete[] m_map; }

    void reserve(SamplePool* pool, int maxSamples) {
        clear();
        delete[] m_map;
        m_pool = pool;
        m_maxSamples = maxSamples;
        m_slots = (maxSamples + SamplePool::kChunkMask) >> SamplePool::kChunkShift;
        m_map = new uint32_t[(size_t)m_slots];
        for (int i = 0; i < m_slots; i++) m_map[i] = SamplePool::kNone;
        m_held = 0;
    }

    int maxSamples() const { return m_maxSamples; }
    int chunksHeld() const { return m_held; }
    bool empty() const { return m_held == 0; }

    float read(int idx) const {
        if ((unsigned)idx >= (unsigned)m_maxSamples) return 0.0f;
        uint32_t c = m_map[idx >> SamplePool::kChunkShift];
        return c == SamplePool::kNone ? 0.0f : m_pool->chunk(c)[idx & SamplePool::kChunkMask];
    }

    void read4(int first, float* out) const {
        const int last = first + 3;
        if (first >= 0 && last < m_maxSamples && (first >> SamplePool::kChunkShift) == (last >> SamplePool::kChunkShift)) {
            uint32_t c = m_map[first >> SamplePool::kChunkShift];
            if (c == SamplePool::kNone) { out[0] = out[1] = out[2] = out[3] = 0.0f; return; }
            const float* p = m_pool->chunk(c) + (first & SamplePool::kChunkMask);
            out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
            return;
        }
        out[0] = read(first); out[1] = read(first + 1); out[2] = read(first + 2); out[3] = read(first + 3);
    }

    const float* chunkAt(int slot) const {
        uint32_t c = m_map[slot];
        return c == SamplePool::kNone ? nullptr : m_pool->chunk(c);
    }

    bool write(int idx, float v) {
        if ((unsigned)idx >= (unsigned)m_maxSamples) return false;
        uint32_t& c = m_map[idx >> SamplePool::kChunkShift];
        if (c == SamplePool::kNone) {
            if (v == 0.0f) return true;
            c = m_pool->acquire();
            if (c == SamplePool::kNone) return false;
            m_held++;
        }
        m_pool->chunk(c)[idx & SamplePool::kChunkMask] = v;
        return true;
    }

    void clear() {
        if (!m_map || m_held == 0) return;
        for (int i = 0; i < m_slots; i++) {
            if (m_map[i] != SamplePool::kNone) { m_pool->release(m_map[i]); m_map[i] = SamplePool::kNone; }
        }
        m_held = 0;
    }

    void releaseFrom(int firstSample) {
        if (!m_map || m_held == 0) return;
        int first = (firstSample + SamplePool::kChunkMask) >> SamplePool::kChunkShift;
        if (first < 0) first = 0;
        for (int i = first; i < m_slots; i++) {
            if (m_map[i] != SamplePool::kNone) { m_pool->release(m_map[i]); m_map[i] = SamplePool::kNone; m_held--; }
        }
    }

    bool copyChunkFrom(const PoolTrack& src, int slot) {
        if (!m_map || !src.m_map || slot < 0 || slot >= m_slots || slot >= src.m_slots) return false;
        if (src.m_map[slot] == SamplePool::kNone) return true;
        const uint32_t dst = m_pool->acquire();
        if (dst == SamplePool::kNone) return false;
        std::memcpy(m_pool->chunk(dst), src.m_pool->chunk(src.m_map[slot]), sizeof(float) * SamplePool::kChunkSamples);
        m_map[slot] = dst;
        m_held++;
        return true;
    }

    void swapStorage(PoolTrack& other) {
        std::swap(m_pool, other.m_pool);
        std::swap(m_map, other.m_map);
        std::swap(m_slots, other.m_slots);
        std::swap(m_maxSamples, other.m_maxSamples);
        std::swap(m_held, other.m_held);
    }

private:
    SamplePool* m_pool = nullptr;
    uint32_t* m_map = nullptr;
    int m_slots = 0;
    int m_maxSamples = 0;
    int m_held = 0;
};

}

#endif

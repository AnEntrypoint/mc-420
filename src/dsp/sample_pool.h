#ifndef ALOOP_SAMPLE_POOL_H
#define ALOOP_SAMPLE_POOL_H

#include <atomic>
#include <cmath>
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
        m_top = 0;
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

    void copyRange(int first, int count, float* out) const {
        for (int k = 0; k < count;) {
            const int idx = first + k;
            if ((unsigned)idx >= (unsigned)m_maxSamples) { out[k++] = 0.0f; continue; }
            const int slot = idx >> SamplePool::kChunkShift;
            const int within = idx & SamplePool::kChunkMask;
            int run = SamplePool::kChunkSamples - within;
            if (run > count - k) run = count - k;
            if (idx + run > m_maxSamples) run = m_maxSamples - idx;
            const uint32_t c = m_map[slot];
            if (c == SamplePool::kNone) std::memset(out + k, 0, sizeof(float) * (size_t)run);
            else std::memcpy(out + k, m_pool->chunk(c) + within, sizeof(float) * (size_t)run);
            k += run;
        }
    }

    const float* chunkAt(int slot) const {
        uint32_t c = m_map[slot];
        return c == SamplePool::kNone ? nullptr : m_pool->chunk(c);
    }

    bool write(int idx, float v) {
        if ((unsigned)idx >= (unsigned)m_maxSamples) return false;
        const int slot = idx >> SamplePool::kChunkShift;
        uint32_t& c = m_map[slot];
        if (c == SamplePool::kNone) {
            if (v == 0.0f) return true;
            c = m_pool->acquire();
            if (c == SamplePool::kNone) return false;
            m_held++;
            if (slot >= m_top) m_top = slot + 1;
        }
        m_pool->chunk(c)[idx & SamplePool::kChunkMask] = v;
        return true;
    }

    int writeRange(int first, const float* src, int count) {
        if (count <= 0) return 0;
        const int lo = first < 0 ? 0 : first;
        const long long wantedEnd = (long long)first + count;
        const int hi = wantedEnd < (long long)m_maxSamples ? (int)wantedEnd : m_maxSamples;
        int dropped = count - (hi > lo ? hi - lo : 0);
        for (int idx = lo; idx < hi;) {
            const int slot = idx >> SamplePool::kChunkShift;
            const int within = idx & SamplePool::kChunkMask;
            const int room = SamplePool::kChunkSamples - within;
            const int run = hi - idx < room ? hi - idx : room;
            const float* in = src + (idx - first);
            uint32_t& c = m_map[slot];
            int leadingZeros = 0;
            if (c == SamplePool::kNone) {
                while (leadingZeros < run && in[leadingZeros] == 0.0f) leadingZeros++;
                if (leadingZeros < run) {
                    c = m_pool->acquire();
                    if (c == SamplePool::kNone) {
                        for (int k = leadingZeros; k < run; k++) dropped += in[k] != 0.0f;
                        leadingZeros = run;
                    } else {
                        m_held++;
                        if (slot >= m_top) m_top = slot + 1;
                    }
                }
            }
            if (leadingZeros < run)
                std::memcpy(m_pool->chunk(c) + within + leadingZeros, in + leadingZeros, sizeof(float) * (size_t)(run - leadingZeros));
            idx += run;
        }
        return dropped;
    }

    void clear() {
        if (!m_map || m_held == 0) return;
        for (int i = 0; i < m_top; i++) {
            if (m_map[i] != SamplePool::kNone) { m_pool->release(m_map[i]); m_map[i] = SamplePool::kNone; }
        }
        m_held = 0;
        m_top = 0;
    }

    void releaseOutside(int firstSample, int endSample) {
        if (!m_map || m_held == 0) return;
        const int keepFirst = firstSample < 0 ? 0 : firstSample >> SamplePool::kChunkShift;
        const int keepEnd = endSample < 0 ? 0 : (endSample + SamplePool::kChunkMask) >> SamplePool::kChunkShift;
        for (int i = 0; i < m_top; i++) {
            if (i >= keepFirst && i < keepEnd) continue;
            if (m_map[i] != SamplePool::kNone) { m_pool->release(m_map[i]); m_map[i] = SamplePool::kNone; m_held--; }
        }
        if (m_top > keepEnd) m_top = keepEnd;
    }

    int firstMagnitudeAtLeast(int from, int to, float magnitude) const {
        if (from < 0) from = 0;
        if (to > m_maxSamples) to = m_maxSamples;
        for (int idx = from; idx < to;) {
            const int slot = idx >> SamplePool::kChunkShift;
            const int slotEnd = (slot + 1) << SamplePool::kChunkShift;
            const int runEnd = to < slotEnd ? to : slotEnd;
            const uint32_t c = m_map[slot];
            if (c != SamplePool::kNone) {
                const float* run = m_pool->chunk(c) + (idx & SamplePool::kChunkMask);
                const int found = firstMagnitudeAtLeastIn(run, runEnd - idx, magnitude);
                if (found >= 0) return idx + found;
            }
            idx = runEnd;
        }
        return -1;
    }

    int lastMagnitudeAtLeast(int to, float magnitude) const {
        if (to > m_maxSamples) to = m_maxSamples;
        for (int end = to; end > 0;) {
            const int slot = (end - 1) >> SamplePool::kChunkShift;
            const int slotStart = slot << SamplePool::kChunkShift;
            const uint32_t c = m_map[slot];
            if (c != SamplePool::kNone) {
                const float* run = m_pool->chunk(c);
                const int found = lastMagnitudeAtLeastIn(run, end - slotStart, magnitude);
                if (found >= 0) return slotStart + found;
            }
            end = slotStart;
        }
        return -1;
    }

    bool copyChunkFrom(const PoolTrack& src, int srcFirstSample, int dstSlot) {
        if (!m_map || !src.m_map || srcFirstSample < 0 || dstSlot < 0 || dstSlot >= m_slots) return false;
        const int headSlot = srcFirstSample >> SamplePool::kChunkShift;
        const int within = srcFirstSample & SamplePool::kChunkMask;
        const uint32_t head = headSlot < src.m_slots ? src.m_map[headSlot] : SamplePool::kNone;
        const uint32_t tail = within != 0 && headSlot + 1 < src.m_slots ? src.m_map[headSlot + 1] : SamplePool::kNone;
        if (head == SamplePool::kNone && tail == SamplePool::kNone) return true;
        const uint32_t dst = m_pool->acquire();
        if (dst == SamplePool::kNone) return false;
        float* out = m_pool->chunk(dst);
        const int headCount = SamplePool::kChunkSamples - within;
        if (head != SamplePool::kNone) std::memcpy(out, src.m_pool->chunk(head) + within, sizeof(float) * (size_t)headCount);
        if (tail != SamplePool::kNone) std::memcpy(out + headCount, src.m_pool->chunk(tail), sizeof(float) * (size_t)within);
        m_map[dstSlot] = dst;
        m_held++;
        if (dstSlot >= m_top) m_top = dstSlot + 1;
        return true;
    }

    void swapStorage(PoolTrack& other) {
        std::swap(m_pool, other.m_pool);
        std::swap(m_map, other.m_map);
        std::swap(m_slots, other.m_slots);
        std::swap(m_maxSamples, other.m_maxSamples);
        std::swap(m_held, other.m_held);
        std::swap(m_top, other.m_top);
    }

private:
    static constexpr int kScanGroup = 16;

    static int firstMagnitudeAtLeastIn(const float* run, int count, float magnitude) {
        int k = 0;
        for (; k + kScanGroup <= count; k += kScanGroup) {
            int hit = 0;
            for (int j = 0; j < kScanGroup; j++) hit |= std::fabs(run[k + j]) >= magnitude;
            if (hit) break;
        }
        for (; k < count; k++) if (std::fabs(run[k]) >= magnitude) return k;
        return -1;
    }

    static int lastMagnitudeAtLeastIn(const float* run, int count, float magnitude) {
        int k = count;
        for (; k - kScanGroup >= 0; k -= kScanGroup) {
            int hit = 0;
            for (int j = 0; j < kScanGroup; j++) hit |= std::fabs(run[k - kScanGroup + j]) >= magnitude;
            if (hit) break;
        }
        for (k--; k >= 0; k--) if (std::fabs(run[k]) >= magnitude) return k;
        return -1;
    }

    SamplePool* m_pool = nullptr;
    uint32_t* m_map = nullptr;
    int m_slots = 0;
    int m_maxSamples = 0;
    int m_held = 0;
    int m_top = 0;
};

}

#endif

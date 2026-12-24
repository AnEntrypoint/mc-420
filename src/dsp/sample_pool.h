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

    static constexpr size_t kJournalSlotBytes = 256 * 1024;
    static constexpr const char* kSharedPathVariable = "ALOOP_SHARED_POOL";

    struct JournalRecovery {
        bool found = false;
        uint64_t sequence = 0;
        size_t bytes = 0;
    };

    SamplePool() = default;
    SamplePool(const SamplePool&) = delete;
    SamplePool& operator=(const SamplePool&) = delete;
    ~SamplePool() { destroy(); }

    bool init(size_t bytes, bool futureLocked = false, size_t journalSlotBytes = kJournalSlotBytes);
    bool initShared(const char* path, size_t bytes, bool futureLocked = false, size_t journalSlotBytes = kJournalSlotBytes);
    void destroy();
    void populate();

    bool adopt(const uint32_t* chunks, size_t count);
    bool publishJournal(const void* payload, size_t bytes);
    JournalRecovery recoverJournal(void* out, size_t capacity) const;

    bool shared() const { return m_sharedFd >= 0; }
    bool resumed() const { return m_resumed; }
    uint64_t generation() const { return m_generation; }
    uint64_t recoveredJournalSequence() const { return m_recoveredJournalSequence; }
    size_t journalSlotBytes() const { return m_journalSlotBytes; }

    uint32_t acquire() {
        uint64_t head = m_head.load(std::memory_order_acquire);
        for (;;) {
            uint32_t idx = (uint32_t)head;
            if (idx == kNone) { m_exhausted.fetch_add(1, std::memory_order_relaxed); return kNone; }
            uint32_t nxt = m_next[idx].load(std::memory_order_relaxed);
            uint64_t want = ((head >> 32) + 1) << 32 | nxt;
            if (m_head.compare_exchange_weak(head, want, std::memory_order_acq_rel, std::memory_order_acquire)) {
                m_free.fetch_sub(1, std::memory_order_relaxed);
                m_owners[idx].store(1, std::memory_order_relaxed);
                std::memset(chunk(idx), 0, sizeof(float) * kChunkSamples);
                return idx;
            }
        }
    }

    void share(uint32_t idx) { m_owners[idx].fetch_add(1, std::memory_order_relaxed); }

    void release(uint32_t idx) {
        if (idx >= m_count) return;
        if (m_owners[idx].fetch_sub(1, std::memory_order_acq_rel) != 1) return;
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
    static size_t chunkCountFor(size_t bytes);
    bool initPrivate(size_t bytes, bool futureLocked);
    bool attachShared(const char* path, size_t count, bool futureLocked, size_t journalSlotBytes);
    void startAllFree(uint32_t count);
    void rebuildFreeList();
    void scanJournal();
    bool journalSlotValid(int slot, uint64_t* sequence, size_t* bytes) const;
    uint8_t* journalSlot(int slot) const { return m_journal + (size_t)slot * m_journalSlotStride; }

    float* m_base = nullptr;
    size_t m_mapBytes = 0;
    bool m_mapped = false;
    std::atomic<bool> m_locked{false};
    uint32_t m_count = 0;
    std::atomic<uint32_t>* m_next = nullptr;
    std::atomic<uint32_t>* m_owners = nullptr;
    std::atomic<uint64_t> m_head{kNone};
    std::atomic<uint32_t> m_free{0};
    std::atomic<uint64_t> m_exhausted{0};

    void* m_mapping = nullptr;
    int m_sharedFd = -1;
    bool m_resumed = false;
    uint64_t m_generation = 0;
    uint64_t m_recoveredJournalSequence = 0;
    uint8_t* m_journal = nullptr;
    size_t m_journalSlotBytes = 0;
    size_t m_journalSlotStride = 0;
    int m_journalCurrentSlot = -1;
    uint64_t m_journalNextSequence = 1;
};

void samplePoolConfigure(size_t bytes, bool futureLocked = false, size_t journalSlotBytes = SamplePool::kJournalSlotBytes);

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

    int copyChunkMap(uint32_t* out, int capacity) const {
        if (!m_map || capacity < m_top) return -1;
        for (int i = 0; i < m_top; i++) out[i] = m_map[i];
        return m_top;
    }

    bool adoptChunkMap(const uint32_t* chunks, int count) {
        if (!m_map || m_held != 0 || count < 0 || count > m_slots) return false;
        for (int i = 0; i < count; i++)
            if (chunks[i] != SamplePool::kNone && chunks[i] >= m_pool->totalChunks()) return false;
        int held = 0;
        int top = 0;
        for (int i = 0; i < count; i++) {
            m_map[i] = chunks[i];
            if (chunks[i] != SamplePool::kNone) { held++; top = i + 1; }
        }
        m_held = held;
        m_top = top;
        return true;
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

    void shareFrom(const PoolTrack& src) {
        clear();
        if (!m_map || src.m_pool != m_pool || src.m_top > m_slots) return;
        for (int i = 0; i < src.m_top; i++) {
            m_map[i] = src.m_map[i];
            if (m_map[i] != SamplePool::kNone) m_pool->share(m_map[i]);
        }
        m_held = src.m_held;
        m_top = src.m_top;
    }

    void swap(PoolTrack& other) {
        std::swap(m_pool, other.m_pool);
        std::swap(m_map, other.m_map);
        std::swap(m_maxSamples, other.m_maxSamples);
        std::swap(m_slots, other.m_slots);
        std::swap(m_held, other.m_held);
        std::swap(m_top, other.m_top);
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

typedef int16_t __attribute__((__may_alias__)) PooledInt16;

class ClipTrack {
public:
    static constexpr int kChunkShift = SamplePool::kChunkShift + 1;
    static constexpr int kChunkSamples = 1 << kChunkShift;
    static constexpr int kChunkMask = kChunkSamples - 1;
    static_assert(sizeof(PooledInt16) * kChunkSamples == sizeof(float) * SamplePool::kChunkSamples,
                  "one clip chunk fills one pool chunk");

    ClipTrack() = default;
    ClipTrack(const ClipTrack&) = delete;
    ClipTrack& operator=(const ClipTrack&) = delete;
    ~ClipTrack() { clear(); delete[] m_map; }

    void reserve(SamplePool* pool, int maxSamples) {
        clear();
        delete[] m_map;
        m_pool = pool;
        m_maxSamples = maxSamples;
        m_slots = (maxSamples + kChunkMask) >> kChunkShift;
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
        const uint32_t c = m_map[idx >> kChunkShift];
        return c == SamplePool::kNone ? 0.0f : (float)chunk(c)[idx & kChunkMask];
    }

    const PooledInt16* chunkAt(int slot) const {
        const uint32_t c = m_map[slot];
        return c == SamplePool::kNone ? nullptr : chunk(c);
    }

    template <typename Sample>
    void copyRange(int first, int count, Sample* out) const {
        for (int k = 0; k < count;) {
            const int idx = first + k;
            if ((unsigned)idx >= (unsigned)m_maxSamples) { out[k++] = 0; continue; }
            const int within = idx & kChunkMask;
            int run = kChunkSamples - within;
            if (run > count - k) run = count - k;
            if (idx + run > m_maxSamples) run = m_maxSamples - idx;
            const uint32_t c = m_map[idx >> kChunkShift];
            if (c == SamplePool::kNone) {
                for (int j = 0; j < run; j++) out[k + j] = 0;
            } else {
                const PooledInt16* in = chunk(c) + within;
                for (int j = 0; j < run; j++) out[k + j] = (Sample)in[j];
            }
            k += run;
        }
    }

    bool write(int idx, int16_t v) {
        if ((unsigned)idx >= (unsigned)m_maxSamples) return false;
        const int slot = idx >> kChunkShift;
        uint32_t& c = m_map[slot];
        if (c == SamplePool::kNone) {
            if (v == 0) return true;
            c = m_pool->acquire();
            if (c == SamplePool::kNone) return false;
            m_held++;
            if (slot >= m_top) m_top = slot + 1;
        }
        chunk(c)[idx & kChunkMask] = v;
        return true;
    }

    int writeRange(int first, const int16_t* src, int count) {
        if (count <= 0) return 0;
        const int lo = first < 0 ? 0 : first;
        const long long wantedEnd = (long long)first + count;
        const int hi = wantedEnd < (long long)m_maxSamples ? (int)wantedEnd : m_maxSamples;
        int dropped = count - (hi > lo ? hi - lo : 0);
        for (int idx = lo; idx < hi;) {
            const int slot = idx >> kChunkShift;
            const int within = idx & kChunkMask;
            const int room = kChunkSamples - within;
            const int run = hi - idx < room ? hi - idx : room;
            const int16_t* in = src + (idx - first);
            uint32_t& c = m_map[slot];
            int leadingZeros = 0;
            if (c == SamplePool::kNone) {
                while (leadingZeros < run && in[leadingZeros] == 0) leadingZeros++;
                if (leadingZeros < run) {
                    c = m_pool->acquire();
                    if (c == SamplePool::kNone) {
                        for (int k = leadingZeros; k < run; k++) dropped += in[k] != 0;
                        leadingZeros = run;
                    } else {
                        m_held++;
                        if (slot >= m_top) m_top = slot + 1;
                    }
                }
            }
            if (leadingZeros < run)
                std::memcpy(chunk(c) + within + leadingZeros, in + leadingZeros, sizeof(int16_t) * (size_t)(run - leadingZeros));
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

    void shareFrom(const ClipTrack& src) {
        clear();
        if (!m_map || src.m_pool != m_pool || src.m_top > m_slots) return;
        for (int i = 0; i < src.m_top; i++) {
            m_map[i] = src.m_map[i];
            if (m_map[i] != SamplePool::kNone) m_pool->share(m_map[i]);
        }
        m_held = src.m_held;
        m_top = src.m_top;
    }

    void swap(ClipTrack& other) {
        std::swap(m_pool, other.m_pool);
        std::swap(m_map, other.m_map);
        std::swap(m_maxSamples, other.m_maxSamples);
        std::swap(m_slots, other.m_slots);
        std::swap(m_held, other.m_held);
        std::swap(m_top, other.m_top);
    }

    void releaseOutside(int firstSample, int endSample) {
        if (!m_map || m_held == 0) return;
        const int keepFirst = firstSample < 0 ? 0 : firstSample >> kChunkShift;
        const int keepEnd = endSample < 0 ? 0 : (endSample + kChunkMask) >> kChunkShift;
        for (int i = 0; i < m_top; i++) {
            if (i >= keepFirst && i < keepEnd) continue;
            if (m_map[i] != SamplePool::kNone) { m_pool->release(m_map[i]); m_map[i] = SamplePool::kNone; m_held--; }
        }
        if (m_top > keepEnd) m_top = keepEnd;
    }

    int firstMagnitudeAtLeast(int from, int to, int magnitude) const {
        if (from < 0) from = 0;
        if (to > m_maxSamples) to = m_maxSamples;
        for (int idx = from; idx < to;) {
            const int slot = idx >> kChunkShift;
            const int slotEnd = (slot + 1) << kChunkShift;
            const int runEnd = to < slotEnd ? to : slotEnd;
            const uint32_t c = m_map[slot];
            if (c != SamplePool::kNone) {
                const int found = firstMagnitudeAtLeastIn(chunk(c) + (idx & kChunkMask), runEnd - idx, magnitude);
                if (found >= 0) return idx + found;
            }
            idx = runEnd;
        }
        return -1;
    }

    int lastMagnitudeAtLeast(int to, int magnitude) const {
        if (to > m_maxSamples) to = m_maxSamples;
        for (int end = to; end > 0;) {
            const int slot = (end - 1) >> kChunkShift;
            const int slotStart = slot << kChunkShift;
            const uint32_t c = m_map[slot];
            if (c != SamplePool::kNone) {
                const int found = lastMagnitudeAtLeastIn(chunk(c), end - slotStart, magnitude);
                if (found >= 0) return slotStart + found;
            }
            end = slotStart;
        }
        return -1;
    }

private:
    static constexpr int kScanGroup = 16;

    PooledInt16* chunk(uint32_t c) const { return reinterpret_cast<PooledInt16*>(m_pool->chunk(c)); }

    static int magnitudeOf(PooledInt16 v) { return v < 0 ? -(int)v : (int)v; }

    static int firstMagnitudeAtLeastIn(const PooledInt16* run, int count, int magnitude) {
        int k = 0;
        for (; k + kScanGroup <= count; k += kScanGroup) {
            int hit = 0;
            for (int j = 0; j < kScanGroup; j++) hit |= magnitudeOf(run[k + j]) >= magnitude;
            if (hit) break;
        }
        for (; k < count; k++) if (magnitudeOf(run[k]) >= magnitude) return k;
        return -1;
    }

    static int lastMagnitudeAtLeastIn(const PooledInt16* run, int count, int magnitude) {
        int k = count;
        for (; k - kScanGroup >= 0; k -= kScanGroup) {
            int hit = 0;
            for (int j = 0; j < kScanGroup; j++) hit |= magnitudeOf(run[k - kScanGroup + j]) >= magnitude;
            if (hit) break;
        }
        for (k--; k >= 0; k--) if (magnitudeOf(run[k]) >= magnitude) return k;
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

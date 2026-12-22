#include "sample_pool.h"

#if defined(__linux__)
#include <sys/mman.h>
#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4
#endif
#endif
#include <cstdio>
#include <new>
#include <fstream>
#include <string>

namespace aloop {

bool SamplePool::init(size_t bytes, bool futureLocked) {
    destroy();
    const size_t chunkBytes = sizeof(float) * (size_t)kChunkSamples;
    size_t count = bytes / chunkBytes;
    if (count == 0) count = 1;
    if (count >= (size_t)kNone) count = (size_t)kNone - 1;
    m_mapBytes = count * chunkBytes;
#if defined(__linux__)
    const bool onFault = futureLocked && mlockall(MCL_FUTURE | MCL_ONFAULT) == 0;
    void* p = mmap(nullptr, m_mapBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (onFault) mlockall(MCL_FUTURE);
    if (p != MAP_FAILED) {
        m_base = static_cast<float*>(p);
        m_mapped = true;
    }
#endif
    if (!m_base) {
        m_base = new (std::nothrow) float[count * (size_t)kChunkSamples];
        if (!m_base) { m_mapBytes = 0; return false; }
        m_mapped = false;
    }
    m_count = (uint32_t)count;
    m_next = new std::atomic<uint32_t>[count];
    m_owners = new std::atomic<uint32_t>[count]();
    for (uint32_t i = 0; i < m_count; i++) m_next[i].store(i + 1 < m_count ? i + 1 : kNone, std::memory_order_relaxed);
    m_head.store(0, std::memory_order_release);
    m_free.store(m_count, std::memory_order_relaxed);
    m_exhausted.store(0, std::memory_order_relaxed);
    return true;
}

void SamplePool::populate() {
#if defined(__linux__)
    if (m_mapped && m_base) m_locked = mlock(m_base, m_mapBytes) == 0;
#endif
}

void SamplePool::destroy() {
    if (m_base) {
#if defined(__linux__)
        if (m_mapped) {
            if (m_locked) munlock(m_base, m_mapBytes);
            munmap(m_base, m_mapBytes);
        } else {
            delete[] m_base;
        }
#else
        delete[] m_base;
#endif
    }
    delete[] m_next;
    delete[] m_owners;
    m_base = nullptr;
    m_next = nullptr;
    m_owners = nullptr;
    m_mapBytes = 0;
    m_mapped = false;
    m_locked = false;
    m_count = 0;
    m_head.store(kNone, std::memory_order_relaxed);
    m_free.store(0, std::memory_order_relaxed);
}

namespace {
size_t g_requestedPoolBytes = 0;
bool g_futureLocked = false;
}

void samplePoolConfigure(size_t bytes, bool futureLocked) {
    g_requestedPoolBytes = bytes;
    g_futureLocked = futureLocked;
}

SamplePool& samplePool() {
    static SamplePool pool;
    static const bool ready = pool.init(g_requestedPoolBytes ? g_requestedPoolBytes : samplePoolDefaultBytes(), g_futureLocked);
    (void)ready;
    return pool;
}

size_t samplePoolDefaultBytes() {
    constexpr size_t kMiB = 1024u * 1024u;
    constexpr size_t kFloor = 8 * kMiB;
    constexpr size_t kCeiling = 256 * kMiB;
    size_t totalKb = 0;
    std::ifstream mi("/proc/meminfo");
    std::string key;
    size_t value = 0;
    std::string unit;
    while (mi >> key >> value >> unit) {
        if (key == "MemTotal:") { totalKb = value; break; }
    }
    if (totalKb == 0) return 64 * kMiB;
    size_t want = totalKb * 1024u / 100u * 35u;
    if (want < kFloor) want = kFloor;
    if (want > kCeiling) want = kCeiling;
    return want;
}

}

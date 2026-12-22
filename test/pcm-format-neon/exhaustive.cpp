#include "../../src/dsp/pcm_format.h"
#include "pcm_format_before.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

namespace {

using aloop::PcmFormat;

constexpr PcmFormat kFormats[] = { PcmFormat::S32, PcmFormat::S24In32, PcmFormat::Float32, PcmFormat::S24Packed, PcmFormat::S16 };
constexpr uint64_t kChunkSamples = 1 << 16;
constexpr int kFourWideCallSamples = 12;
constexpr uint64_t kAllFloatPatterns = 1ull << 32;
constexpr int kFlushAgainstEnd = -1;

int failures = 0;

aloop_before::PcmFormat beforeFormat(PcmFormat f) { return static_cast<aloop_before::PcmFormat>(static_cast<int>(f)); }

struct Tally {
    std::atomic<uint64_t> differing{0};
    std::atomic<uint64_t> firstDiffering{UINT64_MAX};

    void note(uint64_t pattern) {
        differing++;
        uint64_t seen = firstDiffering.load();
        while (pattern < seen && !firstDiffering.compare_exchange_weak(seen, pattern)) {}
    }
};

struct Buffers {
    std::vector<float> floats = std::vector<float>(kChunkSamples);
    std::vector<float> floatsBefore = std::vector<float>(kChunkSamples);
    std::vector<uint8_t> bytes = std::vector<uint8_t>(kChunkSamples * 4);
    std::vector<uint8_t> bytesBefore = std::vector<uint8_t>(kChunkSamples * 4);
};

template <typename Chunk>
void inParallel(uint64_t patterns, Chunk chunk) {
    const uint64_t chunks = (patterns + kChunkSamples - 1) / kChunkSamples;
    std::atomic<uint64_t> next{0};
    std::vector<std::thread> pool;
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned t = 0; t < threads; t++) {
        pool.emplace_back([&] {
            Buffers buffers;
            for (uint64_t c = next++; c < chunks; c = next++) {
                const uint64_t first = c * kChunkSamples;
                chunk(first, (int)std::min<uint64_t>(kChunkSamples, patterns - first), buffers);
            }
        });
    }
    for (auto& t : pool) t.join();
}

template <typename Convert>
void inCalls(int count, int callSamples, Convert convert) {
    for (int at = 0; at < count; at += callSamples) convert(at, std::min(callSamples, count - at));
}

void report(const char* what, uint64_t patterns, int callSamples, const Tally& tally) {
    const bool same = tally.differing.load() == 0;
    printf("%s %s: %llu patterns in calls of %d samples, %llu differ", same ? "ok  " : "FAIL", what,
           (unsigned long long)patterns, callSamples, (unsigned long long)tally.differing.load());
    if (!same) printf(", first 0x%08llx", (unsigned long long)tally.firstDiffering.load());
    printf("\n");
    fflush(stdout);
    if (!same) failures++;
}

void everyFloatWritesIdentically(PcmFormat f, int callSamples) {
    const int width = aloop::pcmBytes(f);
    Tally tally;
    inParallel(kAllFloatPatterns, [&](uint64_t first, int count, Buffers& b) {
        for (int i = 0; i < count; i++) {
            const uint32_t pattern = (uint32_t)(first + (uint64_t)i);
            memcpy(&b.floats[i], &pattern, 4);
        }
        inCalls(count, callSamples, [&](int at, int n) {
            aloop_before::floatToPcm(b.floats.data() + at, beforeFormat(f), b.bytesBefore.data() + (size_t)at * width, n);
            aloop::floatToPcm(b.floats.data() + at, f, b.bytes.data() + (size_t)at * width, n);
        });
        if (memcmp(b.bytes.data(), b.bytesBefore.data(), (size_t)count * width) == 0) return;
        for (int i = 0; i < count; i++) {
            if (memcmp(&b.bytes[(size_t)i * width], &b.bytesBefore[(size_t)i * width], width) != 0) tally.note(first + (uint64_t)i);
        }
    });
    char what[96];
    snprintf(what, sizeof what, "%s write, every float bit pattern", aloop::pcmName(f));
    report(what, kAllFloatPatterns, callSamples, tally);
}

void everyWordReadsIdentically(PcmFormat f, int callSamples) {
    const int width = aloop::pcmBytes(f);
    const uint64_t patterns = 1ull << (8 * width);
    Tally tally;
    inParallel(patterns, [&](uint64_t first, int count, Buffers& b) {
        for (int i = 0; i < count; i++) {
            const uint64_t pattern = first + (uint64_t)i;
            for (int k = 0; k < width; k++) b.bytes[(size_t)i * width + k] = (uint8_t)(pattern >> (8 * k));
        }
        inCalls(count, callSamples, [&](int at, int n) {
            aloop_before::pcmToFloat(b.bytes.data() + (size_t)at * width, beforeFormat(f), b.floatsBefore.data() + at, n);
            aloop::pcmToFloat(b.bytes.data() + (size_t)at * width, f, b.floats.data() + at, n);
        });
        if (memcmp(b.floats.data(), b.floatsBefore.data(), (size_t)count * 4) == 0) return;
        for (int i = 0; i < count; i++) {
            if (memcmp(&b.floats[i], &b.floatsBefore[i], 4) != 0) tally.note(first + (uint64_t)i);
        }
    });
    char what[96];
    snprintf(what, sizeof what, "%s read, every %d-byte sample word", aloop::pcmName(f), width);
    report(what, patterns, callSamples, tally);
}

struct GuardedPage {
    uint8_t* start;
    size_t size;
};

GuardedPage guardedPage() {
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t* base = (uint8_t*)mmap(nullptr, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        perror("mmap");
        exit(2);
    }
    mprotect(base, page, PROT_NONE);
    mprotect(base + 2 * page, page, PROT_NONE);
    return { base + page, page };
}

std::vector<uint32_t> edgeFloatPatterns() {
    std::vector<float> values = { 0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, -2.0f, 4.0f, -4.0f, FLT_MAX, -FLT_MAX, FLT_MIN, -FLT_MIN,
                                  FLT_TRUE_MIN, -FLT_TRUE_MIN, __builtin_inff(), -__builtin_inff() };
    for (const float scale : { 2147483648.0f, 8388608.0f, 32768.0f }) {
        for (const float step : { -2.0f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 2.0f }) {
            values.push_back((scale + step) / scale);
            values.push_back(-(scale + step) / scale);
            values.push_back((scale - 1.0f + step) / scale);
            values.push_back(-(scale - 1.0f + step) / scale);
        }
    }
    std::vector<uint32_t> patterns = { 0x7fc00000u, 0xffc00000u, 0x7f800001u, 0xff800001u, 0x7fffffffu, 0xffffffffu, 0x7fa00000u, 0x807fffffu, 0x00000001u };
    for (const float v : values) {
        uint32_t u;
        memcpy(&u, &v, 4);
        for (const int ulps : { -1, 0, 1 }) patterns.push_back(u + (uint32_t)ulps);
    }
    return patterns;
}

void fill(uint8_t* p, size_t bytes, bool floats, std::mt19937& rng, const std::vector<uint32_t>& edges) {
    std::uniform_int_distribution<int> kind(0, 9);
    std::uniform_real_distribution<float> level(-1.5f, 1.5f);
    for (size_t at = bytes & ~(size_t)3; at < bytes; at++) p[at] = (uint8_t)rng();
    for (size_t at = 0; at + 4 <= bytes; at += 4) {
        uint32_t u = rng();
        if (floats) {
            const int k = kind(rng);
            if (k < 3) {
                const float v = level(rng);
                memcpy(&u, &v, 4);
            } else if (k < 6) {
                u = edges[rng() % edges.size()];
            }
        }
        memcpy(p + at, &u, 4);
    }
}

void tailsAndAlignment() {
    const GuardedPage source = guardedPage(), target = guardedPage();
    const std::vector<uint32_t> edges = edgeFloatPatterns();
    std::mt19937 rng(20261222);
    std::vector<uint8_t> expected(target.size);
    const std::vector<int> floatPlacements = { kFlushAgainstEnd, 0, 4, 8, 12 };
    std::vector<int> bytePlacements = { kFlushAgainstEnd };
    for (int at = 0; at < 16; at++) bytePlacements.push_back(at);
    int cases = 0, differing = 0, strayWrites = 0;
    for (const PcmFormat f : kFormats) {
        const int width = aloop::pcmBytes(f);
        for (int n = 0; n <= 100; n++) {
            for (int write = 0; write < 2; write++) {
                const size_t sourceBytes = (size_t)n * (write ? 4 : width), targetBytes = (size_t)n * (write ? width : 4);
                for (const int sourceAt : write ? floatPlacements : bytePlacements) {
                    for (const int targetAt : write ? bytePlacements : floatPlacements) {
                        uint8_t* in = sourceAt == kFlushAgainstEnd ? source.start + source.size - sourceBytes : source.start + sourceAt;
                        uint8_t* out = targetAt == kFlushAgainstEnd ? target.start + target.size - targetBytes : target.start + targetAt;
                        fill(in, sourceBytes, write != 0, rng, edges);
                        memset(target.start, 0xA5, target.size);
                        memset(expected.data(), 0xA5, target.size);
                        uint8_t* expectedOut = expected.data() + (out - target.start);
                        if (write) {
                            aloop_before::floatToPcm((const float*)in, beforeFormat(f), expectedOut, n);
                            aloop::floatToPcm((const float*)in, f, out, n);
                        } else {
                            aloop_before::pcmToFloat(in, beforeFormat(f), (float*)expectedOut, n);
                            aloop::pcmToFloat(in, f, (float*)out, n);
                        }
                        cases++;
                        if (memcmp(out, expectedOut, targetBytes) != 0) differing++;
                        if (memcmp(target.start, expected.data(), target.size) != 0) strayWrites++;
                    }
                }
            }
        }
    }
    printf("%s every format both ways, n 0 to 100, unaligned byte and float buffers flush against guard pages: %d cases, %d differ, %d wrote outside their samples\n",
           differing || strayWrites ? "FAIL" : "ok  ", cases, differing, strayWrites);
    if (differing || strayWrites) failures++;
}

}

int main() {
#if defined(__aarch64__)
    printf("aarch64: the NEON conversions are compared with the scalar conversions they replace\n");
#else
    printf("not aarch64: both sides are the scalar conversions\n");
#endif
    fflush(stdout);
    tailsAndAlignment();
    for (const int callSamples : { (int)kChunkSamples, kFourWideCallSamples }) {
        for (const PcmFormat f : { PcmFormat::S32, PcmFormat::S24In32, PcmFormat::S24Packed, PcmFormat::S16 }) everyFloatWritesIdentically(f, callSamples);
        for (const PcmFormat f : { PcmFormat::S32, PcmFormat::S24In32, PcmFormat::S24Packed, PcmFormat::S16 }) everyWordReadsIdentically(f, callSamples);
    }
    printf(failures ? "pcm-format-neon: FAIL\n" : "pcm-format-neon: PASS\n");
    return failures ? 1 : 0;
}

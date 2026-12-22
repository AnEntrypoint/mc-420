#ifndef ALOOP_LINK_SNAPSHOT_H
#define ALOOP_LINK_SNAPSHOT_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace aloop {

struct LinkSnapshot {
    double  bpm          = 120.0;
    double  beat         = 0.0;
    bool    synced       = false;
    bool    phaseValid   = false;
    int64_t beatPhaseMicroBeats = 0;
    int64_t quantumMicroBeats   = 0;
    int64_t loopPhaseMicroBeats = 0;
    double  loopQuantumBeats    = 0.0;
    int64_t captureMicros       = 0;
    bool    isPlaying    = false;
    int     peerCount    = 0;
    bool    weOwnTempo   = false;
    int     rebaseSeq    = 0;
};

template <class T>
class SeqlockCell {
    static_assert(std::is_trivially_copyable<T>::value, "SeqlockCell moves T as raw words");

public:
    static constexpr int kReadAttempts = 8;

    SeqlockCell() { writeExclusive(T{}); }
    SeqlockCell(const SeqlockCell&) = delete;
    SeqlockCell& operator=(const SeqlockCell&) = delete;

    void writeExclusive(const T& value) {
        uint64_t staged[kWords] = {};
        std::memcpy(staged, &value, sizeof(T));
        const uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);
        for (std::size_t i = 0; i < kWords; i++) words_[i].store(staged[i], std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }

    bool tryRead(T& out) const {
        for (int attempt = 0; attempt < kReadAttempts; attempt++) {
            const uint32_t before = seq_.load(std::memory_order_acquire);
            if (before & 1u) continue;
            uint64_t staged[kWords];
            for (std::size_t i = 0; i < kWords; i++) staged[i] = words_[i].load(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) != before) continue;
            std::memcpy(&out, staged, sizeof(T));
            return true;
        }
        return false;
    }

    uint32_t publishedWrites() const { return seq_.load(std::memory_order_acquire) / 2u; }

private:
    static constexpr std::size_t kWords = (sizeof(T) + sizeof(uint64_t) - 1) / sizeof(uint64_t);
    std::atomic<uint32_t> seq_{0};
    std::atomic<uint64_t> words_[kWords]{};
};

}

#endif

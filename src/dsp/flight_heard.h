#ifndef ALOOP_FLIGHT_HEARD_H
#define ALOOP_FLIGHT_HEARD_H

#include "../control/flight_recorder.h"

#include <atomic>
#include <cstdint>
#include <cstring>

#include <unistd.h>

namespace aloop {

inline void noteHeard(FlightKind kind, int from, uint32_t first, uint32_t second = 0) {
    FlightRing& ring = heardInFlight();
    if (!ring.on()) return;
    FlightRecord r = flightRecord(flightFrame().load(std::memory_order_relaxed), kind, from);
    std::memcpy(r.said, &first, sizeof first);
    std::memcpy(r.said + 4, &second, sizeof second);
    ring.note(r);
}

inline uint32_t bitsOf(float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

enum class MomentSays : int { RawMicros, MonotonicMinusRawNanos };

inline FlightRecord momentRecord(uint64_t frame, MomentSays what, int64_t value) {
    FlightRecord r = flightRecord(frame, FlightKind::Moment, (int)what);
    std::memcpy(r.said, &value, sizeof value);
    return r;
}

enum class NoteTaker : int { Sampler, Synth };

inline void openTheEnginesFlight(uint32_t sampleRate) {
    constexpr uint64_t kLittleMemoryBytes = 1100ull << 20;
    const uint64_t memory = (uint64_t)::sysconf(_SC_PHYS_PAGES) * (uint64_t)::sysconf(_SC_PAGESIZE);
    heardInFlight().open(flightPath("heard"), FlightRing::kHeardKept, sampleRate);
    blocksInFlight().open(flightPath("blocks"), memory <= kLittleMemoryBytes ? FlightRing::kBlocksKeptInLittleMemory : FlightRing::kBlocksKept, sampleRate);
}

}

#endif

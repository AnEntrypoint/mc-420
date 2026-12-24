#ifndef ALOOP_LOOPER_COMMANDS_H
#define ALOOP_LOOPER_COMMANDS_H

#include "../dsp/spsc_ring.h"
#include "flight_recorder.h"

#include <atomic>
#include <cstdint>

namespace aloop {

struct LooperCommand {
    enum class Kind : uint8_t { Arm, Finish, Erase, ClearAll, Restore, Forget };
    static constexpr int8_t kEveryLooper = -1;
    Kind kind = Kind::Arm;
    int8_t looper = kEveryLooper;
    float target = 0.0f;
    int64_t pressMicros = 0;
};

class LooperCommandQueue {
public:
    bool push(const LooperCommand& c) { return m_ring.push(c); }
    bool pop(LooperCommand& c) { return m_ring.pop(c); }
    bool empty() const { return m_ring.empty(); }

private:
    SpscRing<LooperCommand, 256> m_ring;
};

inline LooperCommandQueue& looperCommands() {
    static LooperCommandQueue queue;
    return queue;
}

struct KeptLoops {
    std::atomic<uint32_t> erased{0};
    std::atomic<uint32_t> cleared{0};
    uint32_t any() const { return erased.load(std::memory_order_acquire) | cleared.load(std::memory_order_acquire); }
};

inline KeptLoops& keptLoops() {
    static KeptLoops kept;
    return kept;
}

inline int64_t& currentPressMicros() {
    static int64_t micros = 0;
    return micros;
}

inline bool pushLooperCommand(LooperCommand::Kind kind, int looper, float target = 0.0f) {
    LooperCommand c;
    c.kind = kind;
    c.looper = (int8_t)looper;
    c.target = target;
    c.pressMicros = currentPressMicros();
    pressesInFlight().note(commandRecord(flightFrame().load(std::memory_order_relaxed), FlightKind::CommandSent, (int)kind, looper, target));
    return looperCommands().push(c);
}

}

#endif

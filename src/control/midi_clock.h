#ifndef ALOOP_MIDI_CLOCK_H
#define ALOOP_MIDI_CLOCK_H

#include "clock_follower.h"

#include <atomic>
#include <cstdint>
#include <pthread.h>

struct _snd_rawmidi;

namespace aloop {

class LinkBridge;

struct MidiClockStats {
    int      outputs = 0;
    uint64_t ticks = 0;
    uint64_t restarts = 0;
    uint64_t portFull = 0;
    uint32_t maxLateUs = 0;
};

MidiClockStats midiClockStats();

void wakeClockPorts();

class MidiClock {
public:
    void start(LinkBridge* link, int audioPriority);
    void stop();

private:
    static constexpr int kMaxOutputs = 8;
    enum class Slot : int { Empty, Live, Retire, Gone };

    struct Output {
        std::atomic<Slot> state{Slot::Empty};
        _snd_rawmidi*     port = nullptr;
        int               card = -1;
        ClockFollower     follower;
        int64_t           retryAt = 0;
    };

    static void* clockEntry(void* self);
    static void* portsEntry(void* self);
    void runClock();
    void runPorts();
    void followPorts(int surfaceCard, int ko2Card);
    int64_t serve(Output& out, int64_t now);

    LinkBridge*       link_ = nullptr;
    int               audioPriority_ = 0;
    pthread_t         clockThread_{};
    pthread_t         portsThread_{};
    bool              clockStarted_ = false;
    bool              portsStarted_ = false;
    std::atomic<bool> run_{false};
    Output            outputs_[kMaxOutputs];
};

}

#endif

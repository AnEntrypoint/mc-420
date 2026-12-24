#ifndef ALOOP_MIDI_CLOCK_H
#define ALOOP_MIDI_CLOCK_H

#include "clock_follower.h"
#include "clock_routing.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <pthread.h>
#include <vector>

struct _snd_rawmidi;

namespace aloop {

struct MidiClockStats {
    int      outputs = 0;
    uint64_t ticks = 0;
    uint64_t restarts = 0;
    uint64_t portFull = 0;
    uint32_t maxLateUs = 0;
    int64_t  startLateUs = 0;
};

constexpr int64_t kLeadOfTheDevice = INT64_MIN;
constexpr int64_t kKoAnswersAfterMicros = 24000;

MidiClockStats midiClockStats();

void wakeClockPorts();

struct MidiClockWiring {
    std::function<ClockTimeline()> timeline;
    std::function<int()> controlSurfaceCard;
    std::function<int()> ko2Card;
    std::function<std::vector<ClockPort>(int surfaceCard, int ko2Card)> outputs;
};

class MidiClock {
public:
    void start(MidiClockWiring wiring, int audioPriority);
    void stop();

    void timelineMoved();
    static int wakeFd();

    void setLeadMicros(int64_t leadMicros) { leadMicros_.store(leadMicros, std::memory_order_relaxed); }

private:
    static constexpr int kMaxOutputs = 8;
    enum class Slot : int { Empty, Live, Retire, Gone };

    struct Output {
        std::atomic<Slot> state{Slot::Empty};
        _snd_rawmidi*     port = nullptr;
        _snd_rawmidi*     itsKeys = nullptr;
        int64_t           ownLeadMicros = 0;
        int               card = -1;
        int               subdevice = 0;
        ClockFollower     follower;
        int64_t           retryAt = 0;
    };

    static void* clockEntry(void* self);
    static void* portsEntry(void* self);
    void runClock();
    void runPorts();
    void followPorts(int surfaceCard, int ko2Card);
    int64_t serve(Output& out, int64_t now);
    static void hearItsOwnTransport(Output& out, int64_t now);
    static void close(Output& out);

    MidiClockWiring   wiring_;
    std::atomic<int64_t> leadMicros_{kLeadOfTheDevice};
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

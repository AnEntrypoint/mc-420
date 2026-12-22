#include "midi_clock.h"
#include "../link/link_bridge.h"
#include "midi.h"
#include "controller_registry.h"
#include "clock_routing.h"

#include <algorithm>
#include <alsa/asoundlib.h>
#include <climits>
#include <cstdio>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

namespace aloop {

namespace {

constexpr int64_t kLookAgainMicros     = 20000;
constexpr int64_t kPortFullRetryMicros = 1000;
constexpr int64_t kPortScanMicros      = 2000000;
constexpr int64_t kPortPollMicros      = 100000;
constexpr int64_t kSurfaceGraceMicros  = 15000000;

constexpr unsigned char kClockTick = 0xF8;
constexpr unsigned char kClockStart = 0xFA;
constexpr unsigned char kClockStop  = 0xFC;
constexpr unsigned char kSongPosition = 0xF2;

std::atomic<int>      g_outputs{0};
std::atomic<uint64_t> g_ticks{0};
std::atomic<uint64_t> g_restarts{0};
std::atomic<uint64_t> g_portFull{0};
std::atomic<uint32_t> g_maxLateUs{0};

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

timespec monotonicTimespec(int64_t micros) {
    return timespec{ (time_t)(micros / 1000000), (long)(micros % 1000000) * 1000 };
}

void sleepUntil(int64_t micros) {
    const timespec t = monotonicTimespec(micros);
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr);
}

static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free,
              "a wake generation doubles as a futex word");

constexpr int64_t kSleepUntilWoken = -1;

class WakeGeneration {
public:
    uint32_t seen() const { return generation_.load(std::memory_order_acquire); }

    void wake() {
        generation_.fetch_add(1, std::memory_order_release);
        syscall(SYS_futex, futexWord(), FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
    }

    void sleepWhileUnchanged(uint32_t seenGeneration, int64_t untilMicros) {
        const timespec until = monotonicTimespec(untilMicros);
        syscall(SYS_futex, futexWord(), FUTEX_WAIT_BITSET_PRIVATE, seenGeneration,
                untilMicros == kSleepUntilWoken ? nullptr : &until, nullptr, FUTEX_BITSET_MATCH_ANY);
    }

private:
    uint32_t* futexWord() { return reinterpret_cast<uint32_t*>(&generation_); }
    std::atomic<uint32_t> generation_{0};
};

WakeGeneration g_clockThreadWake;
WakeGeneration g_portsThreadWake;

size_t roomIn(snd_rawmidi_t* port) {
    snd_rawmidi_status_t* st;
    snd_rawmidi_status_alloca(&st);
    return snd_rawmidi_status(port, st) < 0 ? 0 : snd_rawmidi_status_get_avail(st);
}

ClockTimeline timelineOf(const LinkBridge* link) {
    ClockTimeline line;
    if (!link) return line;
    const LinkSnapshot s = link->audioRead();
    if (!s.phaseValid || s.bpm <= 1.0) return line;
    line.valid = true;
    line.beat = s.beat;
    line.atMicros = s.captureMicros;
    line.bpm = s.bpm;
    line.loopBeats = s.loopQuantumBeats;
    return line;
}

void raiseClockPriority(int audioPriority) {
    const int prio = std::min(audioPriority - 1, kMidiClockPriority);
    if (prio < 1) return;
    sched_param sp{};
    sp.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "[midi-clock] SCHED_FIFO prio %d failed (need rtprio limit), running at normal priority\n", prio);
}

}

void wakeClockPorts() { g_portsThreadWake.wake(); }

MidiClockStats midiClockStats() {
    MidiClockStats s;
    s.outputs = g_outputs.load(std::memory_order_relaxed);
    s.ticks = g_ticks.load(std::memory_order_relaxed);
    s.restarts = g_restarts.load(std::memory_order_relaxed);
    s.portFull = g_portFull.load(std::memory_order_relaxed);
    s.maxLateUs = g_maxLateUs.load(std::memory_order_relaxed);
    return s;
}

void MidiClock::start(LinkBridge* link, int audioPriority) {
    if (clockStarted_) return;
    link_ = link;
    audioPriority_ = audioPriority;
    run_.store(true, std::memory_order_release);
    portsStarted_ = pthread_create(&portsThread_, nullptr, &MidiClock::portsEntry, this) == 0;
    clockStarted_ = portsStarted_ && pthread_create(&clockThread_, nullptr, &MidiClock::clockEntry, this) == 0;
    if (clockStarted_) {
        fprintf(stderr, "[midi-clock] started (24 ppqn, phase-locked to the Link beat timeline)\n");
        return;
    }
    fprintf(stderr, "[midi-clock] could not start its threads — external devices will not receive sync\n");
    stop();
}

void MidiClock::stop() {
    run_.store(false, std::memory_order_release);
    g_clockThreadWake.wake();
    g_portsThreadWake.wake();
    if (clockStarted_) pthread_join(clockThread_, nullptr);
    if (portsStarted_) pthread_join(portsThread_, nullptr);
    clockStarted_ = portsStarted_ = false;
    for (Output& out : outputs_) {
        if (out.state.load(std::memory_order_acquire) != Slot::Empty && out.port) snd_rawmidi_close(out.port);
        out.port = nullptr;
        out.state.store(Slot::Empty, std::memory_order_release);
    }
}

void* MidiClock::clockEntry(void* self) {
    ((MidiClock*)self)->runClock();
    return nullptr;
}

void* MidiClock::portsEntry(void* self) {
    ((MidiClock*)self)->runPorts();
    return nullptr;
}

int64_t MidiClock::serve(Output& out, int64_t now) {
    const ClockTimeline line = timelineOf(link_);
    if (!line.valid) return now + kLookAgainMicros;
    const int64_t deadline = out.follower.deadline(line, now);
    const int64_t at = std::max(deadline, out.retryAt);
    if (at > now) return at;

    static constexpr unsigned char kTick[] = { kClockTick };
    static constexpr unsigned char kFirst[] = { kSongPosition, 0, 0, kClockStart, kClockTick };
    static constexpr unsigned char kAgain[] = { kClockStop, kSongPosition, 0, 0, kClockStart, kClockTick };
    const ClockFollower::Send what = out.follower.due();
    const bool restart = what == ClockFollower::Send::RestartAndTick;
    const unsigned char* bytes = !restart ? kTick : out.follower.playing() ? kAgain : kFirst;
    const size_t count = !restart ? sizeof kTick : out.follower.playing() ? sizeof kAgain : sizeof kFirst;
    const ssize_t wrote = restart && roomIn(out.port) < count ? -EAGAIN : snd_rawmidi_write(out.port, bytes, count);
    if (wrote == -EAGAIN || wrote == -EINTR) {
        g_portFull.fetch_add(1, std::memory_order_relaxed);
        out.retryAt = now + kPortFullRetryMicros;
        return out.retryAt;
    }
    if (wrote < 0) {
        out.state.store(Slot::Gone, std::memory_order_release);
        g_portsThreadWake.wake();
        return now + kLookAgainMicros;
    }
    const int64_t sentAt = monotonicMicros();
    out.follower.sent(what, sentAt);
    g_ticks.fetch_add(1, std::memory_order_relaxed);
    if (restart) g_restarts.fetch_add(1, std::memory_order_relaxed);
    const uint32_t late = (uint32_t)std::min<int64_t>(sentAt - deadline, UINT32_MAX);
    if (late > g_maxLateUs.load(std::memory_order_relaxed)) g_maxLateUs.store(late, std::memory_order_relaxed);
    return out.follower.deadline(line, sentAt);
}

void MidiClock::runClock() {
    raiseClockPriority(audioPriority_);
    for (;;) {
        const uint32_t seen = g_clockThreadWake.seen();
        if (!run_.load(std::memory_order_acquire)) break;
        const int64_t now = monotonicMicros();
        int64_t next = now + kLookAgainMicros;
        bool anyLive = false;
        for (Output& out : outputs_) {
            const Slot state = out.state.load(std::memory_order_acquire);
            if (state == Slot::Retire) {
                out.state.store(Slot::Gone, std::memory_order_release);
                g_portsThreadWake.wake();
            }
            if (state == Slot::Live) {
                anyLive = true;
                next = std::min(next, serve(out, now));
            }
        }
        if (anyLive) sleepUntil(next);
        else g_clockThreadWake.sleepWhileUnchanged(seen, kSleepUntilWoken);
    }
    for (Output& out : outputs_) {
        if (out.state.load(std::memory_order_acquire) == Slot::Live && out.follower.playing())
            snd_rawmidi_write(out.port, &kClockStop, 1);
    }
}

void MidiClock::followPorts(int surfaceCard, int ko2Card) {
    int live = 0;
    for (Output& out : outputs_) {
        if (out.state.load(std::memory_order_acquire) == Slot::Live) live++;
    }
    for (int card : clockOutputCards(ko2Card, surfaceCard, 8, cardIsKnownController)) {
        const bool held = std::any_of(std::begin(outputs_), std::end(outputs_), [card](const Output& o) {
            return o.state.load(std::memory_order_acquire) != Slot::Empty && o.card == card;
        });
        Output* slot = std::find_if(std::begin(outputs_), std::end(outputs_), [](const Output& o) {
            return o.state.load(std::memory_order_acquire) == Slot::Empty;
        });
        if (held || slot == std::end(outputs_)) continue;
        char name[24];
        snprintf(name, sizeof name, "hw:%d,0,0", card);
        snd_rawmidi_t* port = nullptr;
        if (snd_rawmidi_open(nullptr, &port, name, SND_RAWMIDI_NONBLOCK) < 0) continue;
        slot->port = port;
        slot->card = card;
        slot->follower = ClockFollower();
        slot->retryAt = 0;
        slot->state.store(Slot::Live, std::memory_order_release);
        live++;
        fprintf(stderr, "[midi-clock] sending clock to %s, transport starts on the next loop top\n", name);
        g_clockThreadWake.wake();
    }
    g_outputs.store(live, std::memory_order_relaxed);
}

void MidiClock::runPorts() {
    const int64_t startedAt = monotonicMicros();
    int64_t nextScan = 0;
    uint64_t loggedRestarts = 0, loggedFull = 0;
    for (;;) {
        const uint32_t seen = g_portsThreadWake.seen();
        if (!run_.load(std::memory_order_acquire)) break;
        const int64_t now = monotonicMicros();
        const int surfaceCard = controlSurfaceCard();
        for (Output& out : outputs_) {
            const Slot state = out.state.load(std::memory_order_acquire);
            const bool isSurface = surfaceCard >= 0 && out.card == surfaceCard;
            if (state == Slot::Live && isSurface && out.card != cardIndexNamed(ko2DeviceMatchConfig())) {
                out.state.store(Slot::Retire, std::memory_order_release);
                g_clockThreadWake.wake();
            }
            if (state != Slot::Gone) continue;
            snd_rawmidi_close(out.port);
            out.port = nullptr;
            fprintf(stderr, "[midi-clock] released hw:%d,0,0 (%s)\n", out.card, isSurface ? "it is the control surface" : "it went away");
            out.card = -1;
            out.state.store(Slot::Empty, std::memory_order_release);
            nextScan = 0;
        }
        const bool settled = surfaceCard >= 0 || now - startedAt >= kSurfaceGraceMicros;
        if (settled && now >= nextScan) {
            followPorts(surfaceCard, cardIndexNamed(ko2DeviceMatchConfig()));
            nextScan = now + kPortScanMicros;
        }
        const MidiClockStats s = midiClockStats();
        if (s.restarts != loggedRestarts) {
            fprintf(stderr, "[midi-clock] started outputs on a loop top (%llu so far)\n", (unsigned long long)s.restarts);
            loggedRestarts = s.restarts;
        }
        if (s.portFull != loggedFull) {
            fprintf(stderr, "[midi-clock] a port was full, its pulse was held and sent later (%llu so far)\n", (unsigned long long)s.portFull);
            loggedFull = s.portFull;
        }
        const int64_t graceEnd = startedAt + kSurfaceGraceMicros;
        const int64_t wakeAt = settled ? nextScan : std::min(graceEnd, now + kPortPollMicros);
        g_portsThreadWake.sleepWhileUnchanged(seen, wakeAt);
    }
}

}

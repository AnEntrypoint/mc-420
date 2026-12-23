#include "midi_clock.h"
#include "receiver_transport.h"
#include "midi.h"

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
#include <utility>

namespace aloop {

namespace {

constexpr int64_t kLookAgainMicros     = 20000;
constexpr int64_t kPortFullRetryMicros = 1000;
constexpr int64_t kPortScanMicros      = 2000000;
constexpr int64_t kPortPollMicros      = 100000;
constexpr int64_t kSurfaceGraceMicros  = 15000000;

constexpr unsigned char kClockTick = 0xF8;
constexpr unsigned char kClockStart = 0xFA;
constexpr unsigned char kClockContinue = 0xFB;
constexpr unsigned char kClockStop  = 0xFC;
constexpr unsigned char kSongPosition = 0xF2;

std::atomic<int>      g_outputs{0};
std::atomic<uint64_t> g_ticks{0};
std::atomic<uint64_t> g_restarts{0};
std::atomic<uint64_t> g_portFull{0};
std::atomic<uint32_t> g_maxLateUs{0};
std::atomic<int64_t>  g_startLateUs{0};

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

timespec monotonicTimespec(int64_t micros) {
    return timespec{ (time_t)(micros / 1000000), (long)(micros % 1000000) * 1000 };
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

void raiseClockPriority(int audioPriority) {
    const int prio = std::min(audioPriority - 1, kMidiClockPriority);
    if (prio < 1) return;
    sched_param sp{};
    sp.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "[midi-clock] SCHED_FIFO prio %d failed (need rtprio limit), running at normal priority\n", prio);
}

}

void readJoinTrial() {
    FILE* f = fopen("/run/aloop/clock_join", "r");
    if (!f) return;
    char word[16] = "";
    const bool read = fscanf(f, "%15s", word) == 1;
    fclose(f);
    if (!read) return;
    using Join = ClockFollower::Join;
    const std::string wish = word;
    if (wish == "fast") wantedJoin().store(Join::AtThePressThenFast, std::memory_order_relaxed);
    if (wish == "beat") wantedJoin().store(Join::AtThePressThenOverABeat, std::memory_order_relaxed);
    if (wish == "place") wantedJoin().store(Join::OnTheNextBeatInPlace, std::memory_order_relaxed);
}

void wakeClockPorts() { g_portsThreadWake.wake(); }

MidiClockStats midiClockStats() {
    MidiClockStats s;
    s.outputs = g_outputs.load(std::memory_order_relaxed);
    s.ticks = g_ticks.load(std::memory_order_relaxed);
    s.restarts = g_restarts.load(std::memory_order_relaxed);
    s.portFull = g_portFull.load(std::memory_order_relaxed);
    s.maxLateUs = g_maxLateUs.load(std::memory_order_relaxed);
    s.startLateUs = g_startLateUs.load(std::memory_order_relaxed);
    return s;
}

void MidiClock::timelineMoved() { g_clockThreadWake.wake(); }

void MidiClock::close(Output& out) {
    if (out.port) snd_rawmidi_close(out.port);
    if (out.itsKeys) snd_rawmidi_close(out.itsKeys);
    out.port = out.itsKeys = nullptr;
}

void MidiClock::hearItsOwnTransport(Output& out, int64_t now) {
    if (!out.itsKeys) return;
    unsigned char bytes[64];
    for (ssize_t n; (n = snd_rawmidi_read(out.itsKeys, bytes, sizeof bytes)) > 0;) {
        for (ssize_t i = 0; i < n; i++) {
            if (bytes[i] == kClockStart || bytes[i] == kClockContinue) out.follower.startedOnTheDevice(now);
            if (bytes[i] == kClockStop) out.follower.stoppedOnTheDevice();
        }
    }
}

void MidiClock::start(MidiClockWiring wiring, int audioPriority) {
    if (clockStarted_) return;
    wiring_ = std::move(wiring);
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
        close(out);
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
    const ClockTimeline line = wiring_.timeline();
    if (!line.valid || line.bpm <= 1.0) return now + kLookAgainMicros;
    hearItsOwnTransport(out, now);
    const int64_t lead = leadMicros_.load(std::memory_order_relaxed);
    out.follower.setLeadMicros(lead == kLeadOfTheDevice ? out.ownLeadMicros : lead);
    out.follower.setJoin(wantedJoin().load(std::memory_order_relaxed));
    const int64_t deadline = out.follower.deadline(line, now);
    const int64_t at = std::max(deadline, out.retryAt);
    if (at > now) return at;

    static constexpr unsigned char kTick[] = { kClockTick };
    static constexpr unsigned char kFirst[] = { kSongPosition, 0, 0, kClockStart, kClockTick };
    static constexpr unsigned char kAgain[] = { kClockStop, kSongPosition, 0, 0, kClockStart, kClockTick };
    static constexpr unsigned char kStop[] = { kClockStop, kClockTick };
    const ClockFollower::Send what = out.follower.due(wantedTransport().load(std::memory_order_relaxed));
    const bool restart = what == ClockFollower::Send::RestartAndTick;
    const bool join = what == ClockFollower::Send::JoinAndTick;
    const int place = join ? out.follower.sixteenthsIntoTheLoop() : 0;
    const unsigned char inPlace[] = { kClockStop, kSongPosition, (unsigned char)(place & 0x7F), (unsigned char)(place >> 7), kClockContinue, kClockTick };
    const bool halt = what == ClockFollower::Send::StopAndTick;
    const unsigned char* bytes = join ? (out.follower.playing() ? inPlace : inPlace + 1) : halt ? kStop : !restart ? kTick : out.follower.playing() ? kAgain : kFirst;
    const size_t count = join ? sizeof inPlace - (out.follower.playing() ? 0 : 1) : halt ? sizeof kStop : !restart ? sizeof kTick : out.follower.playing() ? sizeof kAgain : sizeof kFirst;
    const ssize_t wrote = (restart || join || halt) && roomIn(out.port) < count ? -EAGAIN : snd_rawmidi_write(out.port, bytes, count);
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
    if (restart || join) {
        g_startLateUs.store(out.follower.startLateMicros(), std::memory_order_relaxed);
        g_restarts.fetch_add(1, std::memory_order_relaxed);
    }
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
        bool anyLive = false, anyPlays = false;
        for (Output& out : outputs_) {
            const Slot state = out.state.load(std::memory_order_acquire);
            if (state == Slot::Retire) {
                out.state.store(Slot::Gone, std::memory_order_release);
                g_portsThreadWake.wake();
            }
            if (state == Slot::Live) {
                anyLive = true;
                next = std::min(next, serve(out, now));
                anyPlays = anyPlays || out.follower.playing();
            }
        }
        someReceiverPlays().store(anyPlays, std::memory_order_relaxed);
        g_clockThreadWake.sleepWhileUnchanged(seen, anyLive ? next : kSleepUntilWoken);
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
    for (const ClockPort& port : wiring_.outputs(surfaceCard, ko2Card)) {
        const int card = port.card;
        const bool held = std::any_of(std::begin(outputs_), std::end(outputs_), [&port](const Output& o) {
            return o.state.load(std::memory_order_acquire) != Slot::Empty && o.card == port.card && o.subdevice == port.subdevice;
        });
        Output* slot = std::find_if(std::begin(outputs_), std::end(outputs_), [](const Output& o) {
            return o.state.load(std::memory_order_acquire) == Slot::Empty;
        });
        if (held || slot == std::end(outputs_)) continue;
        char name[24];
        snprintf(name, sizeof name, "hw:%d,0,%d", card, port.subdevice);
        snd_rawmidi_t* opened = nullptr;
        if (snd_rawmidi_open(nullptr, &opened, name, SND_RAWMIDI_NONBLOCK) < 0) continue;
        slot->port = opened;
        if (card != ko2Card || snd_rawmidi_open(&slot->itsKeys, nullptr, name, SND_RAWMIDI_NONBLOCK) < 0) slot->itsKeys = nullptr;
        slot->ownLeadMicros = card == ko2Card ? kKoAnswersAfterMicros : 0;
        slot->card = card;
        slot->subdevice = port.subdevice;
        slot->follower = ClockFollower();
        slot->retryAt = 0;
        slot->state.store(Slot::Live, std::memory_order_release);
        live++;
        fprintf(stderr, "[midi-clock] sending clock to %s, it starts with the first loop\n", name);
        g_clockThreadWake.wake();
    }
    g_outputs.store(live, std::memory_order_relaxed);
    clockReceiverCount().store(live, std::memory_order_relaxed);
    koGetsOurClock().store(ko2Card >= 0 && std::any_of(std::begin(outputs_), std::end(outputs_), [ko2Card](const Output& o) {
        return o.state.load(std::memory_order_acquire) == Slot::Live && o.card == ko2Card;
    }), std::memory_order_relaxed);
}

void MidiClock::runPorts() {
    const int64_t startedAt = monotonicMicros();
    int64_t nextScan = 0;
    uint64_t loggedRestarts = 0, loggedFull = 0;
    for (;;) {
        const uint32_t seen = g_portsThreadWake.seen();
        if (!run_.load(std::memory_order_acquire)) break;
        const int64_t now = monotonicMicros();
        const int surfaceCard = wiring_.controlSurfaceCard();
        const int ko2Card = wiring_.ko2Card();
        for (Output& out : outputs_) {
            const Slot state = out.state.load(std::memory_order_acquire);
            const bool isSurface = surfaceCard >= 0 && out.card == surfaceCard;
            if (state == Slot::Live && isSurface && out.card != ko2Card) {
                out.state.store(Slot::Retire, std::memory_order_release);
                g_clockThreadWake.wake();
            }
            if (state != Slot::Gone) continue;
            close(out);
            fprintf(stderr, "[midi-clock] released hw:%d,0,%d (%s)\n", out.card, out.subdevice, isSurface ? "it is the control surface" : "it went away");
            out.card = -1;
            out.subdevice = 0;
            out.state.store(Slot::Empty, std::memory_order_release);
            nextScan = 0;
        }
        readJoinTrial();
        const bool settled = surfaceCard >= 0 || now - startedAt >= kSurfaceGraceMicros;
        if (settled && now >= nextScan) {
            followPorts(surfaceCard, ko2Card);
            nextScan = now + kPortScanMicros;
        }
        const MidiClockStats s = midiClockStats();
        if (s.restarts != loggedRestarts) {
            fprintf(stderr, "[midi-clock] started outputs (%llu so far), the last one %lld us off its place\n", (unsigned long long)s.restarts, (long long)s.startLateUs);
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

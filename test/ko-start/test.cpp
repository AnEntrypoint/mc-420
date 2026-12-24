#include "../../src/control/midi_clock.h"
#include "../../src/control/receiver_transport.h"
#include "../../src/dsp/event_wake.h"

#include <alsa/asoundlib.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

struct _snd_rawmidi { int card; bool isInput; };
struct _snd_rawmidi_status { size_t room; };

namespace {

constexpr int kKoCard = 2, kSynthCard = 3;
constexpr int64_t kMeasuredEp40DelayMicros = 24000;
struct Sent { unsigned char byte; int64_t at; };

std::mutex g_guard;
std::vector<Sent> g_sent[8];
std::vector<unsigned char> g_pressedOnTheKo;

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

void waitUntil(int64_t at) { std::this_thread::sleep_for(std::chrono::microseconds(std::max<int64_t>(0, at - monotonicMicros()))); }

std::vector<int64_t> timesOf(int card, unsigned char byte) {
    const std::lock_guard<std::mutex> hold(g_guard);
    std::vector<int64_t> at;
    for (const Sent& s : g_sent[card]) if (s.byte == byte) at.push_back(s.at);
    return at;
}

int failures = 0;
void expect(const std::string& what, bool ok) {
    printf("ko-start: %s: %s\n", what.c_str(), ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

struct Grid {
    std::mutex guard;
    aloop::ClockTimeline line;
    void set(int64_t at, double beat, double bpm, double loopBeats, int seq) {
        const std::lock_guard<std::mutex> hold(guard);
        line.valid = true;
        line.atMicros = at;
        line.beat = beat;
        line.bpm = bpm;
        line.loopBeats = loopBeats;
        line.gridSeq = seq;
    }
    aloop::ClockTimeline now() { const std::lock_guard<std::mutex> hold(guard); return line; }
};


}

int snd_rawmidi_open(snd_rawmidi_t** in, snd_rawmidi_t** out, const char* name, int) {
    const int card = atoi(name + 3);
    if (in) *in = new _snd_rawmidi{card, true};
    if (out) *out = new _snd_rawmidi{card, false};
    return 0;
}
int snd_rawmidi_close(snd_rawmidi_t* port) { delete port; return 0; }
ssize_t snd_rawmidi_write(snd_rawmidi_t* port, const void* bytes, size_t count) {
    const int64_t at = monotonicMicros();
    const std::lock_guard<std::mutex> hold(g_guard);
    for (size_t i = 0; i < count; i++) g_sent[port->card].push_back({((const unsigned char*)bytes)[i], at});
    return (ssize_t)count;
}
ssize_t snd_rawmidi_read(snd_rawmidi_t* port, void* bytes, size_t) {
    const std::lock_guard<std::mutex> hold(g_guard);
    if (port->card != kKoCard || g_pressedOnTheKo.empty()) return -EAGAIN;
    *(unsigned char*)bytes = g_pressedOnTheKo.back();
    g_pressedOnTheKo.pop_back();
    return 1;
}
size_t snd_rawmidi_status_sizeof(void) { return sizeof(_snd_rawmidi_status); }
int snd_rawmidi_status(snd_rawmidi_t*, snd_rawmidi_status_t* s) { s->room = 4096; return 0; }
size_t snd_rawmidi_status_get_avail(const snd_rawmidi_status_t* s) { return s->room; }

constexpr double kOffTheGridMs = 0.1;

bool timeIsVirtual() {
    const int64_t from = monotonicMicros();
    for (volatile int spin = 0; spin < 20000000; spin = spin + 1) {}
    return monotonicMicros() == from;
}

int main() {
    Grid grid;
    expect("time stands still while the test computes, so a busy computer changes nothing", timeIsVirtual());
    const int64_t t0 = monotonicMicros();
    grid.set(t0, 1.3, 120.0, 0.0, 0);
    aloop::MidiClockWiring wiring;
    wiring.timeline = [&] { return grid.now(); };
    wiring.controlSurfaceCard = [] { return 1; };
    wiring.ko2Card = [] { return kKoCard; };
    wiring.outputs = [](int, int) { return std::vector<aloop::ClockPort>{{kKoCard, 0}, {kSynthCard, 0}}; };
    aloop::MidiClock clock;
    clock.start(wiring, 0);
    waitUntil(t0 + 2500000);
    expect("at power-on the KO has the clock", timesOf(kKoCard, 0xF8).size() > 100);
    expect("at power-on nobody gets a Start or a Stop", timesOf(kKoCard, 0xFA).empty() && timesOf(kSynthCard, 0xFA).empty() && timesOf(kKoCard, 0xFC).empty());

    const int64_t press = monotonicMicros();
    grid.set(press, 2.0, 150.0, 2.0, 1);
    const aloop::ClockTimeline loops = grid.now();
    aloop::wakeEventFd(aloop::MidiClock::wakeFd());
    waitUntil(press + 2000000);
    const std::vector<int64_t> ko = timesOf(kKoCard, 0xFA), synth = timesOf(kSynthCard, 0xFA);
    const double koOff = ko.empty() ? 99.0 : (double)(ko[0] - press) / 1000.0, synthOff = synth.empty() ? 99.0 : (double)(synth[0] - press) / 1000.0;
    const std::vector<int64_t> ticks = timesOf(kKoCard, 0xF8);
    double worstOff = 0.0;
    for (const int64_t at : ticks) if (at > press + 600000 && at < press + 2000000) worstOff = std::max(worstOff, std::fabs(std::remainder(loops.pulseAt(at + kMeasuredEp40DelayMicros), 1.0)) * 400.0 / 24.0);
    printf("ko-start: the KO gets its Start %.3f ms after the press; from a beat and a half on its pulses sound within %.3f ms of the grid; another device gets its Start after %.3f ms\n", koOff, worstOff, synthOff);
    expect("the first loop starts the KO once, at the press itself", ko.size() == 1 && koOff >= 0.0 && koOff < kOffTheGridMs);
    expect("from a beat and a half on the KO sounds on the grid, its measured delay included", ticks.size() > 100 && worstOff < kOffTheGridMs);
    expect("a device that answers at once starts with the press itself", synth.size() == 1 && synthOff >= 0.0 && synthOff < kOffTheGridMs);

    grid.set(press, 2.0, 150.0, 0.0, 1);
    waitUntil(press + 2600000);
    const int64_t undo = monotonicMicros();
    grid.set(undo, 2.0 + std::fmod(loops.pulseAt(undo) / 24.0, 2.0), 150.0, 2.0, 2);
    clock.timelineMoved();
    waitUntil(undo + 1500000);
    expect("clear and undo send no Start and no Stop", timesOf(kKoCard, 0xFA).size() == 1 && timesOf(kKoCard, 0xFC).empty() && timesOf(kSynthCard, 0xFA).size() == 1);

    aloop::toggleClockReceivers();
    waitUntil(undo + 2000000);
    expect("the start/stop pad stops it", timesOf(kKoCard, 0xFC).size() == 1 && !aloop::clockReceiversRun());
    { const std::lock_guard<std::mutex> hold(g_guard); g_pressedOnTheKo.push_back(0xFA); }
    grid.set(undo, 2.0, 150.0, 0.0, 2);
    waitUntil(undo + 2100000);
    aloop::wantedTransport().store(aloop::ClockFollower::Transport::WithTheFirstLoop);
    waitUntil(undo + 2200000);
    grid.set(monotonicMicros(), 4.0, 133.0, 4.0, 3);
    clock.timelineMoved();
    waitUntil(undo + 5000000);
    expect("play pressed on a stopped KO is not answered with another Stop", timesOf(kKoCard, 0xFC).size() == 1);
    expect("a KO that somebody started on the device is left playing by the next first loop", timesOf(kKoCard, 0xFA).size() == 1 && timesOf(kKoCard, 0xFC).size() == 1 && timesOf(kSynthCard, 0xFA).size() == 2);
    clock.stop();
    printf("ko-start: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

#include "../../src/control/midi_clock.h"
#include "../../src/control/receiver_transport.h"
#include "../../src/control/clock_routing.h"
#include "../../src/control/controller_registry.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <time.h>
#include <vector>

namespace {

struct Arrival { unsigned char byte; int64_t at; };

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

int failures = 0;
void expect(const char* what, bool ok, const char* detail) {
    printf("%s  %s: %s\n", ok ? "PASS" : "FAIL", what, detail);
    if (!ok) failures++;
}

aloop::ClockTimeline line(int64_t atMicros, double beat, double bpm) {
    aloop::ClockTimeline l;
    l.valid = true;
    l.atMicros = atMicros;
    l.beat = beat;
    l.bpm = bpm;
    return l;
}

size_t findRun(const std::vector<Arrival>& got, size_t from, const std::vector<unsigned char>& run) {
    for (size_t i = from; i + run.size() <= got.size(); i++) {
        bool same = true;
        for (size_t k = 0; k < run.size() && same; k++) same = got[i + k].byte == run[k];
        if (same) return i;
    }
    return got.size();
}

}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: clock-virmidi <VirMIDI card index>\n");
        return 2;
    }
    const int card = atoi(argv[1]);
    char inputName[32];
    snprintf(inputName, sizeof inputName, "hw:%d,1,0", card);
    snd_rawmidi_t* input = nullptr;
    if (snd_rawmidi_open(&input, nullptr, inputName, 0) < 0) {
        fprintf(stderr, "cannot open %s for reading\n", inputName);
        return 2;
    }

    std::vector<Arrival> got;
    got.reserve(1 << 16);
    std::atomic<bool> reading{true};
    std::thread reader([&] {
        unsigned char buf[64];
        while (reading.load(std::memory_order_acquire)) {
            pollfd pfd{};
            snd_rawmidi_poll_descriptors(input, &pfd, 1);
            if (poll(&pfd, 1, 50) <= 0) continue;
            const ssize_t n = snd_rawmidi_read(input, buf, sizeof buf);
            const int64_t at = monotonicMicros();
            for (ssize_t i = 0; i < n; i++) got.push_back({buf[i], at});
        }
    });

    const int64_t t0 = monotonicMicros();
    const aloop::ClockTimeline before = line(t0, 1.3, 120.0);
    const int64_t press = t0 + 30 * 1000000;
    const aloop::ClockTimeline after = line(press, 16.0, 100.0);
    constexpr int64_t kLead = 5000;

    const std::vector<int> routed = aloop::clockOutputCards(-1, -1, 8, aloop::cardIsKnownController);
    std::vector<int> onlyVirmidi;
    std::string routedText;
    for (int c : routed) {
        routedText += (routedText.empty() ? "" : ",") + std::to_string(c);
        if (c == card) onlyVirmidi.push_back(c);
    }
    printf("clock routing on this host chose cards %s; the witness keeps card %d (MIDI interface: %s)\n",
           routedText.c_str(), card, aloop::cardIsMidiInterface(card) ? "yes" : "no");

    aloop::MidiClockWiring wiring;
    wiring.timeline = [&] { return monotonicMicros() < press ? before : after; };
    wiring.controlSurfaceCard = [] { return -1; };
    wiring.ko2Card = [] { return -1; };
    wiring.outputs = [onlyVirmidi](int, int) { return aloop::clockOutputPorts(onlyVirmidi); };
    aloop::wantedTransport().store(aloop::ClockFollower::Transport::OnTheNextBar);
    aloop::MidiClock clock;
    const int64_t clockStartedAt = monotonicMicros();
    clock.start(wiring, 0);
    while (monotonicMicros() < press + 3 * 1000000) {
        if (monotonicMicros() > press - 4 * 1000000) clock.setLeadMicros(kLead);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    clock.stop();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    reading.store(false, std::memory_order_release);
    reader.join();
    snd_rawmidi_close(input);

    char detail[320];
    if (got.empty()) {
        expect("clock bytes arrive through the virtual port", false, "nothing arrived");
        return 1;
    }
    const int64_t firstPulse = (int64_t)std::llround(before.pulseAt(got.front().at));
    const int64_t barPulse = (firstPulse + aloop::kBarPulses - 1) / aloop::kBarPulses * aloop::kBarPulses;
    const size_t first = findRun(got, 0, {0xF2, 0x00, 0x00, 0xFA, 0xF8});
    const bool started = first < got.size();
    const int64_t bar = (int64_t)std::llround(before.microsOfPulse((double)barPulse));
    snprintf(detail, sizeof detail, "the first pulse came %.3f s after the clock started (no control surface, so after the grace), at Link pulse %lld; F2 00 00 FA F8 arrived %lld us from Link beat %lld, the next bar line",
             (double)(got.front().at - clockStartedAt) * 1e-6, (long long)firstPulse, started ? (long long)(got[first + 3].at - bar) : -1LL, (long long)(barPulse / 24));
    expect("the first start is on the next bar", started && std::llabs(got[first + 3].at - bar) < 3000, detail);

    int pulsesBefore = 0;
    for (size_t i = 0; i < first && i < got.size(); i++) pulsesBefore += got[i].byte == 0xF8;
    snprintf(detail, sizeof detail, "%d F8 before the start, %lld pulses from the first to the bar line", pulsesBefore, (long long)(barPulse - firstPulse));
    expect("the clock runs before transport starts", std::llabs(pulsesBefore - (barPulse - firstPulse)) <= 1, detail);

    std::vector<int64_t> ticks;
    const int64_t steadyFrom = started ? got[first].at + 500000 : press, steadyTo = press - 4500000;
    for (const Arrival& a : got) if (a.byte == 0xF8 && a.at > steadyFrom && a.at < steadyTo) ticks.push_back(a.at);
    double shortest = 1e9, longest = 0.0, worstPhase = 0.0;
    for (size_t i = 1; i < ticks.size(); i++) {
        const double gap = (double)(ticks[i] - ticks[i - 1]);
        shortest = std::min(shortest, gap);
        longest = std::max(longest, gap);
    }
    for (int64_t at : ticks) worstPhase = std::max(worstPhase, std::fabs(std::remainder(before.pulseAt(at), 1.0)) * before.pulseMicros());
    const double perBeat = ticks.size() > 1 ? (double)(ticks.size() - 1) / ((double)(ticks.back() - ticks.front()) * 1e-6 * 2.0) : 0.0;
    snprintf(detail, sizeof detail, "%zu pulses at %.3f per beat, intervals %.0f..%.0f us (nominal 20833), worst %.0f us off the Link pulse",
             ticks.size(), perBeat, shortest, longest, worstPhase);
    expect("24 ppqn at 120 bpm through the virtual port", ticks.size() > 300 && std::fabs(perBeat - 24.0) < 0.02 && worstPhase < 3000.0, detail);

    double worstLead = 0.0;
    int leadTicks = 0;
    for (const Arrival& a : got) {
        if (a.byte != 0xF8 || a.at < press - 3500000 || a.at > press - 200000) continue;
        worstLead = std::max(worstLead, std::fabs(std::remainder(before.pulseAt(a.at + kLead), 1.0)) * before.pulseMicros());
        leadTicks++;
    }
    snprintf(detail, sizeof detail, "%d pulses sent with a 5 ms lead land within %.0f us of the Link pulse 5 ms later", leadTicks, worstLead);
    expect("a measured lead sends each pulse that much earlier", leadTicks > 100 && worstLead < 3000.0, detail);

    const size_t again = findRun(got, first + 5, {0xFC, 0xF2, 0x00, 0x00, 0xFA, 0xF8});
    const bool restarted = again < got.size();
    const int64_t nextBar = (int64_t)std::llround(after.microsOfPulse(20.0 * 24)) - kLead;
    snprintf(detail, sizeof detail, "FC F2 00 00 FA F8 arrived %lld us from beat 20 of the new timeline less the lead (%.3f beats after the press)",
             restarted ? (long long)(got[again + 4].at - nextBar) : -1LL,
             restarted ? (double)(got[again + 4].at - press) * 100.0 / 60.0e6 : -1.0);
    expect("a new first loop restarts the transport on the next bar", restarted && std::llabs(got[again + 4].at - nextBar) < 3000, detail);

    const bool stopped = !got.empty() && got.back().byte == 0xFC;
    snprintf(detail, sizeof detail, "last byte %02X", got.empty() ? 0 : got.back().byte);
    expect("stopping the clock sends FC", stopped, detail);

    const aloop::MidiClockStats s = aloop::midiClockStats();
    snprintf(detail, sizeof detail, "%llu ticks, %llu restarts, %llu full, worst late %u us",
             (unsigned long long)s.ticks, (unsigned long long)s.restarts, (unsigned long long)s.portFull, s.maxLateUs);
    expect("two transport starts in the stats", s.restarts == 2, detail);

    printf("clock-virmidi: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

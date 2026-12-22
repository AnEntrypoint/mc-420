#include "../../src/control/controller_registry.h"
#include "../../src/control/input_edges.h"
#include "../../src/control/rawmidi_stamps.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aloop;

static int failures = 0;
static void expect(const std::string& what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) failures++;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: din-virmidi <virmidi card>\n"); return 2; }
    const int card = std::atoi(argv[1]);
    const std::vector<int> bound = controlCardsToBind("EP-40");
    std::string shown;
    for (int c : bound) shown += (shown.empty() ? "" : ",") + std::to_string(c);
    std::printf("cards bound on this host: %s\n", shown.empty() ? "none" : shown.c_str());
    expect("the virtual MIDI card binds", std::find(bound.begin(), bound.end(), card) != bound.end());
    expect("as a MIDI interface, not a controller, so its output stays free for the clock", cardIsMidiInterface(card) && !cardIsKnownController(card));
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    expect("with the DIN keyboard profile", profilesForCard(card, found, kMaxProfilesPerCard) == 1 && found[0] == &midiInterfaceProfile());

    char inDev[24], outDev[24];
    std::snprintf(inDev, sizeof inDev, "hw:%d,0,0", card);
    std::snprintf(outDev, sizeof outDev, "hw:%d,1,0", card);
    snd_rawmidi_t* in = nullptr;
    snd_rawmidi_t* out = nullptr;
    if (snd_rawmidi_open(&in, nullptr, inDev, SND_RAWMIDI_NONBLOCK) < 0) { std::printf("FAIL cannot open %s\n", inDev); return 1; }
    if (snd_rawmidi_open(nullptr, &out, outDev, 0) < 0) { std::printf("FAIL cannot open %s\n", outDev); return 1; }
    const bool stamped = readsKernelStamps(in);
    expect("the input reads kernel timestamps on CLOCK_MONOTONIC_RAW", stamped);

    const uint8_t sent[] = {
        0x95, 60, 100,
        0x95, 60, 100,
        0xF8,
        0x85, 60, 0,
        0xB3, 64, 127,
        0xB3, 64, 90,
        0xB3, 64, 0,
        0xE0, 0, 64,
    };
    uint8_t primed[16];
    readWithStamp(in, stamped, primed, sizeof primed);
    const int64_t sentAt = monotonicRawMicros();
    snd_rawmidi_write(out, sent, sizeof sent);
    snd_rawmidi_drain(out);

    MidiParser parser;
    ControllerSurface surface(midiInterfaceProfile());
    InputEdges edges;
    const int source = edges.open();
    std::vector<MidiMsg> delivered;
    int64_t worstStampUs = 0, firstStamp = 0;
    const int64_t deadline = monotonicRawMicros() + 500000;
    while (monotonicRawMicros() < deadline && delivered.size() < 5) {
        uint8_t buf[64];
        const ssize_t got = readWithStamp(in, stamped, buf, sizeof buf);
        if (got <= 0) { struct timespec nap{ 0, 1000000 }; nanosleep(&nap, nullptr); continue; }
        if (!firstStamp) firstStamp = currentPressMicros();
        worstStampUs = std::max(worstStampUs, currentPressMicros() - sentAt);
        for (ssize_t i = 0; i < got; i++) {
            MidiMsg raw;
            if (!parser.feed(buf[i], raw)) continue;
            MidiMsg mapped[ControllerSurface::kMaxOut];
            const int n = surface.map(raw, mapped);
            for (int k = 0; k < n; k++) if (edges.admit(source, mapped[k])) delivered.push_back(mapped[k]);
        }
    }
    for (const MidiMsg& m : delivered) std::printf("     delivered %02x ch%d %d %d\n", m.type, m.channel, m.d1, m.d2);
    auto at = [&](size_t i, uint8_t type, uint8_t ch, uint8_t d1, uint8_t d2) {
        return i < delivered.size() && delivered[i].type == type && delivered[i].channel == ch && delivered[i].d1 == d1 && delivered[i].d2 == d2;
    };
    expect("a note on DIN channel 6 plays the keybed (channel 1) once; its repeat and the clock byte are dropped", at(0, kNoteOn, kApcKeybedChannel, 60, 100) && at(1, kNoteOff, kApcKeybedChannel, 60, 0));
    expect("the sustain pedal passes down and up once; the half-pedal value between is dropped", at(2, kControlChange, 0, kSustainCc, 127) && at(3, kControlChange, 0, kSustainCc, 0));
    expect("pitch bend arrives as the mod wheel", at(4, kControlChange, 0, kApcModWheelCc, 64) && delivered.size() == 5);
    char what[160];
    std::snprintf(what, sizeof what, "the kernel stamps the bytes %lld us after they were written (first stamp %lld us)", (long long)worstStampUs, (long long)(firstStamp - sentAt));
    expect(what, firstStamp >= sentAt && worstStampUs < 20000);
    snd_rawmidi_close(in);
    snd_rawmidi_close(out);
    std::printf(failures ? "din-virmidi: FAIL\n" : "din-virmidi: PASS\n");
    return failures ? 1 : 0;
}

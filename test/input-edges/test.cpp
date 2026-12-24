#include "../../src/control/input_edges.h"

#include <cstdio>
#include <string>
#include <vector>

using aloop::InputEdges;
using aloop::MidiMsg;

static int failures = 0;
static void expect(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static MidiMsg on(int ch, int note) { return MidiMsg{ aloop::kNoteOn, (uint8_t)ch, (uint8_t)note, 127 }; }
static MidiMsg off(int ch, int note) { return MidiMsg{ aloop::kNoteOff, (uint8_t)ch, (uint8_t)note, 0 }; }
static MidiMsg zeroOn(int ch, int note) { return MidiMsg{ aloop::kNoteOn, (uint8_t)ch, (uint8_t)note, 0 }; }
static MidiMsg pedal(int v) { return MidiMsg{ aloop::kControlChange, 0, aloop::kSustainCc, (uint8_t)v }; }
static MidiMsg knob(int cc, int v) { return MidiMsg{ aloop::kControlChange, 0, (uint8_t)cc, (uint8_t)v }; }

int main() {
    InputEdges edges;
    const int apc = edges.open();
    const int mini = edges.open();
    expect("sources open with distinct ids", apc >= 0 && mini >= 0 && apc != mini);

    expect("a press passes", edges.admit(apc, on(0, 66)));
    expect("the APC's repeated note-on for a held pad is dropped", !edges.admit(apc, on(0, 66)));
    expect("its release passes", edges.admit(apc, off(0, 66)));
    expect("a second release is dropped", !edges.admit(apc, off(0, 66)));
    expect("a note-off for a note never pressed is dropped", !edges.admit(apc, off(0, 38)));
    expect("note-on with velocity 0 is a release", edges.admit(apc, on(0, 38)) && edges.admit(apc, zeroOn(0, 38)));
    expect("the same note on another channel is another key", edges.admit(apc, on(0, 60)) && edges.admit(apc, on(1, 60)));
    edges.admit(apc, off(0, 60));
    edges.admit(apc, off(1, 60));

    expect("two surfaces holding one pad: the first press passes", edges.admit(apc, on(0, 7)));
    expect("the second surface's press of a held pad is dropped", !edges.admit(mini, on(0, 7)));
    expect("the first release of two holders is dropped", !edges.admit(apc, off(0, 7)));
    expect("the last release passes", edges.admit(mini, off(0, 7)));

    expect("a drum key held on the keybed and struck on a pad of the same keyboard plays again", edges.admit(apc, on(1, 48)) && edges.retriggersKey(apc, on(1, 48), InputEdges::kPadLane) && edges.admit(apc, on(1, 48), InputEdges::kPadLane));
    expect("the pad's release leaves the key down and the key's release ends it", !edges.admit(apc, off(1, 48), InputEdges::kPadLane) && edges.admit(apc, off(1, 48)) && !edges.holdsAnything(apc));

    expect("pedal down passes", edges.admit(apc, pedal(127)));
    expect("half-pedal values while down are dropped", !edges.admit(apc, pedal(90)) && !edges.admit(apc, pedal(64)));
    expect("pedal up passes once", edges.admit(apc, pedal(0)) && !edges.admit(apc, pedal(10)));
    expect("other controllers pass every value", edges.admit(apc, knob(48, 10)) && edges.admit(apc, knob(48, 10)));

    edges.admit(apc, on(0, 0x5B));
    edges.admit(apc, on(0, 0x62));
    edges.admit(apc, on(0, 3));
    edges.admit(apc, on(1, 48));
    edges.admit(apc, pedal(127));
    edges.admit(mini, on(0, 3));
    expect("the closing source holds something", edges.holdsAnything(apc));
    std::vector<MidiMsg> released;
    edges.close(apc, [&](const MidiMsg& m) { released.push_back(m); });
    auto has = [&](uint8_t type, uint8_t ch, uint8_t d1, uint8_t d2) {
        for (const MidiMsg& m : released) if (m.type == type && m.channel == ch && m.d1 == d1 && m.d2 == d2) return true;
        return false;
    };
    expect("closing a source releases PLAY, SHIFT and the keybed note it held", has(aloop::kNoteOff, 0, 0x5B, 0) && has(aloop::kNoteOff, 0, 0x62, 0) && has(aloop::kNoteOff, 1, 48, 0));
    expect("and lifts the sustain pedal", has(aloop::kControlChange, 0, aloop::kSustainCc, 0));
    expect("a pad still held on another surface is not released", !has(aloop::kNoteOff, 0, 3, 0) && released.size() == 4);
    expect("a closed source's messages pass unfiltered no more: its id is free again", edges.open() == apc);
    expect("the other surface still owns its pad", edges.admit(mini, off(0, 3)));

    const int bender = edges.open();
    edges.bent(bender, true);
    released.clear();
    edges.letGo(bender, [&](const MidiMsg& m) { released.push_back(m); });
    expect("a keyboard that goes with its wheel bent leaves the pitch centred", released.size() == 1 && has(aloop::kControlChange, 0, aloop::kApcAbsolutePitchCc, 64));
    released.clear();
    expect("a source that let go is still open and centres nothing twice", edges.admit(bender, on(0, 9)));
    edges.close(bender, [&](const MidiMsg& m) { released.push_back(m); });
    expect("and closes with only what it holds", released.size() == 1 && has(aloop::kNoteOff, 0, 9, 0));

    expect("a message from no source passes as it is", edges.admit(InputEdges::kNoSource, on(0, 66)) && edges.admit(InputEdges::kNoSource, on(0, 66)));

    std::printf(failures ? "input-edges: FAIL\n" : "input-edges: PASS\n");
    return failures ? 1 : 0;
}

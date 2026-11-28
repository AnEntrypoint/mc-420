#include "controller_profile.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace aloop;

static int g_failed = 0;
static int g_checked = 0;
static bool g_wrongExpectation = false;

static void expect(bool ok, const char* what, int a = 0, int b = 0) {
    g_checked++;
    if (!ok) { g_failed++; std::printf("FAIL %s (%d, %d)\n", what, a, b); }
}

static bool rewrite(MidiMsg& m) { return rewriteForController(ControllerKind::MpkMiniMk3, m); }

static void keys() {
    for (int note = 0; note < 128; note++) {
        MidiMsg on = { kNoteOn, kMpkKeysChannel, (uint8_t)note, 100 };
        expect(rewrite(on) && on.type == kNoteOn && on.channel == kApcKeybedChannel && on.d1 == note && on.d2 == 100, "key note on keeps the note on the APC keybed channel", note);
        MidiMsg off = { kNoteOff, kMpkKeysChannel, (uint8_t)note, 0 };
        expect(rewrite(off) && off.type == kNoteOff && off.channel == kApcKeybedChannel && off.d1 == note, "key note off keeps the note on the APC keybed channel", note);
    }
}

static void pads() {
    for (int pad = 0; pad < 16; pad++) {
        const uint8_t apcNote = mpkPadApcNote(pad);
        MidiMsg on = { kNoteOn, kMpkPadsChannel, mpkPadNote(pad), 90 };
        expect(rewrite(on) && on.type == kNoteOn && on.channel == kApcPadChannel && on.d1 == apcNote && on.d2 == 90, "pad press maps to its APC note", pad, apcNote);
        MidiMsg off = { kNoteOff, kMpkPadsChannel, mpkPadNote(pad), 0 };
        expect(rewrite(off) && off.type == kNoteOff && off.d1 == apcNote, "pad release maps to its APC note", pad, apcNote);
        MidiMsg zero = { kNoteOn, kMpkPadsChannel, mpkPadNote(pad), 0 };
        expect(rewrite(zero) && zero.d1 == apcNote && zero.d2 == 0, "pad note on with velocity 0 stays a release", pad);
    }
    for (int pad = 0; pad < 8; pad++) {
        const uint8_t apcNote = mpkPadApcNote(pad);
        const int row = apcNote / kApcCols, col = apcNote % kApcCols;
        expect(gridLooperIndex(row, col) == pad, "bank A pad reaches looper pad", pad, gridLooperIndex(row, col));
    }
    const uint8_t want[8] = { kApcBtnDubFx, kApcBtnGuitarFx, kApcBtnLofiFx, kApcBtnShift, kApcBtnStopAll, kApcBtnPlay, kApcLiveLedNote, kApcQuantModePadNote };
    for (int i = 0; i < 8; i++) expect(mpkPadApcNote(8 + i) == want[i], "bank B pad reaches its function note", i, mpkPadApcNote(8 + i));
    for (int a = 0; a < 16; a++) for (int b = a + 1; b < 16; b++)
        expect(mpkPadNote(a) != mpkPadNote(b) && mpkPadApcNote(a) != mpkPadApcNote(b), "no two pads share a note", a, b);
}

static void knobs() {
    for (int k = 0; k < kFxKnobCount; k++) {
        MidiMsg m = { kControlChange, 0, (uint8_t)(kMpkKnobFirstCc + k), 77 };
        expect(rewrite(m) && m.type == kControlChange && m.channel == kApcPadChannel && m.d1 == kFxKnobCcNumbers[k] && m.d2 == 77, "knob maps to the APC knob CC", k, kFxKnobCcNumbers[k]);
        MidiMsg other = { kControlChange, 5, (uint8_t)(kMpkKnobFirstCc + k), 5 };
        expect(rewrite(other) && other.d1 == kFxKnobCcNumbers[k] && other.channel == kApcPadChannel, "knob maps on any channel", k);
    }
}

static void joystickAndPedal() {
    for (int v = 0; v < 128; v += 9) {
        MidiMsg bend = { kPitchBend, 0, 0, (uint8_t)v };
        expect(rewrite(bend) && bend.type == kControlChange && bend.d1 == kApcAbsolutePitchCc && bend.d2 == v && bend.channel == kApcPadChannel, "joystick X maps to the absolute pitch CC", v);
        MidiMsg mod = { kControlChange, 0, kMpkModulationCc, (uint8_t)v };
        expect(rewrite(mod) && mod.d1 == kApcModWheelCc && mod.d2 == v && mod.channel == kApcPadChannel, "joystick Y maps to the mod wheel CC", v);
    }
    MidiMsg sustain = { kControlChange, 0, kSustainCc, 127 };
    expect(rewrite(sustain) && sustain.d1 == kSustainCc && sustain.d2 == 127, "sustain pedal passes through");
}

static void unmappedAndApc() {
    MidiMsg stray = { kControlChange, 0, 20, 1 };
    expect(!rewrite(stray), "an unmapped CC is dropped");
    MidiMsg wrongChannelPad = { kNoteOn, 3, mpkPadNote(0), 100 };
    expect(!rewrite(wrongChannelPad), "a pad note on the wrong channel is dropped");
    for (int type : { 0x80, 0x90, 0xB0, 0xE0 }) {
        MidiMsg m = { (uint8_t)type, 0, 40, 64 };
        const MidiMsg before = m;
        expect(rewriteForController(ControllerKind::ApcKey25, m) && std::memcmp(&m, &before, sizeof m) == 0, "APC messages pass through unchanged", type);
        expect(rewriteForController(ControllerKind::None, m) && std::memcmp(&m, &before, sizeof m) == 0, "no profile passes messages through unchanged", type);
    }
}

static void ids() {
    expect(controllerKindForUsbId("09e8:0027") == ControllerKind::ApcKey25, "APC Key 25 id");
    expect(controllerKindForUsbId("09e8:0049") == ControllerKind::MpkMiniMk3, "MPK Mini mk3 id");
    expect(controllerKindForUsbId("0763:410b") == ControllerKind::None, "an audio interface is not a controller");
}

static void everyOutputIsHandled() {
    for (const ProfileRow& r : kMpkMiniMk3Rows) {
        const bool pad = r.outChannel == kApcPadChannel;
        const bool note = r.outType == kNoteOn || r.outType == kNoteOff;
        if (note && pad) {
            const bool button = r.outFirst == kApcBtnShift || r.outFirst == kApcBtnStopAll || r.outFirst == kApcBtnPlay || r.outFirst == kApcLiveLedNote
                || r.outFirst == kApcBtnDubFx || r.outFirst == kApcBtnGuitarFx || r.outFirst == kApcBtnLofiFx;
            expect(r.outFirst < kApcRows * kApcCols || button, "a pad row lands on a note the MIDI loop handles", r.outFirst);
        }
        if (r.outType == kControlChange && pad && r.outFirst != kSustainCc && r.outFirst != kApcAbsolutePitchCc && r.outFirst != kApcModWheelCc) {
            bool known = false;
            for (int k = 0; k < kFxKnobCount; k++) known = known || kFxKnobCcNumbers[k] == r.outFirst;
            expect(known, "a CC row lands on a CC the MIDI loop handles", r.outFirst);
        }
    }
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) if (!std::strcmp(argv[i], "--wrong-expectation")) g_wrongExpectation = true;
    keys(); pads(); knobs(); joystickAndPedal(); unmappedAndApc(); ids(); everyOutputIsHandled();
    if (g_wrongExpectation) expect(mpkPadApcNote(0) == 99, "negative control: pad 1 expected on the wrong note");
    std::printf("controller-profile: %d checks, %d failed, %zu rows\n", g_checked, g_failed, kMpkMiniMk3RowCount);
    return g_failed == 0 ? 0 : 1;
}

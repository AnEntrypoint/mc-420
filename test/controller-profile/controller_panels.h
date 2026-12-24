#ifndef ALOOP_CONTROLLER_PANELS_H
#define ALOOP_CONTROLLER_PANELS_H

#include "controller_registry.h"
#include "keyboard_map.h"
#include "played_dials.h"

#include <functional>
#include <string>
#include <vector>

namespace aloop {

enum class Shape : uint8_t { Pad, Button, Knob, Fader, Keys, Strip };

struct Control {
    float x, y, w, h;
    Shape shape;
    int port;
    uint8_t type;
    uint8_t ch;
    uint8_t d1;
    std::string text;
};

struct View {
    std::string title;
    int page;
    std::vector<Control> controls;
};

struct Panel {
    std::vector<View> views;
    std::string notes;
};

class PanelBuilder {
public:
    explicit PanelBuilder(int port = 0) : port_(port) {}
    PanelBuilder& port(int p) { port_ = p; return *this; }
    PanelBuilder& grid(float x, float y, int rows, int cols, uint8_t type, uint8_t ch, const std::function<int(int, int)>& at, Shape s = Shape::Pad) {
        for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
            const int d = at(r, c);
            if (d >= 0) add(x + c, y + r, 1, 1, s, type, ch, (uint8_t)d);
        }
        return *this;
    }
    PanelBuilder& row(float x, float y, int n, uint8_t type, uint8_t ch, const std::function<int(int)>& at, Shape s = Shape::Button, float step = 1) {
        for (int i = 0; i < n; i++) { const int d = at(i); if (d >= 0) add(x + i * step, y, step > 0.9f ? 1 : step, 1, s, type, ch, (uint8_t)d); }
        return *this;
    }
    PanelBuilder& col(float x, float y, int n, uint8_t type, uint8_t ch, const std::function<int(int)>& at, Shape s = Shape::Button) {
        for (int i = 0; i < n; i++) { const int d = at(i); if (d >= 0) add(x, y + i, 1, 1, s, type, ch, (uint8_t)d); }
        return *this;
    }
    PanelBuilder& one(float x, float y, uint8_t type, uint8_t ch, uint8_t d1, Shape s = Shape::Button, float w = 1, float h = 1) {
        add(x, y, w, h, s, type, ch, d1);
        return *this;
    }
    PanelBuilder& keys(float x, float y, float w, uint8_t ch, const char* text) {
        Control c{ x, y, w, 2, Shape::Keys, port_, kNoteOn, ch, 60, text };
        v_.push_back(c);
        return *this;
    }
    PanelBuilder& strip(float x, float y, float w, float h, uint8_t type, uint8_t ch, uint8_t d1, const char* text) {
        Control c{ x, y, w, h, Shape::Strip, port_, type, ch, d1, text };
        v_.push_back(c);
        return *this;
    }
    std::vector<Control> take() { std::vector<Control> out; out.swap(v_); return out; }
private:
    int port_;
    std::vector<Control> v_;
    void add(float x, float y, float w, float h, Shape s, uint8_t type, uint8_t ch, uint8_t d1) {
        v_.push_back(Control{ x, y, w, h, s, port_, type, ch, d1, "" });
    }
};

inline int noteRowsBottomOrigin(int topRow, int c, int rows, int base, int stride) { return base + (rows - 1 - topRow) * stride + c; }

inline Panel apcKey25Panel(bool mk2) {
    PanelBuilder b(mk2 ? 1 : 0);
    b.grid(0, 0, 2, 4, kControlChange, 0, [](int r, int c) { return 48 + r * 4 + c; }, Shape::Knob);
    b.one(0, 3, kNoteOn, 0, 91).one(1, 3, kNoteOn, 0, 93).one(3, 4, kNoteOn, 0, 98);
    b.grid(5, 0, 5, 8, kNoteOn, 0, [](int r, int c) { return noteRowsBottomOrigin(r, c, 5, 0, 8); });
    b.row(5, 5, 8, kNoteOn, 0, [](int i) { return 64 + i; });
    b.col(13, 0, 5, kNoteOn, 0, [](int i) { return 82 + i; });
    b.one(13, 5, kNoteOn, 0, 81);
    b.port(0).keys(0, 7, 14, mk2 ? 0 : 1, "25 keys: keybed + sustain jack");
    return Panel{ { View{ "", 0, b.take() } }, mk2 ? "Knobs are endless and accumulate from the centre on first turn. Keys and sustain arrive on port 0; pads, buttons and LEDs on port 1." : "The reference surface: every other controller is translated to these messages." };
}

inline Panel apcMiniPanel(bool mk2) {
    PanelBuilder b;
    b.grid(0, 0, 8, 8, kNoteOn, 0, [](int r, int c) { return noteRowsBottomOrigin(r, c, 8, 0, 8); });
    b.row(0, 8, 8, kNoteOn, 0, [mk2](int i) { return (mk2 ? 100 : 64) + i; });
    b.col(8, 0, 8, kNoteOn, 0, [mk2](int i) { return (mk2 ? 112 : 82) + i; });
    b.one(8, 8, kNoteOn, 0, mk2 ? 122 : 98);
    b.row(0, 9.2f, 9, kControlChange, 0, [](int i) { return 48 + i; }, Shape::Fader);
    return Panel{ { View{ "", 0, b.take() } }, mk2 ? "RGB pads; track buttons red, scene buttons green." : "Bi-colour pads (green, red, yellow); blink is drawn in software." };
}

inline Panel apc40Panel() {
    PanelBuilder b;
    b.grid(0, 0, 5, 8, kNoteOn, 0, [](int r, int c) { return noteRowsBottomOrigin(r, c, 5, 0, 8); });
    b.col(8, 0, 5, kNoteOn, 0, [](int i) { return 82 + i; });
    b.one(8, 5, kNoteOn, 0, 0x51);
    const uint8_t strip[6] = { 0x34, 0x33, 0x42, 0x32, 0x31, 0x30 };
    for (int r = 0; r < 6; r++) for (int t = 0; t < 8; t++) b.one((float)t, 5.0f + r, kNoteOn, (uint8_t)t, strip[r]);
    for (int t = 0; t < 8; t++) b.one((float)t, 11, kControlChange, (uint8_t)t, 7, Shape::Fader);
    b.one(8, 11, kControlChange, 0, 14, Shape::Fader);
    b.grid(10, 0, 2, 4, kControlChange, 0, [](int r, int c) { return 48 + r * 4 + c; }, Shape::Knob);
    b.one(10, 2, kNoteOn, 0, 0x57).one(11, 2, kNoteOn, 0, 0x58).one(12, 2, kNoteOn, 0, 0x59);
    b.one(10, 3, kNoteOn, 0, 0x5B).one(11, 3, kNoteOn, 0, 0x5D).one(12, 3, kNoteOn, 0, 0x66);
    b.one(10, 4, kNoteOn, 0, 0x64).one(11, 4, kNoteOn, 0, 0x65).one(12, 4, kNoteOn, 0, 0x62);
    b.one(10, 5, kNoteOn, 0, 0x61).one(11, 5, kNoteOn, 0, 0x60);
    b.grid(10, 7, 2, 4, kControlChange, 0, [](int r, int c) { return 16 + r * 4 + c; }, Shape::Knob);
    b.one(10, 11, kControlChange, 0, 15, Shape::Fader, 2, 1);
    return Panel{ { View{ "", 0, b.take() } }, "Starts in Ableton Live mode (sent at open) so the host owns the LEDs. The grid, scene buttons, track select row and track knobs are the APC Key 25 exactly. The clip stop row is the perform row of the 8x8 grids. Record arm, solo, activator and A/B are four keyboard rows in fourths from middle C, with bank left/right as octave. Faders are FX slots 1-8, the master fader is LP slope and the crossfader is absolute pitch. Device knobs, tempo and cue are left free." };
}

inline Panel mpkMiniMk3Panel() {
    View views[2];
    for (int bank = 0; bank < 2; bank++) {
        PanelBuilder b;
        b.strip(0, 0, 1.5f, 2, kPitchBend, 0, 0, "joystick");
        b.grid(2, 0, 2, 4, kNoteOn, 9, [bank](int r, int c) { return mpkPadNote(bank * 8 + (r == 0 ? 4 + c : c)); });
        b.grid(7, 0, 2, 4, kControlChange, 0, [](int r, int c) { return 70 + r * 4 + c; }, Shape::Knob);
        b.keys(0, 3, 11, 0, "25 keys");
        views[bank] = View{ bank ? "Pad bank B" : "Pad bank A", 0, b.take() };
    }
    return Panel{ { views[0], views[1] }, "No host LED control. Pad notes are 36-43 (bank A) and 44-51 (bank B) on channel 10, pads 1-4 the bottom row; this is the best-supported reading but is not yet captured from a real unit." };
}

inline Panel smk37Panel() {
    const char* titles[kSmk37Pages] = { "Fader 4 at the bottom: drums", "Fader 4 a quarter up: loopers 1-16", "Fader 4 in the middle: perform",
                                        "Fader 4 three quarters up: arrange", "Fader 4 at the top: sound" };
    std::vector<View> views;
    for (int page = 1; page <= kSmk37Pages; page++) {
        PanelBuilder b;
        b.strip(0, 0, 1, 2, kPitchBend, 0, 0, "pitch").strip(1, 0, 1, 2, kControlChange, 0, 1, "mod");
        b.grid(2.5f, 0, 1, 8, kControlChange, (uint8_t)kSmk37KnobsChannel, [](int, int c) { return kSmk37KnobFirstCc + c; }, Shape::Knob);
        b.grid(2.5f, 1.2f, 2, 8, kNoteOn, (uint8_t)kSmk37PadsChannel, [](int r, int c) { return kSmk37PadNotes[r == 0 ? 8 + c : c]; });
        b.row(11, 0, 4, kControlChange, 0, [](int i) { return kSustainCc + i; }, Shape::Fader);
        b.keys(0, 3.6f, 15, 0, "37 keys + sustain pedal");
        views.push_back(View{ titles[page - 1], page, b.take() });
    }
    return Panel{ views, "SMK-37 PRO and ELITE, over USB and Bluetooth, on the factory preset. The position of fader 4 is the page of the pads, so the keyboard itself shows it; move it once after switching on. Player's card: docs/SMK-37-OTHER-FIRMWARES.md." };
}

inline Panel smk420Panel() {
    PanelBuilder b;
    b.strip(0, 0, 1, 2, kPitchBend, (uint8_t)kLinkedKeysChannel, 0, "pitch").strip(1, 0, 1, 2, kControlChange, (uint8_t)kLinkedKeysChannel, 1, "mod");
    b.grid(2.5f, 1.2f, 2, 8, kNoteOn, (uint8_t)kLinkedPadsChannel, [](int r, int c) { return kLinkedLoopFirstNote + (r == 0 ? 8 + c : c); });
    b.keys(0, 3.6f, 15, (uint8_t)kLinkedKeysChannel, "37 keys + sustain pedal");
    std::vector<Control> all = b.take();
    for (int k = 0; k < kPlayedDials; k++) all.push_back(Control{ 2.5f + (float)k, 0, 1, 1, Shape::Knob, 0, kControlChange, kRawFunctionsChannel, (uint8_t)(kMapDialFirstCc + k), playedDialName(k) });
    const char* faders[kMapFaders] = { "SYNTH", "LOOPS", "DRUMS", "LENGTH" };
    for (int f = 0; f < kMapFaders; f++) all.push_back(Control{ 11 + (float)f, 0, 1, 1, Shape::Fader, 0, kControlChange, kRawFunctionsChannel, (uint8_t)(kMapFaderFirstCc + f), faders[f] });
    return Panel{ { View{ "", 0, all } }, "SMK-37 PRO and ELITE on our own firmware, linked to the MC-420. A held button lends the knobs, faders and lowest keys its own controls. Player's card: docs/SMK-37.md." };
}

inline Panel smk37OpenPanel() {
    struct PadLayer { const char* title; uint8_t channel; uint8_t firstNote; };
    const PadLayer layers[] = {
        { "Pads on track 8, as after switching on: loopers 1-16", (uint8_t)kSmk37OpenPadChannels[kSmk37OpenLoopers], kSmk37OpenFirstPadNote },
        { "Pads on track 7: perform", (uint8_t)kSmk37OpenPadChannels[kSmk37OpenPerform], kSmk37OpenFirstPadNote },
        { "Pads on track 6: arrange", (uint8_t)kSmk37OpenPadChannels[kSmk37OpenArrange], kSmk37OpenFirstPadNote },
        { "Pads on track 6, 7 or 8 with OCT + twice: sound", (uint8_t)kSmk37OpenPadChannels[kSmk37OpenLoopers], kSmk37OpenFirstSoundPadNote },
    };
    std::vector<View> views;
    for (const PadLayer& layer : layers) {
        PanelBuilder b;
        b.strip(0, 0, 1, 2, kPitchBend, (uint8_t)kSmk37OpenKeysChannel, 0, "pitch").strip(1, 0, 1, 2, kControlChange, (uint8_t)kSmk37OpenKeysChannel, 1, "mod");
        b.grid(2.5f, 0, 2, 8, kNoteOn, layer.channel, [&layer](int r, int c) { return layer.firstNote + (r == 0 ? 8 + c : c); });
        for (int k = 0; k < kSmk37OpenFaderCount; k++) b.one(11 + (float)k, 0, kControlChange, (uint8_t)kSmk37OpenFaderChannels[k], kSmk37OpenTrackVolumeCc, Shape::Fader);
        b.keys(0, 2.6f, 15, (uint8_t)kSmk37OpenKeysChannel, "37 keys + sustain pedal, KEY on track 5");
        views.push_back(View{ layer.title, 0, b.take() });
    }
    return Panel{ views, "SMK-37 PRO and ELITE on M-VAVE's open firmware (SMK37 OPEN), over USB and Bluetooth. Tracks 1 to 4 stay the keyboard's own instrument. SHIFT + pad 5 gives the keys to the MC-420, SHIFT + pad 1 takes them back; FADER BANK does the same for the faders. Its knobs and buttons send no MIDI. Player's card: docs/SMK-37-OTHER-FIRMWARES.md." };
}

inline Panel smkSynthPanel() {
    const char* titles[] = { "Pads: loopers 1-16", "REPEAT held: perform", "SEQ held: arrange", "FX held: sound" };
    const uint8_t buttons[] = { kSmkSynthRepeat, kSmkSynthSeq, kSmkSynthFx, kSmkSynthChord, kSmkSynthArp, kSmkSynthScale, kSmkSynthRec, kSmkSynthPlay, kSmkSynthLeft, kSmkSynthRight };
    const char* printed[] = { "REPEAT", "SEQ", "FX", "CHORD", "ARP", "SCALE", "REC", "PLAY", "<", ">" };
    std::vector<View> views;
    for (int page = kSmkSynthLoopers; page < kSmkSynthPageEnd; page++) {
        PanelBuilder b;
        b.strip(0, 0, 1, 2, kPitchBend, 0, 0, "pitch").strip(1, 0, 1, 2, kControlChange, 0, 1, "mod");
        b.grid(2.5f, 0, 1, 8, kControlChange, 0, [](int, int c) { return kSmkSynthKnobFirstCc + c; }, Shape::Knob);
        b.grid(2.5f, 1.2f, 2, 8, kNoteOn, (uint8_t)kSmkSynthPadsChannel, [](int r, int c) { return kSmkSynthFirstPadNote + (r == 0 ? 8 + c : c); });
        b.row(11, 0, 4, kControlChange, 0, [](int i) { return kSmkSynthFader1Cc + i; }, Shape::Fader);
        std::vector<Control> front = b.take();
        for (int i = 0; i < (int)(sizeof buttons / sizeof buttons[0]); i++)
            front.push_back(Control{ 2.5f + (float)i, 3.4f, 1, 1, Shape::Button, 0, kControlChange, 0, buttons[i], printed[i] });
        front.push_back(Control{ 0, 4.6f, 15, 2, Shape::Keys, 0, kNoteOn, 0, 60, "37 keys + sustain pedal" });
        views.push_back(View{ titles[page - 1], page, front });
    }
    return Panel{ views, "SMK-37 PRO and ELITE on the SMKSYNTH firmware, in its MIDI MODE with a factory MAP, over Bluetooth and USB. Outside MIDI MODE it is a synthesizer of its own. Player's card: docs/SMK-37-OTHER-FIRMWARES.md." };
}

inline Panel smkDeePanel() {
    const char* titles[] = { "Fader 4 down: bank B is perform", "Fader 4 in the middle: bank B is arrange", "Fader 4 up: bank B is sound" };
    std::vector<View> views;
    for (int page = kSmkDeePerform; page < kSmkDeePageEnd; page++) {
        PanelBuilder b;
        b.strip(0, 0, 1, 2, kPitchBend, 0, 0, "pitch").strip(1, 0, 1, 2, kControlChange, 0, 1, "mod");
        b.grid(2.5f, 0, 1, 8, kControlChange, 0, [](int, int c) { return kSmkDeeKnobFirstCc + c; }, Shape::Knob);
        for (int bank = 0; bank < 2; bank++)
            b.grid(2.5f, 1.2f + 2.3f * (float)bank, 2, 8, kNoteOn, (uint8_t)kSmkDeePadsChannel, [bank](int r, int c) { return (bank ? kSmkDeeBankBPadNote : kSmkDeeBankAPadNote) + 8 * r + c; });
        b.one(11, 0, kControlChange, 0, kSmkDeeFaderFirstCc + kSmkDeeSlopeFader, Shape::Fader).one(12, 0, kControlChange, 0, kSmkDeeFaderFirstCc + kSmkDeeAllLoopsFader, Shape::Fader).one(13, 0, kControlChange, 0, kSmkDeeFaderFirstCc + kSmkDeeTouchedLoopFader, Shape::Fader).one(14, 0, kControlChange, 0, kSmkDeeFaderFirstCc + kSmkDeePageFader, Shape::Fader);
        b.keys(0, 5.8f, 15, 0, "37 keys");
        views.push_back(View{ titles[page - 1], page, b.take() });
    }
    return Panel{ views, "SMK-37 PRO and ELITE on the SMK-dee firmware, in its MIDI controller mode (hold PATCH + PARA). The upper pads here are its pad bank A, the lower ones bank B: KNOB BANK and FADER BANK pressed together change over. Knob and fader banks do the same in A and B. Player's card: docs/SMK-37-OTHER-FIRMWARES.md." };
}

inline Panel keyboardPanel(const char* keysText, bool knobs, uint8_t knobFirst, int knobCount) {
    PanelBuilder b;
    b.strip(0, 0, 1, 2, kPitchBend, 0, 0, "pitch");
    if (knobs) b.row(2, 0, knobCount, kControlChange, 0, [knobFirst](int i) { return knobFirst + i; }, Shape::Knob);
    b.keys(0, 2.5f, 12, 0, keysText);
    return Panel{ { View{ "", 0, b.take() } }, "A keyboard companion: open it beside a grid or pad controller." };
}

inline Panel mpd218Panel() {
    std::vector<View> views;
    const char* names[3] = { "Pad bank A", "Pad bank B", "Pad bank C" };
    for (int bank = 0; bank < 3; bank++) {
        PanelBuilder b;
        b.grid(0, 0, 4, 4, kNoteOn, 9, [bank](int r, int c) { return 36 + bank * 16 + (3 - r) * 4 + c; });
        const uint8_t knobsA[6] = { 3, 9, 12, 13, 14, 15 };
        for (int k = 0; k < 6; k++) b.one(5 + (k % 2), (float)(k / 2), kControlChange, 0, bank == 0 ? knobsA[k] : (uint8_t)(16 + (bank - 1) * 6 + k), Shape::Knob);
        views.push_back(View{ names[bank], 0, b.take() });
    }
    return Panel{ views, "Use the device's PAD BANK button to switch banks; knob banks follow the same button. No LED input." };
}

inline Panel lpd8Panel(bool mk2) {
    std::vector<View> views;
    for (int mode = 0; mode < (mk2 ? 2 : 1); mode++) {
        PanelBuilder b;
        if (mode == 0) b.grid(0, 0, 2, 4, kNoteOn, mk2 ? 9 : 0, [](int r, int c) { return 36 + (r == 0 ? 4 : 0) + c; });
        else b.grid(0, 0, 2, 4, kControlChange, 9, [](int r, int c) { return 12 + (r == 0 ? 4 : 0) + c; });
        b.grid(5, 0, 2, 4, kControlChange, 0, [mk2](int r, int c) { return (mk2 ? 70 : 1) + r * 4 + c; }, Shape::Knob);
        views.push_back(View{ mode ? "CC pad mode" : (mk2 ? "NOTE pad mode" : ""), 0, b.take() });
    }
    return Panel{ views, mk2 ? "Switch the pads between NOTE and CC mode on the device to reach the functions." : "Program 1." };
}

inline Panel launchpadPanel(int kind) {
    PanelBuilder b;
    if (kind == 0) {
        b.row(0, 0, 8, kControlChange, 0, [](int i) { return 104 + i; });
        b.grid(0, 1, 8, 8, kNoteOn, 0, [](int r, int c) { return r * 16 + c; });
        b.col(8, 1, 8, kNoteOn, 0, [](int i) { return 8 + i * 16; });
    } else {
        const bool proStyle = kind >= 3;
        b.row(proStyle ? 1 : 0, 0, 8, kControlChange, 0, [kind](int i) { return (kind == 1 ? 104 : 91) + i; });
        if (kind == 4) b.one(0, 0, kControlChange, 0, 90);
        const float gx = proStyle ? 1 : 0;
        b.grid(gx, 1, 8, 8, kNoteOn, 0, [](int r, int c) { return 11 + (7 - r) * 10 + c; });
        b.col(gx + 8, 1, 8, kind == 1 ? kNoteOn : kControlChange, 0, [](int i) { return 89 - i * 10; });
        if (proStyle) b.col(0, 1, 8, kControlChange, 0, [](int i) { return 80 - i * 10; });
    }
    const char* note = kind == 0 ? "Bi-colour pads; blink is drawn in software. Reset (B0 00 00) is sent at open."
        : kind == 1 ? "Session layout is selected at open."
        : "Programmer mode is entered at open and left at close.";
    return Panel{ { View{ "", 0, b.take() } }, note };
}

inline Panel launchkeyPanel(bool mini, bool faders) {
    std::vector<View> views;
    for (int page = 1; page <= 2; page++) {
        PanelBuilder b(1);
        b.row(0, 0, 8, kControlChange, 15, [](int i) { return 21 + i; }, Shape::Knob);
        b.grid(0, 1.2f, 2, 8, kNoteOn, 0, [](int r, int c) { return (r == 0 ? 96 : 112) + c; });
        b.one(8.2f, 1.2f, kControlChange, 0, 104).one(8.2f, 2.2f, kControlChange, 0, 105);
        b.one(9.4f, 0, kControlChange, 0, 108);
        b.one(9.4f, 1.2f, kControlChange, 15, 115).one(9.4f, 2.2f, kControlChange, 15, 117);
        if (!mini) {
            b.one(10.6f, 1.2f, kControlChange, 15, 116).one(10.6f, 2.2f, kControlChange, 15, 75);
            b.one(10.6f, 0, kControlChange, 15, 103).one(11.6f, 0, kControlChange, 15, 102);
        }
        if (faders) b.row(0, 3.5f, 9, kControlChange, 15, [](int i) { return 53 + i; }, Shape::Fader);
        b.port(0).keys(0, faders ? 5 : 3.5f, 12, 0, mini ? "25 mini keys + pitch/mod strips" : "keys + pitch/mod wheels");
        views.push_back(View{ page == 1 ? "Page 1: loopers" : "Page 2: loopers 17-20 + functions (press > to flip)", page, b.take() });
    }
    return Panel{ views, "DAW mode is entered at open on port 1 so the host owns the pads and LEDs; the keys stay on port 0." };
}

inline Panel launchkeyMk4Panel(bool mini) {
    std::vector<View> views;
    for (int page = 1; page <= 2; page++) {
        PanelBuilder b(1);
        b.one(0, 0, kControlChange, 0, 63);
        b.row(1.2f, 0, 8, kControlChange, 15, [](int i) { return 21 + i; }, Shape::Knob);
        b.one(0, 1.2f, kControlChange, 0, 106).one(0, 2.2f, kControlChange, 0, 107);
        b.grid(1.2f, 1.2f, 2, 8, kNoteOn, 0, [](int r, int c) { return (r == 0 ? 96 : 112) + c; });
        b.one(9.4f, 1.2f, kControlChange, 0, 104).one(9.4f, 2.2f, kControlChange, 0, 105);
        b.one(10.6f, 1.2f, kControlChange, 0, 103).one(11.6f, 1.2f, kControlChange, 0, 102);
        b.one(10.6f, 2.2f, kControlChange, 0, 115).one(11.6f, 2.2f, kControlChange, 0, 117);
        if (!mini) {
            b.one(12.6f, 2.2f, kControlChange, 0, 116).one(13.6f, 2.2f, kControlChange, 0, 118);
            b.one(12.6f, 1.2f, kControlChange, 0, 75);
            b.row(1.2f, 3.5f, 9, kControlChange, 15, [](int i) { return 5 + i; }, Shape::Fader);
        }
        b.port(0).keys(0, mini ? 3.5f : 5, 14, 0, mini ? "25/37 mini keys + strips" : "keys + wheels");
        views.push_back(View{ page == 1 ? "Page 1: loopers" : "Page 2: loopers 17-20 + functions (> toggles, up/down pick)", page, b.take() });
    }
    return Panel{ views, "DAW mode is entered at open on port 1; encoders stay absolute (relative mode is never requested). Play is left unmapped so it cannot clear the looper." };
}

inline Panel launchkeyMk2Panel(bool mini) {
    std::vector<View> views;
    const uint8_t ch = mini ? 0 : 15;
    for (int page = 1; page <= 2; page++) {
        PanelBuilder b(1);
        b.row(0, 0, 8, kControlChange, ch, [](int i) { return 21 + i; }, Shape::Knob);
        b.grid(0, 1.2f, 2, 8, kNoteOn, ch, [](int r, int c) { return (r == 0 ? 96 : 112) + c; });
        b.one(8.2f, 1.2f, kNoteOn, ch, 104).one(8.2f, 2.2f, kNoteOn, ch, 120);
        if (mini) {
            b.one(9.4f, 0, kControlChange, 0, 104).one(10.4f, 0, kControlChange, 0, 105);
            b.one(9.4f, 1.2f, kControlChange, 0, 106).one(10.4f, 1.2f, kControlChange, 0, 107);
        } else {
            b.row(9.4f, 0, 6, kControlChange, 15, [](int i) { return 112 + i; });
            b.row(0, 3.5f, 8, kControlChange, 15, [](int i) { return 41 + i; }, Shape::Fader);
            b.one(8.2f, 3.5f, kControlChange, 15, 7, Shape::Fader);
        }
        b.port(0).keys(0, mini ? 3.5f : 5, 14, 0, "keys + wheels");
        views.push_back(View{ page == 1 ? "Page 1: loopers" : "Page 2: loopers 17-20 + functions (upper round button flips)", page, b.take() });
    }
    return Panel{ views, mini ? "InControl mode is entered at open; bi-colour pads." : "InControl mode is entered at open on port 1." };
}

inline Panel launchkeyMk2FullPanel() {
    std::vector<View> views;
    const char* titles[3] = { "Page 1: loopers 1-16", "Page 2: loopers 17-20, live, FX banks, sample/drum rec, microrepeat", "Page 3: presets, input routing, metronome/shuffle" };
    for (int page = 1; page <= 3; page++) {
        PanelBuilder b(1);
        b.row(0, 0, 8, kControlChange, 15, [](int i) { return 21 + i; }, Shape::Knob);
        b.grid(0, 1.2f, 2, 8, kNoteOn, 15, [](int r, int c) { return (r == 0 ? 96 : 112) + c; });
        b.one(8.2f, 1.2f, kNoteOn, 15, 104).one(8.2f, 2.2f, kNoteOn, 15, 120);
        b.row(9.4f, 0, 6, kControlChange, 15, [](int i) { return 112 + i; });
        b.one(9.4f, 1.2f, kControlChange, 15, 102).one(10.4f, 1.2f, kControlChange, 15, 103);
        b.row(0, 3.5f, 8, kControlChange, 15, [](int i) { return 41 + i; }, Shape::Fader);
        b.one(8.2f, 3.5f, kControlChange, 15, 7, Shape::Fader);
        b.row(0, 4.5f, 8, kControlChange, 15, [](int i) { return 51 + i; });
        b.one(8.2f, 4.5f, kControlChange, 15, 59);
        b.port(0).keys(0, 6, 14, 0, "keys + wheels");
        views.push_back(View{ titles[page - 1], page, b.take() });
    }
    return Panel{ views, "InControl mode is entered at open on port 1. The upper round button steps through the three pad pages; a pad held across a page change still releases what it pressed, so BUILD or a looper can be held while paging. Fader buttons are the APC track buttons and stay put on every page. The 25-key model has no faders or fader buttons: the fader-button functions are also on page 2 and the transport, but FX slot 7 and LP slope need the faders." };
}

inline Panel launchControl3Panel(bool xl) {
    std::vector<View> views;
    for (int page = 1; page <= 2; page++) {
        PanelBuilder b(1);
        for (int r = 0; r < (xl ? 3 : 2); r++) b.row(0, (float)r, 8, kControlChange, 15, [r](int i) { return 13 + r * 8 + i; }, Shape::Knob);
        const float by = xl ? 3 : 2;
        if (xl) b.row(0, by, 8, kControlChange, 15, [](int i) { return 5 + i; }, Shape::Fader);
        const float rowY = xl ? by + 1.2f : by + 0.2f;
        b.row(0, rowY, 8, kControlChange, 0, [](int i) { return 37 + i; });
        if (xl) b.row(0, rowY + 1, 8, kControlChange, 0, [](int i) { return 45 + i; });
        b.one(8.5f, 0, kControlChange, 0, 63);
        b.one(8.5f, 1, kControlChange, 0, 106).one(9.5f, 1, kControlChange, 0, 107);
        b.one(8.5f, 2, kControlChange, 0, 103).one(9.5f, 2, kControlChange, 0, 102);
        b.one(8.5f, rowY, kControlChange, 0, 116).one(9.5f, rowY, kControlChange, 0, 118);
        if (xl) b.one(8.5f, rowY + 1, kControlChange, 0, 65).one(9.5f, rowY + 1, kControlChange, 0, 66);
        views.push_back(View{ page == 1 ? "Page 1 (page up): loopers" : "Page 2 (page down): loopers 17-20, live, FX banks, presets, quant, automation", page, b.take() });
    }
    return Panel{ views, "DAW mode is entered at open on port 1; encoders stay absolute." };
}

inline Panel launchControlXlPanel() {
    std::vector<View> views;
    for (int page = 1; page <= 2; page++) {
        PanelBuilder b;
        b.row(0, 0, 8, kControlChange, 8, [](int i) { return 13 + i; }, Shape::Knob);
        b.row(0, 1, 8, kControlChange, 8, [](int i) { return 29 + i; }, Shape::Knob);
        b.row(0, 2, 8, kControlChange, 8, [](int i) { return 49 + i; }, Shape::Knob);
        b.row(0, 3, 8, kControlChange, 8, [](int i) { return 77 + i; }, Shape::Fader);
        b.row(0, 4.2f, 8, kNoteOn, 8, [](int i) { return (i < 4 ? 41 : 53) + i; });
        b.row(0, 5.2f, 8, kNoteOn, 8, [](int i) { return (i < 4 ? 73 : 85) + i; });
        b.one(8.5f, 0, kControlChange, 8, 104).one(9.5f, 0, kControlChange, 8, 105);
        b.one(8.5f, 1, kControlChange, 8, 106).one(9.5f, 1, kControlChange, 8, 107);
        b.col(9, 2.5f, 4, kNoteOn, 8, [](int i) { return 105 + i; });
        views.push_back(View{ page == 1 ? "Page 1 (up): loopers" : "Page 2 (down): loopers 17-20, presets, quant, automation", page, b.take() });
    }
    return Panel{ views, "Factory template 1 is selected at open. Faders are the eight FX slots; pan knobs 1-2 are absolute pitch and LP slope." };
}

inline Panel launchControlPanel() {
    PanelBuilder b;
    b.row(0, 0, 8, kControlChange, 8, [](int i) { return 21 + i; }, Shape::Knob);
    b.row(0, 1, 8, kControlChange, 8, [](int i) { return 41 + i; }, Shape::Knob);
    b.row(0, 2.2f, 8, kNoteOn, 8, [](int i) { return (i < 4 ? 9 : 21) + i; }, Shape::Pad);
    b.grid(8.5f, 0.5f, 2, 2, kControlChange, 8, [](int r, int c) { return 114 + r * 2 + c; });
    return Panel{ { View{ "", 0, b.take() } }, "Factory template 1 is selected at open." };
}

inline Panel nanoKontrol2Panel() {
    PanelBuilder b;
    b.row(0, 0, 2, kControlChange, 0, [](int i) { return 58 + i; });
    b.row(0, 1, 4, kControlChange, 0, [](int i) { const int t[4] = { 46, 60, 61, 62 }; return t[i]; });
    b.row(0, 2, 5, kControlChange, 0, [](int i) { const int t[5] = { 43, 44, 42, 41, 45 }; return t[i]; });
    for (int ch = 0; ch < 8; ch++) {
        const float x = 7.f + ch * 2;
        b.one(x + 1, 0, kControlChange, 0, (uint8_t)(16 + ch), Shape::Knob);
        b.one(x, 1, kControlChange, 0, (uint8_t)(32 + ch));
        b.one(x, 2, kControlChange, 0, (uint8_t)(48 + ch));
        b.one(x, 3, kControlChange, 0, (uint8_t)(64 + ch));
        b.one(x + 1, 1, kControlChange, 0, (uint8_t)ch, Shape::Fader, 1, 3);
    }
    return Panel{ { View{ "", 0, b.take() } }, "S/M/R buttons light from the looper only when LED Mode is External (Korg Kontrol Editor); otherwise they light while held." };
}

inline Panel nanoPad2Panel() {
    std::vector<View> views;
    const char* names[3] = { "Scene 1", "Scene 2", "Scene 3" };
    for (int scene = 0; scene < 3; scene++) {
        PanelBuilder b;
        b.grid(0, 0, 2, 8, kNoteOn, 0, [scene](int r, int c) { return 36 + scene * 16 + 2 * c + (r == 0 ? 1 : 0); });
        b.strip(8.5f, 0, 3, 2, kControlChange, 0, 1, "X-Y pad");
        views.push_back(View{ names[scene], 0, b.take() });
    }
    return Panel{ views, "Factory pad notes zig-zag: the bottom row sends the even notes, the top row the odd notes (orientation assumed). X is absolute pitch, Y is FX slot 1." };
}

inline Panel miniLabMk2Panel() {
    std::vector<View> views;
    for (int bank = 0; bank < 2; bank++) {
        PanelBuilder b;
        b.strip(0, 0, 0.8f, 2, kPitchBend, 0, 0, "pitch");
        b.one(1.5f, 0, kControlChange, 0, 7, Shape::Knob);
        b.row(2.5f, 0, 7, kControlChange, 0, [](int i) { return kMiniLabMk2TopKnobs[i]; }, Shape::Knob);
        b.one(1.5f, 1, kControlChange, 0, 114, Shape::Knob);
        b.row(2.5f, 1, 7, kControlChange, 0, [](int i) { const int t[7] = { 18, 19, 16, 17, 91, 79, 72 }; return t[i]; }, Shape::Knob);
        b.row(1.5f, 2.2f, 8, kNoteOn, 9, [bank](int i) { return 36 + bank * 8 + i; }, Shape::Pad);
        b.keys(0, 3.5f, 10, 0, "25 keys + sustain");
        views.push_back(View{ bank ? "Pads 9-16" : "Pads 1-8", 0, b.take() });
    }
    return Panel{ views, "Pad colours are set over SysEx. Knob CCs are the factory user preset; knobs 1 and 9 change with the Analog Lab memory and are not mapped." };
}

inline Panel miniLab3Panel() {
    std::vector<View> views;
    for (int bank = 0; bank < 2; bank++) {
        PanelBuilder b;
        b.row(2, 0, 8, kControlChange, 0, [](int i) { const int e[8] = { 86, 87, 89, 90, 110, 111, 116, 117 }; return e[i]; }, Shape::Knob);
        b.row(10.5f, 0, 2, kControlChange, 0, [](int i) { return 14 + i; }, Shape::Fader);
        b.one(0, 0, kControlChange, 0, 27);
        b.row(2, 1.2f, 8, kNoteOn, 9, [bank](int i) { return 36 + bank * 8 + i; }, Shape::Pad);
        b.keys(0, 2.5f, 12, 0, "25 keys + sustain");
        views.push_back(View{ bank ? "Pad bank B" : "Pad bank A", 0, b.take() });
    }
    return Panel{ views, "DAW mode is entered at open." };
}

inline Panel beatStepPanel() {
    PanelBuilder b;
    b.row(0, 0, 8, kControlChange, 0, [](int i) { const int t[8] = { 10, 74, 71, 76, 77, 93, 73, 75 }; return t[i]; }, Shape::Knob);
    b.row(0, 1, 8, kControlChange, 0, [](int i) { const int t[8] = { 114, 18, 19, 16, 17, 91, 79, 72 }; return t[i]; }, Shape::Knob);
    b.row(0, 2.2f, 8, kNoteOn, 9, [](int i) { return 44 + i; }, Shape::Pad);
    b.row(0, 3.2f, 8, kNoteOn, 9, [](int i) { return 36 + i; }, Shape::Pad);
    return Panel{ { View{ "", 0, b.take() } }, "Control mode, factory preset." };
}

inline Panel xTouchMiniPanel() {
    std::vector<View> views;
    for (int layer = 0; layer < 2; layer++) {
        PanelBuilder b;
        b.row(0, 0, 8, kControlChange, 10, [layer](int i) { return (layer ? 11 : 1) + i; }, Shape::Knob);
        b.row(0, 1, 8, kNoteOn, 10, [layer](int i) { return (layer ? 24 : 0) + i; });
        b.row(0, 2, 8, kNoteOn, 10, [layer](int i) { return (layer ? 32 : 8) + i; });
        b.row(0, 3, 8, kNoteOn, 10, [layer](int i) { return (layer ? 40 : 16) + i; });
        b.one(8.5f, 0, kControlChange, 10, layer ? 10 : 9, Shape::Fader, 1, 4);
        views.push_back(View{ layer ? "Layer B" : "Layer A", 0, b.take() });
    }
    return Panel{ views, "Standard mode and layer A are selected at open. Layer A buttons light from the looper; the second row of encoder pushes is microrepeat, speed and AUTOMATION." };
}

inline Panel pushPanel(bool push2) {
    PanelBuilder b;
    b.row(1, 0, 8, kControlChange, 0, [](int i) { return 71 + i; }, Shape::Knob);
    b.one(9, 0, kControlChange, 0, 79, Shape::Knob);
    b.row(1, 1, 8, kControlChange, 0, [](int i) { return 102 + i; });
    b.grid(1, 2, 8, 8, kNoteOn, 0, [](int r, int c) { return 36 + (7 - r) * 8 + c; });
    b.col(9, 2, 8, kControlChange, 0, [](int i) { return 43 - i; });
    b.strip(0, 2, 0.8f, 8, kPitchBend, 0, 0, "touch strip");
    b.one(10.2f, 6, kControlChange, 0, 49).one(10.2f, 7, kControlChange, 0, 29);
    b.one(10.2f, 8, kControlChange, 0, 85).one(10.2f, 9, kControlChange, 0, 86);
    b.one(11.2f, 8, kControlChange, 0, 54).one(11.2f, 9, kControlChange, 0, 55);
    return Panel{ { View{ "", 0, b.take() } }, push2 ? "Pad yellow, purple, cyan and orange palette entries are programmed at open; Live mode port." : "Push 1 button LEDs are not driven yet." };
}

inline Panel alesisVPanel() {
    PanelBuilder b;
    b.strip(0, 0, 0.8f, 2, kPitchBend, 0, 0, "pitch");
    b.row(1.5f, 0, 4, kControlChange, 0, [](int i) { return 20 + i; }, Shape::Knob);
    b.grid(6, 0, 2, 4, kNoteOn, 9, [](int r, int c) { return 36 + (r == 0 ? 4 : 0) + c; });
    b.keys(0, 2.5f, 12, 0, "keys + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "Pad notes are assumed." };
}


inline Panel keyLabEssentialMk3Panel() {
    std::vector<View> views;
    for (int bank = 0; bank < 2; bank++) {
        PanelBuilder b;
        b.strip(0, 0, 0.8f, 2, kPitchBend, 0, 0, "pitch");
        b.grid(1.2f, 0, 2, 4, kNoteOn, 9, [bank](int r, int c) { return 36 + bank * 8 + (r == 0 ? 4 : 0) + c; });
        b.row(5.6f, 0, 9, kControlChange, 0, [](int i) { return 96 + i; }, Shape::Knob);
        b.row(5.6f, 1, 9, kControlChange, 0, [](int i) { return 105 + i; }, Shape::Fader);
        b.row(1.2f, 2.2f, 8, kControlChange, 0, [](int i) { return 20 + i; });
        b.row(9.4f, 2.2f, 4, kControlChange, 0, [](int i) { return 44 + i; });
        b.keys(0, 3.5f, 14, 0, "49/61/88 keys + sustain");
        views.push_back(View{ bank ? "Pad bank B" : "Pad bank A", 0, b.take() });
    }
    return Panel{ views, "DAW mode is entered at open. Play is left unmapped." };
}

inline Panel keyLabMk2Panel(bool essential) {
    PanelBuilder b(1);
    if (essential) b.grid(0, 0, 2, 4, kNoteOn, 9, [](int r, int c) { return 36 + (r == 0 ? 4 : 0) + c; });
    else b.grid(0, 0, 2, 8, kNoteOn, 9, [](int r, int c) { return (r == 0 ? (c < 4 ? 40 : 44) : (c < 4 ? 36 : 40)) + c; });
    const float x = essential ? 5 : 9;
    b.row(x, 0, 8, kControlChange, 0, [](int i) { return 16 + i; }, Shape::Knob);
    for (int i = 0; i < 9; i++) b.one(x + i, 1, kPitchBend, (uint8_t)i, 0, Shape::Fader);
    if (!essential) {
        b.row(x, 2, 8, kNoteOn, 0, [](int i) { return 16 + i; });
        b.row(x, 3, 8, kNoteOn, 0, [](int i) { return 24 + i; });
    }
    b.row(0, 2.2f, 6, kNoteOn, 0, [](int i) { const int t[6] = { 91, 92, 93, 94, 95, 86 }; return t[i]; });
    b.port(0).keys(0, 4.5f, 16, 0, "keys + wheels + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "DAW mode (Mackie-style) is selected at open: faders send pitch bend per channel and encoders are relative." };
}

inline Panel rolandAProPanel() {
    PanelBuilder b;
    b.row(0, 0, 8, kControlChange, 0, [](int i) { const int t[8] = { 74, 71, 65, 2, 5, 76, 77, 78 }; return t[i]; }, Shape::Knob);
    b.row(0, 1, 8, kControlChange, 0, [](int i) { const int t[8] = { 73, 75, 72, 91, 92, 93, 94, 95 }; return t[i]; }, Shape::Fader);
    b.one(8, 1, kControlChange, 0, 7, Shape::Fader);
    b.row(9.2f, 0, 2, kControlChange, 0, [](int i) { return 80 + i; });
    b.row(9.2f, 1, 4, kControlChange, 0, [](int i) { const int t[4] = { 22, 23, 25, 28 }; return t[i]; });
    b.keys(0, 2.5f, 14, 0, "keys + bender + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "Pads share the key channel and are not mapped." };
}

inline Panel alesisViPanel() {
    PanelBuilder b;
    b.row(0, 0, 12, kControlChange, 0, [](int i) { return 20 + i; }, Shape::Knob);
    b.grid(0, 1.2f, 2, 8, kNoteOn, 9, [](int r, int c) { return 36 + (r == 0 ? 8 : 0) + c; });
    b.row(8.5f, 1.2f, 3, kControlChange, 0, [](int i) { const int t[3] = { 116, 117, 115 }; return t[i]; });
    b.row(8.5f, 2.2f, 3, kControlChange, 0, [](int i) { const int t[3] = { 118, 119, 114 }; return t[i]; });
    b.keys(0, 3.5f, 14, 0, "keys + wheels + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "Pad notes and orientation are assumed." };
}


inline Panel firePanel() {
    PanelBuilder b;
    b.row(0, 0, 4, kControlChange, 0, [](int i) { return 0x10 + i; }, Shape::Knob);
    b.one(4.5f, 0, kControlChange, 0, 0x76, Shape::Knob);
    b.row(6, 0, 3, kNoteOn, 0, [](int i) { return 0x1F + i; });
    b.row(10, 0, 2, kNoteOn, 0, [](int i) { return 0x22 + i; });
    b.col(0, 1.2f, 4, kNoteOn, 0, [](int i) { return 0x24 + i; });
    b.grid(1.2f, 1.2f, 4, 16, kNoteOn, 0, [](int r, int c) { return 54 + r * 16 + c; });
    b.row(1.2f, 5.4f, 10, kNoteOn, 0, [](int i) { return 0x2C + i; });
    return Panel{ { View{ "", 0, b.take() } }, "Pads light over Akai's RGB SysEx; buttons light with CC values. The left half is APC grid rows 1-4, the right half is row 5, the perform row and two rows of keys. Play is left unmapped." };
}

inline Panel apc64Panel() {
    PanelBuilder b;
    std::vector<Control> strips;
    for (int i = 0; i < 8; i++) strips.push_back(Control{ (float)i, 0, 1, 1, Shape::Fader, 0, kPitchBend, (uint8_t)i, 0, "" });
    b.grid(0, 1.2f, 8, 8, kNoteOn, 0, [](int r, int c) { return noteRowsBottomOrigin(r, c, 8, 0, 8); });
    b.col(8, 1.2f, 8, kNoteOn, 0, [](int i) { return 112 + i; });
    b.row(0, 9.2f, 8, kNoteOn, 0, [](int i) { return 64 + i; });
    b.one(8, 9.2f, kNoteOn, 0, 120);
    b.row(9.4f, 1.2f, 2, kNoteOn, 0, [](int i) { return 92 + i; });
    b.row(9.4f, 2.2f, 2, kNoteOn, 0, [](int i) { return 94 + i; });
    b.row(9.4f, 3.2f, 2, kNoteOn, 0, [](int i) { return 96 + i; });
    b.row(9.4f, 4.2f, 2, kNoteOn, 0, [](int i) { const int t[2] = { 73, 75 }; return t[i]; });
    b.one(9.4f, 5.2f, kControlChange, 0, 90, Shape::Knob);
    std::vector<Control> rest = b.take();
    strips.insert(strips.end(), rest.begin(), rest.end());
    return Panel{ { View{ "", 0, strips } }, "Touch strips are the eight FX slots. Play is left unmapped." };
}

inline Panel mpkLivePanel(int pads, int knobs, int faders, int switches, bool keysToo) {
    PanelBuilder b;
    const int rows = pads / 4;
    const uint8_t white[16] = { 60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79, 81, 83, 84, 86 };
    b.grid(0, 0, rows, 4, kNoteOn, 1, [rows, &white](int r, int c) { return white[(rows - 1 - r) * 4 + c]; });
    b.row(4.5f, 0, knobs, kControlChange, 0, [](int i) { return 22 + i; }, Shape::Knob);
    if (faders) b.row(4.5f, 1, faders, kControlChange, 0, [](int i) { return 12 + i; }, Shape::Fader);
    if (switches) b.row(4.5f, 2, switches, kControlChange, 0, [](int i) { return 32 + i; });
    b.row(4.5f, 3, 6, kControlChange, 0, [](int i) { return 114 + i; });
    if (keysToo) b.keys(0, (float)std::max(rows, 4) + 0.5f, 14, 0, "keys + wheels + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "Mapped from Ableton's Live preset for this controller, not factory preset 1: select that preset on the device. Play is left unmapped." };
}

inline Panel oxygenProPanel(bool mini) {
    PanelBuilder b(2);
    if (mini) b.grid(0, 0, 2, 4, kNoteOn, 0, [](int r, int c) { return (r == 0 ? 40 : 48) + c; });
    else b.grid(0, 0, 2, 8, kNoteOn, 0, [](int r, int c) { return (r == 0 ? 40 : 36) + (c < 4 ? c : c + 4); });
    const float x = mini ? 4.5f : 8.5f;
    b.row(x, 0, 8, kControlChange, 0, [](int i) { return 22 + i; }, Shape::Knob);
    if (!mini) {
        b.row(x, 1, 8, kControlChange, 0, [](int i) { return 12 + i; }, Shape::Fader);
        b.one(x + 8, 1, kControlChange, 0, 41, Shape::Fader);
        b.row(x, 2, 8, kControlChange, 0, [](int i) { return 32 + i; });
    }
    b.one(0, 2.2f, kControlChange, 12, 105);
    b.row(1, 2.2f, 6, kControlChange, 0, [](int i) { return 114 + i; });
    b.row(1, 3.2f, 2, kControlChange, 0, [](int i) { return 107 + i; });
    b.one(3.2f, 3.2f, kControlChange, 0, 103, Shape::Knob);
    b.port(0).keys(0, 4.5f, 16, 0, "keys + wheels + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "DAW mode and software LED control are selected at open on port 3. Fader buttons are toggles on the device, so each press fires once." };
}

inline Panel codePanel() {
    PanelBuilder b(2);
    b.row(0, 0, 8, kControlChange, 0, [](int i) { return 16 + i; }, Shape::Knob);
    for (int i = 0; i < 9; i++) b.one((float)i, 1, kPitchBend, (uint8_t)i, 0, Shape::Fader);
    for (int r = 0; r < 4; r++) b.row(0, 2.f + r, 8, kNoteOn, 0, [r](int i) { return r * 8 + i; });
    b.row(9, 2, 5, kNoteOn, 0, [](int i) { return 91 + i; });
    b.port(0).keys(0, 6.5f, 14, 0, "keys + wheels + sustain");
    return Panel{ { View{ "", 0, b.take() } }, "Select Mackie mode on the device. Arm and mute rows are loopers 1-16, solo is loopers 17-20 and the FX banks, select is SHIFT, sustain, clear and microrepeat." };
}

inline Panel panelFor(const std::string& device) {
    if (device == "APC Key 25") return apcKey25Panel(false);
    if (device == "APC Key 25 mk2") return apcKey25Panel(true);
    if (device == "APC mini") return apcMiniPanel(false);
    if (device == "APC mini mk2") return apcMiniPanel(true);
    if (device == "APC40 mkII") return apc40Panel();
    if (device == "MPK Mini mk3") return mpkMiniMk3Panel();
    if (device == "MPK Mini Play mk3") return keyboardPanel("25 keys + sustain", true, 70, 8);
    if (device == "MPK Mini mk2") return keyboardPanel("25 keys + sustain", true, 1, 8);
    if (device == "MPD218") return mpd218Panel();
    if (device == "M-VAVE SMK-37 PRO") return smk37Panel();
    if (device == "SMK-420") return smk420Panel();
    if (device == "M-VAVE SMK37 OPEN") return smk37OpenPanel();
    if (device == "M-VAVE SMK-37 SMKSYNTH") return smkSynthPanel();
    if (device == "M-VAVE SMK-37 SMK-dee") return smkDeePanel();
    if (device == "LPD8") return lpd8Panel(false);
    if (device == "LPD8 mk2") return lpd8Panel(true);
    if (device == "Launchpad") return launchpadPanel(0);
    if (device == "Launchpad MK2") return launchpadPanel(1);
    if (device == "Launchpad X" || device == "Launchpad Mini MK3") return launchpadPanel(2);
    if (device == "Launchpad Pro") return launchpadPanel(3);
    if (device == "Launchpad Pro MK3") return launchpadPanel(4);
    if (device == "Launchkey Mini MK3") return launchkeyPanel(true, false);
    if (device == "Launchkey MK3") return launchkeyPanel(false, true);
    if (device == "Launchkey Mini MK4") return launchkeyMk4Panel(true);
    if (device == "Launchkey MK4") return launchkeyMk4Panel(false);
    if (device == "Launchkey MK2") return launchkeyMk2FullPanel();
    if (device == "Launchkey Mini mk1/mk2") return launchkeyMk2Panel(true);
    if (device == "FLkey Mini") return launchkeyPanel(true, false);
    if (device == "FLkey") return launchkeyPanel(false, true);
    if (device == "Launch Control XL 3") return launchControl3Panel(true);
    if (device == "Launch Control 3") return launchControl3Panel(false);
    if (device == "Launch Control XL") return launchControlXlPanel();
    if (device == "Launch Control") return launchControlPanel();
    if (device == "nanoKONTROL2") return nanoKontrol2Panel();
    if (device == "nanoPAD2") return nanoPad2Panel();
    if (device == "MiniLab mkII") return miniLabMk2Panel();
    if (device == "MiniLab 3") return miniLab3Panel();
    if (device == "BeatStep") return beatStepPanel();
    if (device == "X-TOUCH MINI") return xTouchMiniPanel();
    if (device == "Push 2") return pushPanel(true);
    if (device == "Push 1") return pushPanel(false);
    if (device == "Alesis V") return alesisVPanel();
    if (device == "Alesis VI") return alesisViPanel();
    if (device == "Fire") return firePanel();
    if (device == "APC64") return apc64Panel();
    if (device == "MPK249 / MPK261") return mpkLivePanel(16, 8, 8, 8, true);
    if (device == "MPK225") return mpkLivePanel(8, 8, 0, 0, true);
    if (device == "MPD232") return mpkLivePanel(16, 8, 8, 8, false);
    if (device == "MPD226") return mpkLivePanel(16, 4, 4, 4, false);
    if (device == "Oxygen Pro") return oxygenProPanel(false);
    if (device == "Oxygen Pro Mini") return oxygenProPanel(true);
    if (device == "Code series") return codePanel();
    if (device == "KeyLab Essential mk3") return keyLabEssentialMk3Panel();
    if (device == "KeyLab mkII") return keyLabMk2Panel(false);
    if (device == "KeyLab Essential mk1") return keyLabMk2Panel(true);
    if (device == "KeyStep 37") return keyboardPanel("37 keys + strips + sustain", true, 74, 4);
    if (device == "Roland A-PRO") return rolandAProPanel();
    return keyboardPanel("keys + sustain", false, 0, 0);
}

}
#endif

#ifndef ALOOP_CONTROLLER_PROFILE_H
#define ALOOP_CONTROLLER_PROFILE_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "apc_grid.h"
#include "apc_leds.h"

namespace aloop {

enum class ControllerKind : uint8_t { None, ApcKey25, MpkMiniMk3 };

inline ControllerKind controllerKindForUsbId(const char* usbId) {
    if (strcmp(usbId, "09e8:0027") == 0) return ControllerKind::ApcKey25;
    if (strcmp(usbId, "09e8:0049") == 0) return ControllerKind::MpkMiniMk3;
    return ControllerKind::None;
}

inline ControllerKind controllerKindForCard(int card) {
    char path[64];
    snprintf(path, sizeof path, "/proc/asound/card%d/usbid", card);
    FILE* f = fopen(path, "r");
    if (!f) return ControllerKind::None;
    char id[32] = {0};
    const bool got = fgets(id, sizeof id, f) != nullptr;
    fclose(f);
    if (!got) return ControllerKind::None;
    for (char* c = id; *c; c++) if (*c == '\n' || *c == '\r') { *c = 0; break; }
    return controllerKindForUsbId(id);
}

struct MidiMsg { uint8_t type; uint8_t channel; uint8_t d1; uint8_t d2; };

struct ProfileRow {
    uint8_t inType;
    int8_t inChannel;
    uint8_t inFirst;
    uint8_t inLast;
    uint8_t outType;
    uint8_t outChannel;
    uint8_t outFirst;
    bool outFixed;
};

constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kControlChange = 0xB0;
constexpr uint8_t kPitchBend = 0xE0;
constexpr int8_t kAnyChannel = -1;
constexpr uint8_t kApcPadChannel = 0;
constexpr uint8_t kApcKeybedChannel = 1;
constexpr uint8_t kMpkKeysChannel = 0;
constexpr uint8_t kMpkPadsChannel = 9;
constexpr uint8_t kMpkKnobFirstCc = 70;
constexpr uint8_t kMpkModulationCc = 1;
constexpr uint8_t kSustainCc = 64;
constexpr uint8_t kApcAbsolutePitchCc = 52;
constexpr uint8_t kApcModWheelCc = 1;

constexpr uint8_t kMpkPadBankA[8] = { 37, 36, 42, 82, 40, 38, 46, 44 };
constexpr uint8_t kMpkPadBankB[8] = { 48, 47, 45, 43, 49, 55, 51, 53 };

constexpr uint8_t kMpkBankBApcNotes[8] = {
    kApcBtnDubFx, kApcBtnGuitarFx, kApcBtnLofiFx, kApcBtnShift,
    kApcBtnStopAll, kApcBtnPlay, kApcLiveLedNote, kApcQuantModePadNote,
};

constexpr uint8_t mpkPadApcNote(int pad) {
    return pad < 8 ? (uint8_t)kApcLooperNote(pad) : kMpkBankBApcNotes[pad - 8];
}
constexpr uint8_t mpkPadNote(int pad) { return pad < 8 ? kMpkPadBankA[pad] : kMpkPadBankB[pad - 8]; }

constexpr ProfileRow padRow(uint8_t type, int pad) {
    return { type, (int8_t)kMpkPadsChannel, mpkPadNote(pad), mpkPadNote(pad), type, kApcPadChannel, mpkPadApcNote(pad), true };
}
constexpr ProfileRow knobRow(int knob) {
    return { kControlChange, kAnyChannel, (uint8_t)(kMpkKnobFirstCc + knob), (uint8_t)(kMpkKnobFirstCc + knob),
             kControlChange, kApcPadChannel, (uint8_t)kFxKnobCcNumbers[knob], true };
}

constexpr ProfileRow kMpkMiniMk3Rows[] = {
    { kNoteOn,  (int8_t)kMpkKeysChannel, 0, 127, kNoteOn,  kApcKeybedChannel, 0, false },
    { kNoteOff, (int8_t)kMpkKeysChannel, 0, 127, kNoteOff, kApcKeybedChannel, 0, false },
    padRow(kNoteOn, 0),  padRow(kNoteOff, 0),  padRow(kNoteOn, 1),  padRow(kNoteOff, 1),
    padRow(kNoteOn, 2),  padRow(kNoteOff, 2),  padRow(kNoteOn, 3),  padRow(kNoteOff, 3),
    padRow(kNoteOn, 4),  padRow(kNoteOff, 4),  padRow(kNoteOn, 5),  padRow(kNoteOff, 5),
    padRow(kNoteOn, 6),  padRow(kNoteOff, 6),  padRow(kNoteOn, 7),  padRow(kNoteOff, 7),
    padRow(kNoteOn, 8),  padRow(kNoteOff, 8),  padRow(kNoteOn, 9),  padRow(kNoteOff, 9),
    padRow(kNoteOn, 10), padRow(kNoteOff, 10), padRow(kNoteOn, 11), padRow(kNoteOff, 11),
    padRow(kNoteOn, 12), padRow(kNoteOff, 12), padRow(kNoteOn, 13), padRow(kNoteOff, 13),
    padRow(kNoteOn, 14), padRow(kNoteOff, 14), padRow(kNoteOn, 15), padRow(kNoteOff, 15),
    knobRow(0), knobRow(1), knobRow(2), knobRow(3), knobRow(4), knobRow(5), knobRow(6), knobRow(7),
    { kPitchBend,     kAnyChannel, 0, 127, kControlChange, kApcPadChannel, kApcAbsolutePitchCc, true },
    { kControlChange, kAnyChannel, kMpkModulationCc, kMpkModulationCc, kControlChange, kApcPadChannel, kApcModWheelCc, true },
    { kControlChange, kAnyChannel, kSustainCc, kSustainCc, kControlChange, kApcPadChannel, kSustainCc, true },
};
constexpr size_t kMpkMiniMk3RowCount = sizeof kMpkMiniMk3Rows / sizeof kMpkMiniMk3Rows[0];

inline bool rewriteForController(ControllerKind kind, MidiMsg& m) {
    if (kind != ControllerKind::MpkMiniMk3) return true;
    for (const ProfileRow& r : kMpkMiniMk3Rows) {
        if (m.type != r.inType) continue;
        if (r.inChannel != kAnyChannel && m.channel != (uint8_t)r.inChannel) continue;
        if (m.d1 < r.inFirst || m.d1 > r.inLast) continue;
        const uint8_t d1 = r.outFixed ? r.outFirst : (uint8_t)(r.outFirst + (m.d1 - r.inFirst));
        const uint8_t d2 = m.d2;
        m = { r.outType, r.outChannel, d1, d2 };
        return true;
    }
    return false;
}

}
#endif

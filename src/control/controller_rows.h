#ifndef ALOOP_CONTROLLER_ROWS_H
#define ALOOP_CONTROLLER_ROWS_H

#include "controller_profile.h"

namespace aloop {

constexpr uint8_t kApcTrackFirst = 64;
constexpr uint8_t kApcBtnClipRec = 0x5D;

constexpr ProfileRow rowOf(uint8_t inType, int8_t ch, uint8_t first, uint8_t last, uint8_t outType, uint8_t outCh, uint8_t outFirst, bool fixed,
                           Xform x, Led led, uint8_t idle, uint8_t page, int16_t ledFirst = -1) {
    ProfileRow r{ inType, ch, first, last, outType, outCh, outFirst, fixed };
    r.xform = x; r.led = led; r.idle = idle; r.page = page; r.ledFirst = ledFirst;
    return r;
}

constexpr ProfileRow padRange(int8_t ch, uint8_t first, uint8_t last, uint8_t apcFirst, Led led = Led::Rgb, uint8_t page = 0) {
    return rowOf(kNoteOn, ch, first, last, kNoteOn, kApcPadChannel, apcFirst, false, Xform::Same, led, cOff, page);
}
constexpr ProfileRow padNote(int8_t ch, uint8_t note, uint8_t apcNote, Led led = Led::Rgb, uint8_t idle = cOff, uint8_t page = 0) {
    return rowOf(kNoteOn, ch, note, note, kNoteOn, kApcPadChannel, apcNote, true, Xform::Gate, led, idle, page);
}
constexpr ProfileRow padVel(int8_t ch, uint8_t note, uint8_t apcNote, Led led = Led::Rgb, uint8_t idle = cOff, uint8_t page = 0) {
    return rowOf(kNoteOn, ch, note, note, kNoteOn, kApcPadChannel, apcNote, true, Xform::Same, led, idle, page);
}
constexpr ProfileRow ccPad(int8_t ch, uint8_t cc, uint8_t apcNote, Led led = Led::Rgb, uint8_t idle = cOff, uint8_t page = 0) {
    return rowOf(kControlChange, ch, cc, cc, kNoteOn, kApcPadChannel, apcNote, true, Xform::Gate, led, idle, page);
}
constexpr ProfileRow ccTrigger(int8_t ch, uint8_t cc, uint8_t apcNote) {
    return rowOf(kControlChange, ch, cc, cc, kNoteOn, kApcPadChannel, apcNote, true, Xform::Trigger, Led::None, cOff, 0);
}
constexpr ProfileRow noteSustain(int8_t ch, uint8_t note, Led led = Led::Rgb, uint8_t idle = cPurple, uint8_t page = 0) {
    return rowOf(kNoteOn, ch, note, note, kControlChange, kApcPadChannel, kSustainCc, true, Xform::Gate, led, idle, page);
}
constexpr ProfileRow ccSustain(int8_t ch, uint8_t cc, Led led = Led::None, uint8_t idle = cPurple, uint8_t page = 0) {
    return rowOf(kControlChange, ch, cc, cc, kControlChange, kApcPadChannel, kSustainCc, true, Xform::Gate, led, idle, page);
}
constexpr ProfileRow keys(int8_t ch, uint8_t first = 0, uint8_t last = 127, uint8_t keyFirst = 0, Led led = Led::None, uint8_t page = 0) {
    return rowOf(kNoteOn, ch, first, last, kNoteOn, kApcKeybedChannel, keyFirst, false, Xform::Same, led, cOff, page);
}
constexpr ProfileRow ccTo(int8_t ch, uint8_t cc, uint8_t outCc, uint8_t page = 0) {
    return rowOf(kControlChange, ch, cc, cc, kControlChange, kApcPadChannel, outCc, true, Xform::Same, Led::None, cOff, page);
}
constexpr ProfileRow relTo(int8_t ch, uint8_t cc, uint8_t outCc, Xform x, uint8_t page = 0) {
    return rowOf(kControlChange, ch, cc, cc, kControlChange, kApcPadChannel, outCc, true, x, Led::None, cOff, page);
}
constexpr ProfileRow bendTo(int8_t ch, uint8_t outCc) {
    return rowOf(kPitchBend, ch, 0, 127, kControlChange, kApcPadChannel, outCc, true, Xform::Same, Led::None, cOff, 0);
}
constexpr ProfileRow pageRow(uint8_t type, int8_t ch, uint8_t d1, uint8_t page, Led led = Led::Rgb, uint8_t idle = cCyan) {
    return rowOf(type, ch, d1, d1, type, 0, page, true, Xform::Page, led, idle, 0);
}
constexpr ProfileRow pageFader(int8_t ch, uint8_t cc, uint8_t pages) {
    return rowOf(kControlChange, ch, cc, cc, kControlChange, 0, pages, true, Xform::PageFader, Led::None, cOff, 0);
}
constexpr ProfileRow pageWhileHeld(int8_t ch, uint8_t cc, uint8_t page) {
    return rowOf(kControlChange, ch, cc, cc, kControlChange, 0, page, true, Xform::PageHold, Led::None, cOff, 0);
}
constexpr ProfileRow octaveRow(uint8_t type, int8_t ch, uint8_t d1, bool up, Led led = Led::Rgb, uint8_t idle = cCyan, uint8_t page = 0) {
    return rowOf(type, ch, d1, d1, type, 0, 0, true, up ? Xform::OctaveUp : Xform::OctaveDown, led, idle, page);
}
constexpr ProfileRow gridKeys(uint8_t type, int8_t ch, uint8_t first, uint8_t last, uint8_t keyFirst, uint8_t page = 0) {
    return rowOf(type, ch, first, last, kNoteOn, kApcKeybedChannel, keyFirst, false, Xform::Same, Led::Key, cOff, page);
}

constexpr uint8_t apcLooper(int i) { return (uint8_t)kApcLooperNote(i); }
constexpr uint8_t apcPreset(int i) { return (uint8_t)((i / 2) * kApcCols + (i % 2)); }
constexpr uint8_t apcKnob(int i) { return (uint8_t)(48 + i); }
constexpr uint8_t fxSlot(int i) { return (uint8_t)kFxKnobCcNumbers[i]; }
constexpr uint8_t kApcFxSlot6 = 57;

constexpr int kKeybedGridBase = 60;
constexpr int kKeybedRowInterval = 5;

}
#endif

#ifndef ALOOP_CONTROLLER_PROFILE_H
#define ALOOP_CONTROLLER_PROFILE_H

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "apc_grid.h"
#include "apc_leds.h"

namespace aloop {

struct MidiMsg { uint8_t type; uint8_t channel; uint8_t d1; uint8_t d2; };

constexpr uint8_t kNoteOn = 0x90;
constexpr uint8_t kNoteOff = 0x80;
constexpr uint8_t kPolyPressure = 0xA0;
constexpr uint8_t kControlChange = 0xB0;
constexpr uint8_t kProgramChange = 0xC0;
constexpr uint8_t kChannelPressure = 0xD0;
constexpr uint8_t kPitchBend = 0xE0;
constexpr int8_t kAnyChannel = -1;
constexpr uint8_t kApcPadChannel = 0;
constexpr uint8_t kApcKeybedChannel = 1;
constexpr uint8_t kSustainCc = 64;
constexpr uint8_t kApcAbsolutePitchCc = 52;
constexpr uint8_t kApcModWheelCc = 1;
constexpr uint8_t kApcLpSlopeCc = 56;
constexpr uint8_t kApcSynthModulationCc = 58;
constexpr uint8_t kApcTouchedLoopVolumeCc = 59;
constexpr uint8_t kApcAllLoopsVolumeCc = 60;
constexpr uint8_t kApcDialTurnFirstCc = 40;
constexpr uint8_t kApcStationDialTurnFirstCc = 70;
constexpr uint8_t kApcHoldPageFirstNote = 100;
constexpr uint8_t kApcHoldPageLastNote = 107;
constexpr uint8_t kApcHoldStationNote = 108;
constexpr uint8_t kApcHoldBigMovesNote = 109;
constexpr uint8_t kApcPlayedDialTurnFirstCc = 102;
constexpr uint8_t kApcPlayedDialFineFirstCc = 110;
constexpr uint8_t kApcStationDialFineFirstCc = 118;
constexpr float kCoarseDialTurn = 1.0f / 127.0f;
constexpr float kFineDialTurn = 1.0f / 1024.0f;
constexpr int kDialTurnCentre = 64;
constexpr uint8_t kAllSoundOffCc = 120;
constexpr uint8_t kAllNotesOffCc = 123;
constexpr int kEndlessLargestTurn = 63;
constexpr int kEndlessTurnAtItsEnd = 2;
constexpr int kEndlessUnknown = -1;
constexpr uint8_t kWheelModulationCc = 1;
constexpr uint8_t kApcBtnStopAllNote = 0x51;
constexpr uint8_t kApcBtnClearAllNote = 0x5B;
constexpr uint8_t kApcBtnHalfSpeed = 70;
constexpr uint8_t kApcBtnDoubleSpeed = 71;
constexpr uint8_t kApcBtnMicrorepeatFirst = 82;
constexpr uint8_t kApcKeyboardPatternNote = 90;

class MidiParser {
public:
    bool feed(uint8_t b, MidiMsg& out) {
        if (b >= 0xF8) return false;
        if (b == 0xF0) { inSysex_ = true; status_ = 0; sysexLen_ = 0; sysexReady_ = false; sysex_[sysexLen_++] = b; return false; }
        if (b == 0xF7) {
            if (inSysex_ && sysexLen_ < sizeof sysex_) { sysex_[sysexLen_++] = b; sysexReady_ = true; }
            inSysex_ = false; status_ = 0; return false;
        }
        if (b >= 0xF1) { inSysex_ = false; status_ = 0; return false; }
        if (b & 0x80) { inSysex_ = false; status_ = b; have_ = 0; return false; }
        if (inSysex_) { if (sysexLen_ < sizeof sysex_ - 1) sysex_[sysexLen_++] = b; else inSysex_ = false; return false; }
        if (!status_) return false;
        const uint8_t type = status_ & 0xF0;
        const bool twoByte = type == kProgramChange || type == kChannelPressure;
        if (twoByte) { out = { type, (uint8_t)(status_ & 0x0F), b, 0 }; return true; }
        if (have_ == 0) { d1_ = b; have_ = 1; return false; }
        have_ = 0;
        out = { type, (uint8_t)(status_ & 0x0F), d1_, b };
        return true;
    }
    bool takeSysex(const uint8_t*& data, size_t& len) {
        if (!sysexReady_) return false;
        sysexReady_ = false;
        data = sysex_;
        len = sysexLen_;
        return true;
    }
private:
    uint8_t status_ = 0;
    uint8_t d1_ = 0;
    uint8_t have_ = 0;
    bool inSysex_ = false;
    bool sysexReady_ = false;
    size_t sysexLen_ = 0;
    uint8_t sysex_[512] = {};
};

enum Colour : uint8_t { cOff, cGreen, cRed, cYellow, cBlue, cWhite, cPurple, cCyan, cOrange, kColourCount };

struct LedState { uint8_t colour; bool blink; };

constexpr LedState apcLedState(uint8_t vel) {
    return vel == kLedOff         ? LedState{ cOff, false }
         : vel == kLedGreen       ? LedState{ cGreen, false }
         : vel == kLedGreenBlink  ? LedState{ cGreen, true }
         : vel == kLedRed         ? LedState{ cRed, false }
         : vel == kLedRedBlink    ? LedState{ cRed, true }
         : vel == kLedYellow      ? LedState{ cYellow, false }
         : vel == kLedYellowBlink ? LedState{ cYellow, true }
         :                          LedState{ cGreen, false };
}

enum class Xform : uint8_t { Same, Gate, Trigger, Relative2s, RelativeSigned, RelativeOffset, Page, OctaveDown, OctaveUp, PageNext, PagePrev, PageFader, PageHold, EndlessAbsolute };

constexpr bool isPageXform(Xform x) { return x == Xform::Page || x == Xform::PageNext || x == Xform::PagePrev || x == Xform::PageFader || x == Xform::PageHold; }

constexpr int kPageFaderHysteresis = 3;
constexpr int pageFaderFirst(int page, int pages) { return ((page - 1) * 128 + pages - 1) / pages; }
constexpr int pageAtFader(int value, int pages, int current) {
    const bool stays = current >= 1 && current <= pages && value >= pageFaderFirst(current, pages) - kPageFaderHysteresis
        && value < pageFaderFirst(current + 1, pages) + kPageFaderHysteresis;
    return stays ? current : value * pages / 128 + 1;
}
constexpr bool isInternalXform(Xform x) { return isPageXform(x) || x == Xform::OctaveDown || x == Xform::OctaveUp; }
enum class Led : uint8_t { None, Rgb, Single, Key };

struct ProfileRow {
    uint8_t inType;
    int8_t inChannel;
    uint8_t inFirst;
    uint8_t inLast;
    uint8_t outType;
    uint8_t outChannel;
    uint8_t outFirst;
    bool outFixed;
    Xform xform = Xform::Same;
    Led led = Led::None;
    uint8_t idle = cOff;
    uint8_t page = 0;
    int16_t ledFirst = -1;
    uint8_t ledOn = 0;
};

enum class LedProto : uint8_t { None, ApcRaw, Velocity, Sysex };
enum class Blink : uint8_t { Software, Channel, LaunchpadFlash };

struct LedStyle {
    LedProto proto = LedProto::None;
    uint8_t rgb[kColourCount] = {};
    int8_t rgbChannel = -1;
    Blink blink = Blink::Software;
    uint8_t blinkChannel = 0;
    uint8_t singleOff = 0;
    uint8_t singleOn = 127;
    int16_t singleBlink = -1;
    int8_t singleChannel = -1;
    const uint8_t* sysexPrefix = nullptr;
    uint8_t sysexPrefixLen = 0;
    const uint8_t* rgbTriples = nullptr;
    bool singleUsesCc = false;
    uint8_t maxSysexPerFlush = 0;
};

struct ControllerProfile {
    const char* name;
    const char* usbIds;
    const char* cardNames;
    uint8_t subdevice;
    const ProfileRow* rows;
    size_t rowCount;
    LedStyle led;
    const uint8_t* init;
    size_t initLen;
    const uint8_t* exit;
    size_t exitLen;
    bool passthrough;
    bool witnessed;
    const char* layout;
    size_t (*sysexReply)(const uint8_t* in, size_t n, uint8_t* out, size_t cap) = nullptr;
    bool playsItsOwnSequence = false;
    uint16_t pressureProvesPadsOn = 0;
    bool followsTheMap = false;
    bool hasItsOwnSynthMode = false;
};

inline int firstLowKeyOf(const ControllerProfile& profile) {
    if (profile.followsTheMap) return kNoKeys;
    if (profile.passthrough) return kApcFirstDrumKey;
    int lowest = kNoKeys;
    for (size_t n = 0; n < profile.rowCount; n++) {
        const ProfileRow& row = profile.rows[n];
        if (row.outChannel != kApcKeybedChannel || (row.outType != kNoteOn && row.outType != kNoteOff)) continue;
        const int first = row.outFirst, last = row.outFixed ? first : first + row.inLast - row.inFirst;
        if (first <= kApcFirstDrumKey && last >= kApcFirstDrumKey) return kApcFirstDrumKey;
        if (lowest == kNoKeys || first < lowest) lowest = first;
    }
    return lowest;
}

constexpr uint8_t kTransportStart = 0xFA;
constexpr uint8_t kTransportContinue = 0xFB;
constexpr uint8_t kTransportStop = 0xFC;
constexpr bool isTransportByte(uint8_t b) { return b >= kTransportStart && b <= kTransportStop; }
constexpr uint8_t kClockPulse = 0xF8;
constexpr bool isTempoByte(uint8_t b) { return b == kClockPulse || isTransportByte(b); }

constexpr bool isNoteType(uint8_t t) { return t == kNoteOn || t == kNoteOff; }

constexpr bool rowTypeMatches(uint8_t rowType, uint8_t msgType) {
    return isNoteType(rowType) ? isNoteType(msgType) : rowType == msgType;
}

constexpr bool messagePressed(const MidiMsg& m) {
    return m.type == kNoteOn ? m.d2 > 0 : m.type == kNoteOff ? false : m.d2 > 0;
}

constexpr bool rowIsButton(const ProfileRow& row) {
    return isNoteType(row.inType) || row.xform == Xform::Gate || row.xform == Xform::Trigger || isInternalXform(row.xform);
}

constexpr uint8_t pageLedColour(int page, uint8_t idle) {
    return page <= 1 ? idle : page == 2 ? (uint8_t)cWhite : page == 3 ? (uint8_t)cOrange : (uint8_t)cPurple;
}

constexpr int kMaxLedSlots = 192;
constexpr unsigned kSoftBlinkHalfPeriodMs = 250;
constexpr int kMinOctave = -4;
constexpr int kMaxOctave = 4;

class ControllerSurface {
public:
    static constexpr int kMaxOut = 2;
    static constexpr int kFaders = 4;

    uint8_t& faderLowBits(int fader) { return faderLowBits_[(size_t)fader % kFaders]; }

    explicit ControllerSurface(const ControllerProfile& p) : p_(p) {
        for (auto& c : rel_) for (auto& v : c) v = 64;
        for (auto& c : heldShift_) for (auto& v : c) v = 0;
        for (auto& c : heldNoteRow_) for (auto& v : c) v = -1;
        for (auto& c : heldCcRow_) for (auto& v : c) v = -1;
        forgetEndlessPositions();
        for (size_t r = 0; r < p_.rowCount; r++) {
            const ProfileRow& row = p_.rows[r];
            if (row.page > pageCount_) pageCount_ = row.page;
            if (row.xform == Xform::PageHold) pagesAreHeld_ = true;
            if ((row.xform == Xform::Page || row.xform == Xform::PageFader) && row.outFirst > pageCount_) pageCount_ = row.outFirst;
        }
        for (size_t r = 0; r < p_.rowCount && slotCount_ < kMaxLedSlots; r++) {
            const ProfileRow& row = p_.rows[r];
            slotBase_[r] = slotCount_;
            if (row.led == Led::None) continue;
            const int span = row.inLast - row.inFirst + 1;
            for (int k = 0; k < span && slotCount_ < kMaxLedSlots; k++) {
                slotRow_[slotCount_] = (uint8_t)r;
                slotOffset_[slotCount_] = (uint8_t)k;
                slotCount_++;
            }
        }
        invalidate();
    }

    const ControllerProfile& profile() const { return p_; }
    int page() const { return page_; }
    int pageCount() const { return pageCount_; }
    bool pagesAreHeld() const { return pagesAreHeld_; }
    bool mayLoseReleases() const { return pagesAreHeld_ || p_.hasItsOwnSynthMode || p_.followsTheMap; }
    void hears(const MidiMsg& in) { if (isNoteType(in.type)) heldAsPlayed_[in.channel & 15].set(in.d1 & 127, messagePressed(in)); }
    bool holdsAnythingOn(uint8_t channel) const { return heldAsPlayed_[channel & 15].any(); }
    template <class Emit>
    void releasesOwedTo(const MidiMsg& letsGo, Emit&& emit) {
        const uint8_t channel = letsGo.channel & 15;
        const std::bitset<128> held = heldAsPlayed_[channel];
        heldAsPlayed_[channel].reset();
        for (int note = 0; note < 128; note++) if (held.test((size_t)note)) emit(MidiMsg{ kNoteOff, channel, (uint8_t)note, 0 });
        if (letsGo.d1 == kAllSoundOffCc) emit(MidiMsg{ kControlChange, channel, kSustainCc, 0 });
    }
    void goesDark() {
        dark_ = true;
        invalidate();
    }
    static bool letsEverythingGo(const MidiMsg& in) { return in.type == kControlChange && (in.d1 == kAllSoundOffCc || in.d1 == kAllNotesOffCc); }
    void turnPage() {
        page_ = page_ % pageCount_ + 1;
        invalidate();
    }
    void resumePage(int page) { if (!pagesAreHeld_ && page >= 1 && page <= pageCount_) page_ = page; }
    int octave() const { return octave_; }
    int slotCount() const { return slotCount_; }

    int map(const MidiMsg& in, MidiMsg* out) {
        int16_t* held = isNoteType(in.type) ? &heldNoteRow_[in.channel & 15][in.d1 & 127]
                      : in.type == kControlChange ? &heldCcRow_[in.channel & 15][in.d1 & 127] : nullptr;
        const bool pressed = messagePressed(in);
        if (letsEverythingGo(in)) {
            forgetEndlessPositions();
            if (pagesAreHeld_) letGo(in.channel & 15);
        }
        if (in.type == kControlChange && in.d1 == kWheelModulationCc && isTheZeroAfterLettingGo(in)) return 0;
        if (held && !pressed && *held >= 0) {
            const size_t r = (size_t)*held;
            *held = -1;
            return apply(p_.rows[r], r, in.d1 - p_.rows[r].inFirst, in, out);
        }
        for (size_t r = 0; r < p_.rowCount; r++) {
            const ProfileRow& row = p_.rows[r];
            if (!rowTypeMatches(row.inType, in.type)) continue;
            if (row.inChannel != kAnyChannel && in.channel != (uint8_t)row.inChannel) continue;
            if (row.page != 0 && row.page != page_) continue;
            const bool rangeIsD1 = row.inType != kPitchBend && row.inType != kChannelPressure && row.inType != kProgramChange;
            if (rangeIsD1 && (in.d1 < row.inFirst || in.d1 > row.inLast)) continue;
            const int k = rangeIsD1 ? in.d1 - row.inFirst : 0;
            if (held) *held = (int16_t)(pressed && rowIsButton(row) ? (int)r : -1);
            return apply(row, r, k, in, out);
        }
        if (p_.passthrough) { out[0] = in; return 1; }
        return 0;
    }

    void invalidate() {
        for (auto& s : sent_) s = 0xFFFF;
        for (auto& s : rawSent_) s = 0xFFFF;
    }

    template <typename Send>
    void flush(const uint8_t* shadow, const bool* shadowValid, unsigned nowMs, Send&& send) {
        if (p_.led.proto == LedProto::None) return;
        if (p_.led.proto == LedProto::ApcRaw) {
            for (int n = 0; n < 128; n++) {
                const uint8_t shown = dark_ ? (uint8_t)kLedOff : shadow[n];
                if (!shadowValid[n] || rawSent_[n] == shown) continue;
                const uint8_t msg[3] = { kNoteOn, (uint8_t)n, shown };
                if (send(msg, sizeof msg)) rawSent_[n] = shown;
            }
            return;
        }
        const bool blinkOn = (nowMs / kSoftBlinkHalfPeriodMs) % 2 == 0;
        sysexBudget_ = p_.led.maxSysexPerFlush ? p_.led.maxSysexPerFlush : 0xFFFF;
        for (int s = 0; s < slotCount_; s++) {
            const ProfileRow& row = p_.rows[slotRow_[s]];
            if (row.page != 0 && row.page != page_) continue;
            const LedState st = slotState(s, shadow, shadowValid);
            emitSlot(s, row, st, blinkOn, send);
        }
    }

    LedState slotState(int s, const uint8_t* shadow, const bool* shadowValid) const {
        if (dark_) return { cOff, false };
        const ProfileRow& row = p_.rows[slotRow_[s]];
        const int k = slotOffset_[s];
        if (row.led == Led::Key) {
            if (pressed_[s]) return { cGreen, false };
            const int note = row.outFirst + k + 12 * octave_;
            return { (uint8_t)(((note % 12) + 12) % 12 == 0 ? cWhite : cBlue), false };
        }
        if (row.xform == Xform::PageNext || row.xform == Xform::PagePrev) return { pageLedColour(page_, row.idle), false };
        if (row.xform == Xform::Page) return { (uint8_t)((row.outFirst ? page_ == row.outFirst : page_ == 2) ? (uint8_t)cWhite : row.idle), false };
        if (row.xform == Xform::OctaveDown) return { (uint8_t)(octave_ < 0 ? (uint8_t)cOrange : row.idle), false };
        if (row.xform == Xform::OctaveUp) return { (uint8_t)(octave_ > 0 ? (uint8_t)cOrange : row.idle), false };
        if (row.outChannel == kApcPadChannel && isNoteType(row.outType)) {
            const int apc = row.outFixed ? row.outFirst : row.outFirst + k;
            if (apc < 128 && shadowValid[apc] && shadow[apc] != kLedOff) return apcLedState(shadow[apc]);
        }
        if (pressed_[s]) return { cWhite, false };
        return { row.idle, false };
    }

private:
    static int dialOfKnob(const ProfileRow& row, uint8_t cc) {
        if (row.outType != kControlChange || row.outChannel != kApcPadChannel) return -1;
        for (int dial = 0; dial < kFxKnobCount; dial++) if (kFxKnobCcNumbers[dial] == cc) return dial;
        return -1;
    }
    std::bitset<128> heldAsPlayed_[16];
    bool dark_ = false;
    uint8_t faderLowBits_[kFaders] = {};
    const ControllerProfile& p_;
    static constexpr int kCcNumbers = 128;
    void letGo(uint8_t channel) {
        zeroModulationFollows_ |= (uint16_t)(1u << channel);
        heldPages_ = 0;
        if (page_ != 1) { page_ = 1; invalidate(); }
        for (auto& rows : heldNoteRow_) for (int16_t& row : rows) row = -1;
        for (auto& rows : heldCcRow_) for (int16_t& row : rows) row = -1;
    }
    bool isTheZeroAfterLettingGo(const MidiMsg& in) {
        const uint16_t bit = (uint16_t)(1u << (in.channel & 15));
        const bool follows = zeroModulationFollows_ & bit;
        zeroModulationFollows_ &= (uint16_t)~bit;
        return follows && in.d2 == 0;
    }
    uint16_t zeroModulationFollows_ = 0;
    void forgetEndlessPositions() { for (int& at : endlessAt_) at = kEndlessUnknown; }
    int page_ = 1;
    int pageFaderAt_ = kEndlessUnknown;
    bool pagesAreHeld_ = false;
    unsigned heldPages_ = 0;
    int endlessAt_[kCcNumbers];
    int pageCount_ = 1;
    int octave_ = 0;
    uint8_t rel_[16][128];
    int8_t heldShift_[16][128];
    int16_t heldNoteRow_[16][128];
    int16_t heldCcRow_[16][128];
    int slotCount_ = 0;
    int slotBase_[256] = {};
    uint8_t slotRow_[kMaxLedSlots] = {};
    uint8_t slotOffset_[kMaxLedSlots] = {};
    bool pressed_[kMaxLedSlots] = {};
    uint16_t sent_[kMaxLedSlots];
    uint16_t rawSent_[128];
    unsigned sysexBudget_ = 0xFFFF;

    int slotFor(size_t r, int k) const {
        if (p_.rows[r].led == Led::None) return -1;
        const int s = slotBase_[r] + k;
        return s < slotCount_ && slotRow_[s] == r ? s : -1;
    }

    int apply(const ProfileRow& row, size_t r, int k, const MidiMsg& in, MidiMsg* out) {
        const bool pressed = messagePressed(in);
        const int s = slotFor(r, k);
        if (s >= 0) sent_[s] = 0xFFFF;
        if (s >= 0 && (row.inType != kControlChange || rowIsButton(row) || isNoteType(row.outType))) pressed_[s] = pressed;
        const uint8_t d1 = row.outFixed ? row.outFirst : (uint8_t)(row.outFirst + k);
        switch (row.xform) {
        case Xform::Page:
            if (pressed) {
                const int next = row.outFirst ? row.outFirst : (page_ == 1 ? 2 : 1);
                if (next != page_) { page_ = next; invalidate(); }
            }
            return 0;
        case Xform::PageNext:
        case Xform::PagePrev:
            if (pressed && pageCount_ > 1) {
                page_ = row.xform == Xform::PageNext ? page_ % pageCount_ + 1 : (page_ == 1 ? pageCount_ : page_ - 1);
                invalidate();
            }
            return 0;
        case Xform::PageHold: {
            const unsigned bit = 1u << row.outFirst;
            heldPages_ = pressed ? heldPages_ | bit : heldPages_ & ~bit;
            int next = pressed ? row.outFirst : page_;
            if (!pressed && page_ == row.outFirst) {
                next = 1;
                for (int candidate = 2; candidate <= pageCount_; candidate++) if (heldPages_ & (1u << candidate)) next = candidate;
            }
            if (next != page_) { page_ = next; invalidate(); }
            return 0;
        }
        case Xform::EndlessAbsolute: {
            int& last = endlessAt_[in.d1 & 127];
            const int before = last;
            last = in.d2;
            if (before == kEndlessUnknown) return 0;
            const int turn = in.d2 != before ? (int)in.d2 - before : in.d2 == 0 ? -kEndlessTurnAtItsEnd : in.d2 == 127 ? kEndlessTurnAtItsEnd : 0;
            if (turn == 0 || turn > kEndlessLargestTurn || turn < -kEndlessLargestTurn) return 0;
            out[0] = { row.outType, row.outChannel, d1, (uint8_t)(kDialTurnCentre + turn) };
            return 1;
        }
        case Xform::PageFader: {
            const int before = pageFaderAt_ == kEndlessUnknown ? page_ : pageFaderAt_;
            pageFaderAt_ = pageAtFader(in.d2, row.outFirst, before);
            if (pageFaderAt_ != before) { page_ = pageFaderAt_; invalidate(); }
            return 0;
        }
        case Xform::OctaveDown:
            if (pressed && octave_ > kMinOctave) octave_--;
            return 0;
        case Xform::OctaveUp:
            if (pressed && octave_ < kMaxOctave) octave_++;
            return 0;
        case Xform::Gate:
            if (isNoteType(row.outType)) out[0] = { pressed ? kNoteOn : kNoteOff, row.outChannel, d1, (uint8_t)(pressed ? 127 : 0) };
            else out[0] = { row.outType, row.outChannel, d1, (uint8_t)(pressed ? 127 : 0) };
            return 1;
        case Xform::Trigger:
            if (!pressed) return 0;
            if (isNoteType(row.outType)) {
                out[0] = { kNoteOn, row.outChannel, d1, 127 };
                out[1] = { kNoteOff, row.outChannel, d1, 0 };
            } else {
                out[0] = { row.outType, row.outChannel, d1, 127 };
                out[1] = { row.outType, row.outChannel, d1, 0 };
            }
            return 2;
        case Xform::Relative2s:
        case Xform::RelativeSigned:
        case Xform::RelativeOffset: {
            int delta = 0;
            if (row.xform == Xform::Relative2s) delta = in.d2 < 64 ? in.d2 : in.d2 - 128;
            else if (row.xform == Xform::RelativeSigned) delta = in.d2 < 64 ? in.d2 : -(in.d2 - 64);
            else delta = (int)in.d2 - 64;
            if (const int dial = dialOfKnob(row, d1); dial >= 0) {
                if (delta == 0) return 0;
                out[0] = { kControlChange, kApcPadChannel, (uint8_t)(kApcDialTurnFirstCc + dial), (uint8_t)(kDialTurnCentre + std::clamp(delta, -kEndlessLargestTurn, kEndlessLargestTurn)) };
                return 1;
            }
            int v = rel_[row.outChannel & 15][d1 & 127] + delta;
            v = v < 0 ? 0 : v > 127 ? 127 : v;
            rel_[row.outChannel & 15][d1 & 127] = (uint8_t)v;
            out[0] = { row.outType, row.outChannel, d1, (uint8_t)v };
            return 1;
        }
        case Xform::Same:
        default:
            break;
        }
        if (isNoteType(row.outType)) {
            const bool keybed = row.outChannel == kApcKeybedChannel;
            int note = d1;
            if (keybed && isNoteType(in.type)) {
                if (pressed) heldShift_[in.channel & 15][in.d1 & 127] = (int8_t)octave_;
                note += 12 * heldShift_[in.channel & 15][in.d1 & 127];
                if (note < 0 || note > 127) return 0;
            }
            const uint8_t type = isNoteType(in.type) ? (pressed ? kNoteOn : kNoteOff) : (pressed ? kNoteOn : kNoteOff);
            const uint8_t vel = isNoteType(in.type) ? in.d2 : (uint8_t)(pressed ? 127 : 0);
            out[0] = { type, row.outChannel, (uint8_t)note, type == kNoteOff ? (uint8_t)0 : vel };
            if (type == kNoteOn && out[0].d2 == 0) out[0].d2 = 1;
            return 1;
        }
        const uint8_t v = in.type == kPitchBend ? in.d2 : in.type == kChannelPressure || in.type == kProgramChange ? in.d1 : in.d2;
        out[0] = { row.outType, row.outChannel, d1, v };
        return 1;
    }

    template <typename Send>
    void emitSlot(int s, const ProfileRow& row, const LedState& st, bool blinkOn, Send&& send) {
        const LedStyle& L = p_.led;
        const int k = slotOffset_[s];
        const uint8_t addr = (uint8_t)(row.ledFirst >= 0 ? row.ledFirst + k : row.inFirst + k);
        const uint8_t rowCh = row.inChannel == kAnyChannel ? 0 : (uint8_t)row.inChannel;
        const uint8_t status = (row.led == Led::Single && L.singleUsesCc) ? kControlChange : isNoteType(row.inType) ? kNoteOn : kControlChange;
        uint8_t value = 0, channel = rowCh;
        bool hwBlink = false, flash = false;
        if (row.led == Led::Single) {
            channel = L.singleChannel >= 0 ? (uint8_t)L.singleChannel : rowCh;
            const uint8_t on = row.ledOn ? row.ledOn : L.singleOn;
            if (st.colour == cOff) value = L.singleOff;
            else if (!st.blink) value = on;
            else if (L.singleBlink >= 0) value = (uint8_t)L.singleBlink;
            else value = blinkOn ? on : L.singleOff;
        } else {
            channel = L.rgbChannel >= 0 ? (uint8_t)L.rgbChannel : rowCh;
            uint8_t colour = st.colour < (uint8_t)kColourCount ? st.colour : (uint8_t)cOff;
            if (st.blink && colour != cOff) {
                if (L.blink == Blink::Software) colour = blinkOn ? colour : (uint8_t)cOff;
                else if (L.blink == Blink::Channel) hwBlink = true;
                else flash = true;
            }
            value = L.rgbTriples ? colour : L.rgb[colour];
        }
        const uint16_t key = (uint16_t)(value | (hwBlink ? 0x100 : 0) | (flash ? 0x200 : 0) | (channel << 10));
        if (sent_[s] == key) return;
        bool ok = true;
        if (L.proto == LedProto::Sysex && row.led != Led::Single) {
            if (!sysexBudget_) return;
            sysexBudget_--;
            uint8_t msg[48];
            size_t n = 0;
            for (uint8_t i = 0; i < L.sysexPrefixLen && n < sizeof msg - 3; i++) msg[n++] = L.sysexPrefix[i];
            msg[n++] = addr;
            if (L.rgbTriples) for (int i = 0; i < 3; i++) msg[n++] = L.rgbTriples[value * 3 + i] & 0x7F;
            else msg[n++] = value & 0x7F;
            msg[n++] = 0xF7;
            ok = send(msg, n);
        } else if (flash) {
            const uint8_t base[3] = { (uint8_t)(status | (channel & 15)), addr, L.rgb[cOff] };
            const uint8_t top[3] = { (uint8_t)(status | (L.blinkChannel & 15)), addr, value };
            ok = send(base, 3) && send(top, 3);
        } else {
            const uint8_t ch = hwBlink ? L.blinkChannel : channel;
            const uint8_t msg[3] = { (uint8_t)(status | (ch & 15)), addr, (uint8_t)(value & 0x7F) };
            ok = send(msg, 3);
        }
        if (ok) sent_[s] = key;
    }
};

}
#endif

#ifndef ALOOP_CONTROLLER_TABLES_H
#define ALOOP_CONTROLLER_TABLES_H

#include "controller_rows.h"
#include "play_mode.h"

namespace aloop {

constexpr size_t kMaxProfileRows = 160;

struct RowTable {
    ProfileRow rows[kMaxProfileRows];
    size_t n;
    constexpr void add(const ProfileRow& r) { rows[n++] = r; }
};

template <typename RowStart>
constexpr void addGridBlock(RowTable& t, uint8_t type, int8_t ch, RowStart rowStart) {
    for (int r = 0; r < kApcRows; r++) {
        ProfileRow row = padRange(ch, rowStart(r), (uint8_t)(rowStart(r) + 7), (uint8_t)(r * kApcCols));
        row.inType = type;
        t.add(row);
    }
}

template <typename RowStart>
constexpr void addPerformRow(RowTable& t, uint8_t type, int8_t ch, RowStart rowStart, int r) {
    const uint8_t s = rowStart(r);
    ProfileRow p[8] = {
        padNote(ch, s, kApcBtnShift, Led::Rgb, cWhite),
        noteSustain(ch, (uint8_t)(s + 1)),
        padNote(ch, (uint8_t)(s + 2), kApcBtnClipRec, Led::Rgb, cRed),
        padNote(ch, (uint8_t)(s + 3), kApcBtnStopAllNote, Led::Rgb, cYellow),
        padNote(ch, (uint8_t)(s + 4), kApcBtnClearAllNote, Led::Rgb, cOrange),
        padNote(ch, (uint8_t)(s + 5), kApcLiveLedNote, Led::Rgb, cOff),
        octaveRow(kNoteOn, ch, (uint8_t)(s + 6), false),
        octaveRow(kNoteOn, ch, (uint8_t)(s + 7), true),
    };
    for (ProfileRow& row : p) { row.inType = type; t.add(row); }
}

template <typename RowStart>
constexpr void addEightByEight(RowTable& t, uint8_t type, int8_t ch, RowStart rowStart) {
    addGridBlock(t, type, ch, rowStart);
    addPerformRow(t, type, ch, rowStart, 5);
    for (int r = 6; r < 8; r++) {
        ProfileRow row = gridKeys(type, ch, rowStart(r), (uint8_t)(rowStart(r) + 7), (uint8_t)(kKeybedGridBase + (r - 6) * kKeybedRowInterval));
        t.add(row);
    }
}

constexpr uint8_t kSceneTargets[8] = { 82, 83, 84, 85, 86, kApcBtnStopAllNote, kApcBtnClearAllNote, kApcBtnClipRec };

constexpr uint8_t kAkaiMk2Palette[kColourCount] = { 0, 21, 5, 13, 45, 3, 53, 37, 9 };
constexpr uint8_t kAkaiMk1Palette[kColourCount] = { 0, 1, 3, 5, 0, 5, 3, 1, 5 };

constexpr LedStyle akaiMk1Style() {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kAkaiMk1Palette[i];
    s.rgbChannel = 0;
    s.blink = Blink::Software;
    s.singleOff = 0; s.singleOn = 1; s.singleBlink = 2; s.singleChannel = 0;
    return s;
}

constexpr LedStyle akaiMk2Style(int8_t solidChannel) {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kAkaiMk2Palette[i];
    s.rgbChannel = solidChannel;
    s.blink = Blink::Software;
    s.singleOff = 0; s.singleOn = 1; s.singleBlink = -1; s.singleChannel = 0;
    return s;
}

constexpr LedStyle noLeds() { return LedStyle{}; }

constexpr LedStyle apcRawStyle() { LedStyle s{}; s.proto = LedProto::ApcRaw; return s; }

constexpr RowTable buildApcMini() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(r * 8); });
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(64 + i), (uint8_t)(kApcTrackFirst + i), Led::Single));
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(82 + i), kSceneTargets[i], Led::Single));
    t.add(padNote(0, 98, kApcBtnShift, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(48 + i), apcKnob(i)));
    t.add(ccTo(0, 56, kApcFxSlot6));
    return t;
}
inline constexpr RowTable kApcMiniRows = buildApcMini();

constexpr RowTable buildApcMiniMk2() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(r * 8); });
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(100 + i), (uint8_t)(kApcTrackFirst + i), Led::Single));
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(112 + i), kSceneTargets[i], Led::Single));
    t.add(padNote(0, 122, kApcBtnShift, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(48 + i), apcKnob(i)));
    t.add(ccTo(0, 56, kApcFxSlot6));
    return t;
}
inline constexpr RowTable kApcMiniMk2Rows = buildApcMiniMk2();

constexpr RowTable buildApcKey25Mk2Control() {
    RowTable t{};
    addGridBlock(t, kNoteOn, 0, [](int r) { return (uint8_t)(r * 8); });
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(64 + i), (uint8_t)(kApcTrackFirst + i), Led::Single));
    for (int i = 0; i < 5; i++) t.add(padNote(0, (uint8_t)(82 + i), (uint8_t)(82 + i), Led::Single));
    t.add(padNote(0, kApcBtnStopAllNote, kApcBtnStopAllNote));
    t.add(padNote(0, kApcBtnClearAllNote, kApcBtnClearAllNote));
    t.add(padNote(0, kApcBtnClipRec, kApcBtnClipRec));
    t.add(padNote(0, kApcBtnShift, kApcBtnShift));
    for (int i = 0; i < 8; i++) t.add(relTo(0, (uint8_t)(48 + i), apcKnob(i), Xform::Relative2s));
    return t;
}
inline constexpr RowTable kApcKey25Mk2ControlRows = buildApcKey25Mk2Control();

constexpr ProfileRow kApcKey25Mk2KeysRows[] = {
    keys(0),
    ccSustain(0, kSustainCc),
};

constexpr uint8_t kApc40RecArm = 0x30;
constexpr uint8_t kApc40Solo = 0x31;
constexpr uint8_t kApc40Activator = 0x32;
constexpr uint8_t kApc40TrackSelect = 0x33;
constexpr uint8_t kApc40ClipStop = 0x34;
constexpr uint8_t kApc40CrossfadeAssign = 0x42;
constexpr uint8_t kApc40Pan = 0x57;
constexpr uint8_t kApc40Sends = 0x58;
constexpr uint8_t kApc40User = 0x59;
constexpr uint8_t kApc40Play = 0x5B;
constexpr uint8_t kApc40Record = 0x5D;
constexpr uint8_t kApc40BankRight = 0x60;
constexpr uint8_t kApc40BankLeft = 0x61;
constexpr uint8_t kApc40NudgeMinus = 0x64;
constexpr uint8_t kApc40NudgePlus = 0x65;
constexpr uint8_t kApc40Session = 0x66;
constexpr uint8_t kApc40TrackFaderCc = 7;
constexpr uint8_t kApc40MasterFaderCc = 14;
constexpr uint8_t kApc40CrossfaderCc = 15;
constexpr uint8_t kApc40KeyRows[4] = { kApc40RecArm, kApc40Solo, kApc40Activator, kApc40CrossfadeAssign };

constexpr LedStyle apc40Mk2Style() {
    LedStyle s = akaiMk2Style(0);
    s.singleChannel = -1;
    return s;
}

constexpr ProfileRow apc40Key(int track, uint8_t note, uint8_t key) {
    return rowOf(kNoteOn, (int8_t)track, note, note, kNoteOn, kApcKeybedChannel, key, true, Xform::Same, Led::Single, cOff, 0);
}

constexpr RowTable buildApc40Mk2() {
    RowTable t{};
    addGridBlock(t, kNoteOn, 0, [](int r) { return (uint8_t)(r * 8); });
    for (int i = 0; i < 5; i++) t.add(padNote(0, (uint8_t)(82 + i), (uint8_t)(82 + i), Led::Rgb, cOff));
    t.add(padNote(0, kApcBtnStopAllNote, kApcBtnStopAllNote, Led::None));
    for (int i = 0; i < 8; i++) t.add(padNote((int8_t)i, kApc40TrackSelect, (uint8_t)(kApcTrackFirst + i), Led::Single));
    t.add(padNote(0, kApc40ClipStop, kApcBtnShift, Led::Single));
    t.add(noteSustain(1, kApc40ClipStop, Led::Single, cOff));
    t.add(padNote(2, kApc40ClipStop, kApcBtnClipRec, Led::Single));
    t.add(padNote(3, kApc40ClipStop, kApcBtnStopAllNote, Led::Single));
    t.add(padNote(4, kApc40ClipStop, kApcBtnClearAllNote, Led::Single));
    t.add(padNote(5, kApc40ClipStop, (uint8_t)kApcLiveLedNote, Led::Single));
    t.add(octaveRow(kNoteOn, 6, kApc40ClipStop, false, Led::Single, cOff));
    t.add(octaveRow(kNoteOn, 7, kApc40ClipStop, true, Led::Single, cOff));
    for (int r = 0; r < 4; r++) for (int i = 0; i < 8; i++)
        t.add(apc40Key(i, kApc40KeyRows[r], (uint8_t)(kKeybedGridBase + r * kKeybedRowInterval + i)));
    t.add(padNote(0, kApcBtnShift, kApcBtnShift, Led::None));
    t.add(padNote(0, kApc40Play, kApcBtnClearAllNote, Led::Single));
    t.add(padNote(0, kApc40Record, kApcBtnClipRec, Led::Single));
    t.add(padNote(0, kApc40Session, (uint8_t)kApcBtnSampleRec, Led::Single));
    t.add(padNote(0, kApc40Pan, kApcBtnDubFx, Led::Single));
    t.add(padNote(0, kApc40Sends, kApcBtnBuild, Led::Single));
    t.add(padNote(0, kApc40User, kApcBtnCloud, Led::Single));
    t.add(padNote(0, kApc40NudgeMinus, kApcBtnHalfSpeed, Led::None));
    t.add(padNote(0, kApc40NudgePlus, kApcBtnDoubleSpeed, Led::None));
    t.add(octaveRow(kNoteOn, 0, kApc40BankLeft, false, Led::Single, cOff));
    t.add(octaveRow(kNoteOn, 0, kApc40BankRight, true, Led::Single, cOff));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(48 + i), apcKnob(i)));
    for (int i = 0; i < 8; i++) t.add(ccTo((int8_t)i, kApc40TrackFaderCc, fxSlot(i)));
    t.add(ccTo(0, kApc40MasterFaderCc, kApcLpSlopeCc));
    t.add(ccTo(0, kApc40CrossfaderCc, kApcAbsolutePitchCc));
    t.add(ccSustain(kAnyChannel, kSustainCc));
    return t;
}
inline constexpr RowTable kApc40Mk2Rows = buildApc40Mk2();
constexpr uint8_t kApc40Mk2Init[] = { 0xF0, 0x47, 0x7F, 0x29, 0x60, 0x00, 0x04, 0x41, 0x01, 0x00, 0x00, 0xF7 };
constexpr uint8_t kApc40Mk2Exit[] = { 0xF0, 0x47, 0x7F, 0x29, 0x60, 0x00, 0x04, 0x40, 0x01, 0x00, 0x00, 0xF7 };

constexpr uint8_t kMpkPadsChannel = 9;
constexpr uint8_t kMpkKeysChannel = 0;
constexpr uint8_t kMpkKnobFirstCc = 70;
constexpr uint8_t kMpkModulationCc = 1;
constexpr uint8_t kMpkPadBankA[8] = { 36, 37, 38, 39, 40, 41, 42, 43 };
constexpr uint8_t kMpkPadBankB[8] = { 44, 45, 46, 47, 48, 49, 50, 51 };
constexpr uint8_t kMpkBankBApcNotes[8] = {
    kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud, kApcBtnShift,
    kApcBtnStopAll, kApcBtnPlay, kApcLiveLedNote, kApcQuantModePadNote,
};
constexpr uint8_t mpkPadApcNote(int pad) { return pad < 8 ? apcLooper(pad) : kMpkBankBApcNotes[pad - 8]; }
constexpr uint8_t mpkPadNote(int pad) { return pad < 8 ? kMpkPadBankA[pad] : kMpkPadBankB[pad - 8]; }

constexpr RowTable buildMpkMiniMk3() {
    RowTable t{};
    t.add(keys(kMpkKeysChannel));
    for (int pad = 0; pad < 16; pad++) t.add(padVel(kMpkPadsChannel, mpkPadNote(pad), mpkPadApcNote(pad), Led::None));
    for (int k = 0; k < 8; k++) t.add(ccTo(kAnyChannel, (uint8_t)(kMpkKnobFirstCc + k), fxSlot(k)));
    t.add(bendTo(kAnyChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, kMpkModulationCc, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMpkMiniMk3Rows = buildMpkMiniMk3();

constexpr RowTable buildMpkMiniPlay() {
    RowTable t{};
    t.add(keys(0));
    for (int k = 0; k < 8; k++) t.add(ccTo(kAnyChannel, (uint8_t)(70 + k), fxSlot(k)));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMpkMiniPlayRows = buildMpkMiniPlay();

constexpr RowTable buildMpkMiniMk2() {
    RowTable t{};
    t.add(keys(0));
    for (int k = 0; k < 8; k++) t.add(ccTo(kAnyChannel, (uint8_t)(1 + k), fxSlot(k)));
    t.add(bendTo(kAnyChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMpkMiniMk2Rows = buildMpkMiniMk2();

constexpr void addFourByFourLoopers(RowTable& t, int8_t ch, uint8_t firstNote, int firstLooper) {
    for (int r = 0; r < 4; r++) {
        const int looper = firstLooper + r * 4;
        if (looper >= kLooperCount) break;
        t.add(padRange(ch, (uint8_t)(firstNote + r * 4), (uint8_t)(firstNote + r * 4 + 3), apcLooper(looper), Led::None));
    }
}

constexpr RowTable buildMpd218() {
    RowTable t{};
    addFourByFourLoopers(t, 9, 36, 0);
    for (int i = 0; i < 4; i++) t.add(padVel(9, (uint8_t)(52 + i), apcLooper(16 + i), Led::None));
    t.add(padNote(9, 56, kApcBtnShift, Led::None));
    t.add(noteSustain(9, 57, Led::None));
    t.add(padNote(9, 58, kApcBtnStopAllNote, Led::None));
    t.add(padNote(9, 59, kApcBtnClearAllNote, Led::None));
    for (int i = 0; i < 4; i++) t.add(padNote(9, (uint8_t)(60 + i), (uint8_t)(82 + i), Led::None));
    t.add(padNote(9, 64, kApcBtnDubFx, Led::None));
    t.add(padNote(9, 65, kApcBtnBuild, Led::None));
    t.add(padNote(9, 66, kApcBtnCloud, Led::None));
    t.add(padNote(9, 67, kApcLiveLedNote, Led::None));
    for (int i = 0; i < kPresetCount; i++) t.add(padNote(9, (uint8_t)(68 + i), apcPreset(i), Led::None));
    t.add(padNote(9, 78, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(padNote(9, 79, (uint8_t)kApcInputRoutePadNotes[0], Led::None));
    t.add(padNote(9, 80, (uint8_t)kApcInputRoutePadNotes[1], Led::None));
    t.add(padNote(9, 81, (uint8_t)kApcPadAutomation, Led::None));
    t.add(padNote(9, 82, kApcBtnHalfSpeed, Led::None));
    t.add(padNote(9, 83, kApcBtnDoubleSpeed, Led::None));
    const uint8_t knobsA[6] = { 3, 9, 12, 13, 14, 15 };
    for (int i = 0; i < 6; i++) t.add(ccTo(0, knobsA[i], fxSlot(i)));
    t.add(ccTo(0, 16, fxSlot(6)));
    t.add(ccTo(0, 17, fxSlot(7)));
    t.add(ccTo(0, 18, kApcAbsolutePitchCc));
    t.add(ccTo(0, 19, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kMpd218Rows = buildMpd218();

enum Smk37Page : uint8_t { kSmk37Drums = 1, kSmk37Loopers, kSmk37Perform, kSmk37Arrange, kSmk37Sound, kSmk37PageEnd };
constexpr uint8_t kSmk37Pages = kSmk37PageEnd - 1;
constexpr int8_t kSmk37KeysChannel = 0;
constexpr int8_t kSmk37KnobsChannel = 5;
constexpr int8_t kSmk37PadsChannel = 9;
constexpr uint8_t kSmk37KnobFirstCc = 48;
constexpr uint8_t kSmk37Fader2Cc = 65;
constexpr uint8_t kSmk37Fader3Cc = 66;
constexpr uint8_t kSmk37Fader4Cc = 67;
constexpr int kSmk37PadCount = 16;
constexpr int kSmk37FirstDrumKey = 48;
constexpr uint8_t kSmk37PadNotes[kSmk37PadCount] = { 36, 37, 38, 39, 44, 45, 46, 47, 40, 41, 42, 43, 48, 49, 50, 51 };
constexpr uint8_t kSmk37PadActions[kSmk37PageEnd - kSmk37Perform][kSmk37PadCount] = {
    { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), kApcBtnStopAllNote, kApcLiveLedNote, kApcBtnClearAllNote, kApcBtnShift,
      kApcBtnMicrorepeatFirst, kApcBtnMicrorepeatFirst + 1, kApcBtnMicrorepeatFirst + 2, kApcBtnMicrorepeatFirst + 3, kApcBtnMicrorepeatFirst + 4,
      kApcBtnHalfSpeed, kApcBtnDoubleSpeed, kApcBtnRec },
    { apcPreset(0), apcPreset(2), apcPreset(4), apcPreset(6), apcPreset(8), kApcBtnSampleRec, kApcBtnClearAllNote, kApcBtnShift,
      apcPreset(1), apcPreset(3), apcPreset(5), apcPreset(7), apcPreset(9), kApcBtnDrumRec, kApcTapTempoNote, kApcReceiverTransportNote },
    { kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud, kApcPadAutomation, kApcBtnStopAllNote, kApcQuantModePadNote, kApcBtnClearAllNote, kApcBtnShift,
      kApcPlayModePadNote, kApcParametersPadNote, (uint8_t)kApcInputRoutePadNotes[0], (uint8_t)kApcInputRoutePadNotes[1],
      (uint8_t)kApcBeatPadNotes[0], (uint8_t)kApcBeatPadNotes[1], (uint8_t)kApcBeatPadNotes[2], (uint8_t)kApcBeatPadNotes[3] },
};

constexpr RowTable buildSmk37() {
    RowTable t{};
    t.add(keys(kSmk37KeysChannel));
    for (int pad = 0; pad < kSmk37PadCount; pad++) {
        const uint8_t note = kSmk37PadNotes[pad];
        t.add(keys(kSmk37PadsChannel, note, note, (uint8_t)(kSmk37FirstDrumKey + pad), Led::None, kSmk37Drums));
        t.add(padVel(kSmk37PadsChannel, note, apcLooper(pad), Led::None, cOff, kSmk37Loopers));
        for (int page = kSmk37Perform; page < kSmk37PageEnd; page++)
            t.add(padNote(kSmk37PadsChannel, note, kSmk37PadActions[page - kSmk37Perform][pad], Led::None, cOff, (uint8_t)page));
    }
    for (int k = 0; k < 8; k++) t.add(ccTo(kSmk37KnobsChannel, (uint8_t)(kSmk37KnobFirstCc + k), fxSlot(k)));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    t.add(ccTo(kSmk37KeysChannel, kSmk37Fader2Cc, kApcSynthModulationCc));
    t.add(ccTo(kSmk37KeysChannel, kSmk37Fader3Cc, kApcLpSlopeCc));
    t.add(pageFader(kSmk37KeysChannel, kSmk37Fader4Cc, kSmk37Pages));
    t.add(bendTo(kAnyChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, 1, kApcSynthModulationCc));
    return t;
}
inline constexpr RowTable kSmk37Rows = buildSmk37();

enum Smk37OpenPads : uint8_t { kSmk37OpenLoopers, kSmk37OpenPerform, kSmk37OpenArrange, kSmk37OpenPadTracks };
constexpr int8_t kSmk37OpenKeysChannel = 4;
constexpr int8_t kSmk37OpenPadChannels[kSmk37OpenPadTracks] = { 9, 6, 5 };
constexpr int kSmk37OpenFaderCount = 4;
constexpr int8_t kSmk37OpenFaderChannels[kSmk37OpenFaderCount] = { 4, 5, 6, 9 };
constexpr uint8_t kSmk37OpenFirstPadNote = 48;
constexpr uint8_t kSmk37OpenFirstSoundPadNote = kSmk37OpenFirstPadNote + 2 * 12;
constexpr uint8_t kSmk37OpenTrackVolumeCc = 7;

constexpr RowTable buildSmk37Open() {
    RowTable t{};
    t.add(keys(kSmk37OpenKeysChannel));
    for (int pad = 0; pad < kSmk37PadCount; pad++) {
        const uint8_t note = (uint8_t)(kSmk37OpenFirstPadNote + pad);
        t.add(padVel(kSmk37OpenPadChannels[kSmk37OpenLoopers], note, apcLooper(pad), Led::None));
        t.add(padNote(kSmk37OpenPadChannels[kSmk37OpenPerform], note, kSmk37PadActions[kSmk37Perform - kSmk37Perform][pad], Led::None));
        t.add(padNote(kSmk37OpenPadChannels[kSmk37OpenArrange], note, kSmk37PadActions[kSmk37Arrange - kSmk37Perform][pad], Led::None));
        for (const int8_t channel : kSmk37OpenPadChannels)
            t.add(padNote(channel, (uint8_t)(kSmk37OpenFirstSoundPadNote + pad), kSmk37PadActions[kSmk37Sound - kSmk37Perform][pad], Led::None));
    }
    for (int k = 0; k < kSmk37OpenFaderCount; k++) t.add(ccTo(kSmk37OpenFaderChannels[k], kSmk37OpenTrackVolumeCc, fxSlot(k)));
    t.add(ccTo(kSmk37OpenKeysChannel, kSustainCc, kSustainCc));
    t.add(bendTo(kSmk37OpenKeysChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kSmk37OpenKeysChannel, 1, kApcSynthModulationCc));
    return t;
}
inline constexpr RowTable kSmk37OpenRows = buildSmk37Open();

enum SmkSynthPage : uint8_t { kSmkSynthLoopers = 1, kSmkSynthPerform, kSmkSynthArrange, kSmkSynthSound, kSmkSynthPageEnd };
constexpr int8_t kSmkSynthMainChannel = 0;
constexpr int8_t kSmkSynthPadsChannel = 9;
constexpr uint8_t kSmkSynthFirstPadNote = 36;
constexpr uint8_t kSmkSynthKnobFirstCc = 70;
constexpr uint8_t kSmkSynthFader1Cc = 20;
constexpr uint8_t kSmkSynthFader2Cc = 21;
constexpr uint8_t kSmkSynthFader3Cc = 22;
constexpr uint8_t kSmkSynthFader4Cc = 23;
enum SmkSynthButtonCc : uint8_t { kSmkSynthScale = 85, kSmkSynthChord = 86, kSmkSynthLeft = 110, kSmkSynthRight = 111, kSmkSynthSeq = 112,
                                  kSmkSynthFx = 113, kSmkSynthPlay = 115, kSmkSynthRec = 117, kSmkSynthArp = 118, kSmkSynthRepeat = 119 };

constexpr RowTable buildSmkSynth() {
    RowTable t{};
    t.add(keys(kSmkSynthMainChannel));
    for (int pad = 0; pad < kSmk37PadCount; pad++) {
        const uint8_t note = (uint8_t)(kSmkSynthFirstPadNote + pad);
        t.add(padVel(kSmkSynthPadsChannel, note, apcLooper(pad), Led::None, cOff, kSmkSynthLoopers));
        for (int page = kSmkSynthPerform; page < kSmkSynthPageEnd; page++)
            t.add(padNote(kSmkSynthPadsChannel, note, kSmk37PadActions[page - kSmkSynthPerform][pad], Led::None, cOff, (uint8_t)page));
    }
    t.add(pageWhileHeld(kSmkSynthMainChannel, kSmkSynthRepeat, kSmkSynthPerform));
    t.add(pageWhileHeld(kSmkSynthMainChannel, kSmkSynthSeq, kSmkSynthArrange));
    t.add(pageWhileHeld(kSmkSynthMainChannel, kSmkSynthFx, kSmkSynthSound));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthChord, kApcBtnShift, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthArp, kApcLiveLedNote, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthScale, kApcBtnDrumRec, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthRec, kApcBtnSampleRec, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthPlay, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthLeft, kApcTapTempoNote, Led::None));
    t.add(ccPad(kSmkSynthMainChannel, kSmkSynthRight, kApcReceiverTransportNote, Led::None));
    for (int k = 0; k < 8; k++) t.add(relTo(kSmkSynthMainChannel, (uint8_t)(kSmkSynthKnobFirstCc + k), (uint8_t)(kApcDialTurnFirstCc + k), Xform::EndlessAbsolute));
    t.add(ccTo(kSmkSynthMainChannel, kSmkSynthFader1Cc, kApcLpSlopeCc));
    t.add(ccTo(kSmkSynthMainChannel, kSmkSynthFader2Cc, kApcSynthModulationCc));
    t.add(ccTo(kSmkSynthMainChannel, kSmkSynthFader3Cc, kApcTouchedLoopVolumeCc));
    t.add(ccTo(kSmkSynthMainChannel, kSmkSynthFader4Cc, kApcAllLoopsVolumeCc));
    t.add(ccTo(kSmkSynthMainChannel, kSustainCc, kSustainCc));
    t.add(bendTo(kSmkSynthMainChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kSmkSynthMainChannel, 1, kApcSynthModulationCc));
    return t;
}
inline constexpr RowTable kSmkSynthRows = buildSmkSynth();

enum SmkDeePadPage : uint8_t { kSmkDeePerform = 1, kSmkDeeArrange, kSmkDeeSound, kSmkDeePageEnd };
constexpr int8_t kSmkDeeControlsChannel = 0;
constexpr int8_t kSmkDeePadsChannel = 9;
constexpr uint8_t kSmkDeeBankAPadNote = 36;
constexpr uint8_t kSmkDeeBankBPadNote = 52;
constexpr uint8_t kSmkDeeKnobFirstCc = 20;
constexpr uint8_t kSmkDeeFaderFirstCc = 70;
constexpr int kSmkDeeKnobs = 16;
constexpr int kSmkDeeFadersInABank = 4;
constexpr int kSmkDeeSlopeFader = 0;
constexpr int kSmkDeeAllLoopsFader = 1;
constexpr int kSmkDeeTouchedLoopFader = 2;
constexpr int kSmkDeePageFader = 3;
constexpr int kSmkDeePatternPad = 4;

constexpr uint8_t smkDeeBankBAction(int page, int pad) {
    return page == kSmkDeeSound && pad == kSmkDeePatternPad ? kApcKeyboardPatternNote : kSmk37PadActions[page - kSmkDeePerform][pad];
}

constexpr int smkDeePlaceFromBottomLeft(int pad) { return (pad + kSmk37PadCount / 2) % kSmk37PadCount; }

constexpr RowTable buildSmkDee() {
    RowTable t{};
    for (int pad = 0; pad < kSmk37PadCount; pad++) {
        t.add(padVel(kSmkDeePadsChannel, (uint8_t)(kSmkDeeBankAPadNote + pad), apcLooper(smkDeePlaceFromBottomLeft(pad)), Led::None));
        for (int page = kSmkDeePerform; page < kSmkDeePageEnd; page++)
            t.add(padNote(kSmkDeePadsChannel, (uint8_t)(kSmkDeeBankBPadNote + pad), smkDeeBankBAction(page, smkDeePlaceFromBottomLeft(pad)), Led::None, cOff, (uint8_t)page));
    }
    for (int8_t channel = 0; channel < 16; channel++) if (channel != kSmkDeePadsChannel) t.add(keys(channel));
    for (int k = 0; k < kSmkDeeKnobs; k++) t.add(relTo(kSmkDeeControlsChannel, (uint8_t)(kSmkDeeKnobFirstCc + k), (uint8_t)(k < kFxKnobCount ? kApcPlayedDialTurnFirstCc + k : kApcStationDialTurnFirstCc + k - kFxKnobCount), Xform::EndlessAbsolute));
    for (int bank = 0; bank < 2; bank++) {
        const uint8_t first = (uint8_t)(kSmkDeeFaderFirstCc + bank * kSmkDeeFadersInABank);
        t.add(ccTo(kSmkDeeControlsChannel, (uint8_t)(first + kSmkDeeSlopeFader), kApcLpSlopeCc));
        t.add(ccTo(kSmkDeeControlsChannel, (uint8_t)(first + kSmkDeeAllLoopsFader), kApcAllLoopsVolumeCc));
        t.add(ccTo(kSmkDeeControlsChannel, (uint8_t)(first + kSmkDeeTouchedLoopFader), kApcTouchedLoopVolumeCc));
        t.add(pageFader(kSmkDeeControlsChannel, (uint8_t)(first + kSmkDeePageFader), kSmkDeePageEnd - 1));
    }
    t.add(bendTo(kAnyChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, 1, kApcSynthModulationCc));
    return t;
}
inline constexpr RowTable kSmkDeeRows = buildSmkDee();

constexpr int8_t kLinkedPadsChannel = 9;
constexpr int8_t kLinkedKeysChannel = 12;
constexpr uint8_t kLinkedLoopFirstNote = 36;
constexpr int kLinkedLoopPads = 16;

constexpr RowTable buildLinkedKeyboard() {
    RowTable t{};
    for (int loop = 0; loop < kLinkedLoopPads; loop++) t.add(padVel(kLinkedPadsChannel, (uint8_t)(kLinkedLoopFirstNote + loop), apcLooper(loop), Led::None));
    t.add(keys(kLinkedKeysChannel));
    t.add(bendTo(kLinkedKeysChannel, kApcAbsolutePitchCc));
    t.add(ccTo(kLinkedKeysChannel, 1, kApcSynthModulationCc));
    t.add(ccTo(kLinkedKeysChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kLinkedKeyboardRows = buildLinkedKeyboard();

constexpr RowTable buildLpd8() {
    RowTable t{};
    t.add(padRange(0, 36, 39, apcLooper(0), Led::None));
    t.add(padRange(0, 40, 43, apcLooper(4), Led::None));
    for (int k = 0; k < 8; k++) t.add(ccTo(0, (uint8_t)(1 + k), fxSlot(k)));
    return t;
}
inline constexpr RowTable kLpd8Rows = buildLpd8();

constexpr RowTable buildLpd8Mk2() {
    RowTable t{};
    t.add(padRange(9, 36, 39, apcLooper(0), Led::None));
    t.add(padRange(9, 40, 43, apcLooper(4), Led::None));
    t.add(ccPad(9, 12, kApcBtnShift, Led::None));
    t.add(ccSustain(9, 13));
    t.add(ccPad(9, 14, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(9, 15, kApcBtnClearAllNote, Led::None));
    t.add(ccPad(9, 16, kApcBtnDubFx, Led::None));
    t.add(ccPad(9, 17, kApcBtnBuild, Led::None));
    t.add(ccPad(9, 18, kApcBtnCloud, Led::None));
    t.add(ccPad(9, 19, kApcLiveLedNote, Led::None));
    for (int k = 0; k < 8; k++) t.add(ccTo(0, (uint8_t)(70 + k), fxSlot(k)));
    return t;
}
inline constexpr RowTable kLpd8Mk2Rows = buildLpd8Mk2();


constexpr uint8_t kNovationPalette[kColourCount] = { 0, 21, 5, 13, 45, 3, 81, 33, 9 };
constexpr uint8_t kNovationBicolour[kColourCount] = { 12, 60, 15, 62, 28, 63, 13, 29, 63 };

constexpr LedStyle novationRgbStyle() {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kNovationPalette[i];
    s.rgbChannel = 0;
    s.blink = Blink::LaunchpadFlash;
    s.blinkChannel = 1;
    s.singleOff = 0; s.singleOn = 3; s.singleBlink = -1; s.singleChannel = 0;
    return s;
}

constexpr LedStyle novationSoftBlinkStyle() {
    LedStyle s = novationRgbStyle();
    s.blink = Blink::Software;
    return s;
}

constexpr LedStyle novationBicolourStyle(int8_t channel) {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kNovationBicolour[i];
    s.rgbChannel = channel;
    s.blink = Blink::Software;
    s.singleOff = 12; s.singleOn = 127; s.singleBlink = -1; s.singleChannel = channel;
    return s;
}

constexpr void addLaunchpadSideAndTop(RowTable& t, uint8_t topType, uint8_t topFirst, uint8_t sideType, uint8_t sideTop, int sideStep) {
    for (int i = 0; i < 8; i++) {
        ProfileRow top = ccPad(0, (uint8_t)(topFirst + i), (uint8_t)(kApcTrackFirst + i));
        top.inType = topType;
        t.add(top);
    }
    for (int i = 0; i < 8; i++) {
        ProfileRow side = ccPad(0, (uint8_t)(sideTop + i * sideStep), kSceneTargets[i]);
        side.inType = sideType;
        t.add(side);
    }
}

constexpr RowTable buildLaunchpadMk1() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)((7 - r) * 16); });
    addLaunchpadSideAndTop(t, kControlChange, 104, kNoteOn, 8, 16);
    return t;
}
inline constexpr RowTable kLaunchpadMk1Rows = buildLaunchpadMk1();
constexpr uint8_t kLaunchpadMk1Reset[] = { 0xB0, 0x00, 0x00 };

constexpr RowTable buildLaunchpadMk2() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(11 + 10 * r); });
    addLaunchpadSideAndTop(t, kControlChange, 104, kNoteOn, 89, -10);
    return t;
}
inline constexpr RowTable kLaunchpadMk2Rows = buildLaunchpadMk2();
constexpr uint8_t kLaunchpadMk2Init[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x18, 0x22, 0x00, 0xF7 };
constexpr uint8_t kLaunchpadMk2Exit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x18, 0x0E, 0x00, 0xF7 };

constexpr RowTable buildLaunchpadX() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(11 + 10 * r); });
    addLaunchpadSideAndTop(t, kControlChange, 91, kControlChange, 89, -10);
    return t;
}
inline constexpr RowTable kLaunchpadXRows = buildLaunchpadX();
constexpr uint8_t kLaunchpadXInit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x10, 0x00, 0xF7, 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x0E, 0x01, 0xF7 };
constexpr uint8_t kLaunchpadXExit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0C, 0x0E, 0x00, 0xF7 };
constexpr uint8_t kLaunchpadMiniMk3Init[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0D, 0x10, 0x00, 0xF7, 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0D, 0x0E, 0x01, 0xF7 };
constexpr uint8_t kLaunchpadMiniMk3Exit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0D, 0x0E, 0x00, 0xF7 };

constexpr void addLaunchpadProLeftColumn(RowTable& t) {
    const uint8_t targets[8] = { kApcBtnShift, 0, kApcBtnClipRec, kApcBtnStopAllNote, kApcBtnClearAllNote, (uint8_t)kApcLiveLedNote, kApcBtnHalfSpeed, kApcBtnDoubleSpeed };
    for (int i = 0; i < 8; i++) {
        const uint8_t cc = (uint8_t)(80 - 10 * i);
        if (i == 1) t.add(ccSustain(0, cc, Led::Rgb));
        else t.add(ccPad(0, cc, targets[i], Led::Rgb, i == 0 ? cWhite : cOff));
    }
}

constexpr RowTable buildLaunchpadPro() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(11 + 10 * r); });
    addLaunchpadSideAndTop(t, kControlChange, 91, kControlChange, 89, -10);
    addLaunchpadProLeftColumn(t);
    return t;
}
inline constexpr RowTable kLaunchpadProRows = buildLaunchpadPro();
constexpr uint8_t kLaunchpadProInit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x10, 0x21, 0x01, 0xF7, 0xF0, 0x00, 0x20, 0x29, 0x02, 0x10, 0x2C, 0x03, 0xF7 };
constexpr uint8_t kLaunchpadProExit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x10, 0x2C, 0x00, 0xF7 };

constexpr RowTable buildLaunchpadProMk3() {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(11 + 10 * r); });
    addLaunchpadSideAndTop(t, kControlChange, 91, kControlChange, 89, -10);
    t.add(ccPad(0, 90, kApcBtnShift, Led::Rgb, cWhite));
    addLaunchpadProLeftColumn(t);
    return t;
}
inline constexpr RowTable kLaunchpadProMk3Rows = buildLaunchpadProMk3();
constexpr uint8_t kLaunchpadProMk3Init[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x10, 0x00, 0xF7, 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x0E, 0x01, 0xF7 };
constexpr uint8_t kLaunchpadProMk3Exit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x0E, 0x00, 0xF7 };

constexpr void addSixteenPadPages(RowTable& t, int8_t ch, uint8_t bottomFirst, uint8_t topFirst, Led led) {
    t.add(padRange(ch, bottomFirst, (uint8_t)(bottomFirst + 3), apcLooper(0), led, 1));
    t.add(padRange(ch, (uint8_t)(bottomFirst + 4), (uint8_t)(bottomFirst + 7), apcLooper(4), led, 1));
    t.add(padRange(ch, topFirst, (uint8_t)(topFirst + 3), apcLooper(8), led, 1));
    t.add(padRange(ch, (uint8_t)(topFirst + 4), (uint8_t)(topFirst + 7), apcLooper(12), led, 1));
    t.add(padRange(ch, bottomFirst, (uint8_t)(bottomFirst + 3), apcLooper(16), led, 2));
    t.add(padNote(ch, (uint8_t)(bottomFirst + 4), (uint8_t)kApcLiveLedNote, led, cOff, 2));
    t.add(padNote(ch, (uint8_t)(bottomFirst + 5), kApcBtnDubFx, led, cGreen, 2));
    t.add(padNote(ch, (uint8_t)(bottomFirst + 6), kApcBtnBuild, led, cGreen, 2));
    t.add(padNote(ch, (uint8_t)(bottomFirst + 7), kApcBtnCloud, led, cGreen, 2));
    t.add(noteSustain(ch, topFirst, led, cPurple, 2));
    t.add(padNote(ch, (uint8_t)(topFirst + 1), kApcBtnClipRec, led, cRed, 2));
    t.add(padNote(ch, (uint8_t)(topFirst + 2), kApcBtnStopAllNote, led, cYellow, 2));
    t.add(padNote(ch, (uint8_t)(topFirst + 3), kApcBtnClearAllNote, led, cOrange, 2));
    for (int i = 0; i < 4; i++) t.add(padNote(ch, (uint8_t)(topFirst + 4 + i), (uint8_t)(82 + i), led, cCyan, 2));
}

constexpr RowTable buildLaunchkeyMk3Daw(bool faders) {
    RowTable t{};
    addSixteenPadPages(t, 0, 112, 96, Led::Rgb);
    t.add(pageRow(kControlChange, 0, 104, 0, Led::None));
    t.add(ccPad(0, 108, kApcBtnShift, Led::None));
    t.add(ccPad(0, 105, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 116, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 117, kApcBtnClipRec, Led::None));
    t.add(ccPad(kAnyChannel, 75, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(ccPad(kAnyChannel, 103, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(kAnyChannel, 102, kApcBtnDoubleSpeed, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(21 + i), apcKnob(i)));
    if (faders) {
        for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(53 + i), fxSlot(i)));
        t.add(ccTo(15, 61, kApcFxSlot6));
    }
    return t;
}
inline constexpr RowTable kLaunchkeyMiniMk3DawRows = buildLaunchkeyMk3Daw(false);
inline constexpr RowTable kLaunchkeyMk3DawRows = buildLaunchkeyMk3Daw(true);
constexpr uint8_t kLaunchkeyDawOn[] = { 0x9F, 0x0C, 0x7F };
constexpr uint8_t kLaunchkeyDawOff[] = { 0x9F, 0x0C, 0x00 };

constexpr RowTable buildLaunchkeyMk4Daw(bool mini) {
    RowTable t{};
    addSixteenPadPages(t, 0, 112, 96, Led::Rgb);
    t.add(pageRow(kControlChange, 0, 104, 0, Led::None));
    t.add(pageRow(kControlChange, 0, 106, 1, Led::None));
    t.add(pageRow(kControlChange, 0, 107, 2, Led::None));
    t.add(ccPad(kAnyChannel, 63, kApcBtnShift, Led::None));
    t.add(ccPad(0, 105, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 117, kApcBtnClipRec, Led::None));
    t.add(ccPad(kAnyChannel, 103, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(kAnyChannel, 102, kApcBtnDoubleSpeed, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(21 + i), apcKnob(i)));
    if (!mini) {
        t.add(ccPad(kAnyChannel, 116, kApcBtnStopAllNote, Led::None));
        t.add(ccPad(kAnyChannel, 75, (uint8_t)kApcQuantModePadNote, Led::None));
        t.add(ccPad(kAnyChannel, 118, (uint8_t)kApcPadAutomation, Led::None));
        for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(5 + i), fxSlot(i)));
        t.add(ccTo(15, 13, kApcFxSlot6));
    }
    return t;
}
inline constexpr RowTable kLaunchkeyMiniMk4DawRows = buildLaunchkeyMk4Daw(true);
inline constexpr RowTable kLaunchkeyMk4DawRows = buildLaunchkeyMk4Daw(false);

constexpr uint8_t kLaunchkeyMk2Channel = 15;
constexpr uint8_t kLaunchkeyMk2PadsBottom = 112;
constexpr uint8_t kLaunchkeyMk2PadsTop = 96;
constexpr uint8_t kLaunchkeyMk2PageButton = 104;
constexpr uint8_t kLaunchkeyMk2ShiftButton = 120;
constexpr uint8_t kLaunchkeyMk2PotFirst = 21;
constexpr uint8_t kLaunchkeyMk2FaderFirst = 41;
constexpr uint8_t kLaunchkeyMk2FaderButtonFirst = 51;
constexpr uint8_t kLaunchkeyMk2MasterFaderCc = 7;
constexpr uint8_t kLaunchkeyMk2TrackLeft = 102;
constexpr uint8_t kLaunchkeyMk2TrackRight = 103;
constexpr uint8_t kLaunchkeyMk2Rewind = 112;
constexpr uint8_t kLaunchkeyMk2Forward = 113;
constexpr uint8_t kLaunchkeyMk2Stop = 114;
constexpr uint8_t kLaunchkeyMk2Play = 115;
constexpr uint8_t kLaunchkeyMk2Loop = 116;
constexpr uint8_t kLaunchkeyMk2Record = 117;

constexpr RowTable buildLaunchkeyMk2InControl() {
    RowTable t{};
    const int8_t ch = (int8_t)kLaunchkeyMk2Channel;
    const uint8_t bot = kLaunchkeyMk2PadsBottom, top = kLaunchkeyMk2PadsTop;
    t.add(padRange(ch, bot, (uint8_t)(bot + 3), apcLooper(0), Led::Rgb, 1));
    t.add(padRange(ch, (uint8_t)(bot + 4), (uint8_t)(bot + 7), apcLooper(4), Led::Rgb, 1));
    t.add(padRange(ch, top, (uint8_t)(top + 3), apcLooper(8), Led::Rgb, 1));
    t.add(padRange(ch, (uint8_t)(top + 4), (uint8_t)(top + 7), apcLooper(12), Led::Rgb, 1));
    t.add(padRange(ch, bot, (uint8_t)(bot + 3), apcLooper(16), Led::Rgb, 2));
    t.add(padNote(ch, (uint8_t)(bot + 4), (uint8_t)kApcLiveLedNote, Led::Rgb, cOff, 2));
    t.add(padNote(ch, (uint8_t)(bot + 5), kApcBtnDubFx, Led::Rgb, cGreen, 2));
    t.add(padNote(ch, (uint8_t)(bot + 6), kApcBtnBuild, Led::Rgb, cGreen, 2));
    t.add(padNote(ch, (uint8_t)(bot + 7), kApcBtnCloud, Led::Rgb, cGreen, 2));
    t.add(padNote(ch, top, (uint8_t)kApcBtnSampleRec, Led::Rgb, cRed, 2));
    t.add(padNote(ch, (uint8_t)(top + 1), (uint8_t)kApcBtnDrumRec, Led::Rgb, cOrange, 2));
    for (int i = 0; i < 5; i++) t.add(padNote(ch, (uint8_t)(top + 2 + i), (uint8_t)(82 + i), Led::Rgb, cCyan, 2));
    for (int i = 0; i < 8; i++) t.add(padNote(ch, (uint8_t)(bot + i), apcPreset(i), Led::Rgb, cOff, 3));
    t.add(padNote(ch, top, apcPreset(8), Led::Rgb, cOff, 3));
    t.add(padNote(ch, (uint8_t)(top + 1), apcPreset(9), Led::Rgb, cOff, 3));
    t.add(padNote(ch, (uint8_t)(top + 2), (uint8_t)kApcInputRoutePadNotes[0], Led::Rgb, cOff, 3));
    t.add(padNote(ch, (uint8_t)(top + 3), (uint8_t)kApcInputRoutePadNotes[1], Led::Rgb, cOff, 3));
    for (int i = 0; i < 4; i++) t.add(padNote(ch, (uint8_t)(top + 4 + i), (uint8_t)kApcBeatPadNotes[i], Led::Rgb, cOff, 3));
    t.add(rowOf(kNoteOn, ch, kLaunchkeyMk2PageButton, kLaunchkeyMk2PageButton, kNoteOn, 0, 0, true, Xform::PageNext, Led::Rgb, cCyan, 0));
    t.add(padNote(ch, kLaunchkeyMk2ShiftButton, kApcBtnShift, Led::Rgb, cWhite));
    for (int i = 0; i < 8; i++) t.add(ccTo(ch, (uint8_t)(kLaunchkeyMk2PotFirst + i), apcKnob(i)));
    for (int i = 0; i < 8; i++) t.add(ccTo(ch, (uint8_t)(kLaunchkeyMk2FaderFirst + i), fxSlot(i)));
    t.add(ccTo(kAnyChannel, kLaunchkeyMk2MasterFaderCc, kApcLpSlopeCc));
    for (int i = 0; i < 8; i++) t.add(ccPad(ch, (uint8_t)(kLaunchkeyMk2FaderButtonFirst + i), (uint8_t)(kApcTrackFirst + i), Led::Single));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2TrackLeft, (uint8_t)kApcPadAutomation, Led::None));
    t.add(ccSustain(kAnyChannel, kLaunchkeyMk2TrackRight));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Rewind, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Forward, kApcBtnDoubleSpeed, Led::None));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Stop, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Play, kApcBtnClearAllNote, Led::None));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Loop, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(ccPad(kAnyChannel, kLaunchkeyMk2Record, kApcBtnClipRec, Led::None));
    return t;
}
inline constexpr RowTable kLaunchkeyMk2Rows = buildLaunchkeyMk2InControl();

constexpr LedStyle launchkeyMk2Style() {
    LedStyle s = novationSoftBlinkStyle();
    s.rgbChannel = (int8_t)kLaunchkeyMk2Channel;
    s.singleChannel = (int8_t)kLaunchkeyMk2Channel;
    s.singleOn = 127;
    return s;
}

constexpr RowTable buildLaunchkeyMiniMk1() {
    RowTable t{};
    addSixteenPadPages(t, 0, 112, 96, Led::Rgb);
    t.add(pageRow(kNoteOn, 0, 104, 0, Led::Rgb, cCyan));
    t.add(padNote(0, 120, kApcBtnShift, Led::Rgb, cWhite));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(21 + i), apcKnob(i)));
    t.add(ccPad(0, 104, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(0, 105, kApcBtnClipRec, Led::None));
    t.add(ccPad(0, 106, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(0, 107, kApcBtnDoubleSpeed, Led::None));
    return t;
}
inline constexpr RowTable kLaunchkeyMiniMk1Rows = buildLaunchkeyMiniMk1();
constexpr uint8_t kLaunchkeyMiniMk1On[] = { 0x90, 0x0C, 0x7F };
constexpr uint8_t kLaunchkeyMiniMk1Off[] = { 0x90, 0x0C, 0x00 };

constexpr RowTable buildLaunchControl3(bool xl) {
    RowTable t{};
    t.add(padRange(0, 37, 40, apcLooper(0), Led::Rgb, 1));
    t.add(padRange(0, 41, 44, apcLooper(4), Led::Rgb, 1));
    for (ProfileRow& r : t.rows) if (r.inFirst >= 37 && r.inLast <= 44 && r.page == 1) { r.inType = kControlChange; r.xform = Xform::Gate; }
    if (xl) {
        ProfileRow a = padRange(0, 45, 48, apcLooper(8), Led::Rgb, 1); a.inType = kControlChange; a.xform = Xform::Gate; t.add(a);
        ProfileRow b = padRange(0, 49, 52, apcLooper(12), Led::Rgb, 1); b.inType = kControlChange; b.xform = Xform::Gate; t.add(b);
    }
    const uint8_t page2[16] = { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud,
                                apcPreset(0), apcPreset(1), apcPreset(2), apcPreset(3), apcPreset(4), apcPreset(5), (uint8_t)kApcQuantModePadNote, (uint8_t)kApcPadAutomation };
    for (int i = 0; i < (xl ? 16 : 8); i++) t.add(ccPad(0, (uint8_t)(37 + i), page2[i], Led::Rgb, cOff, 2));
    t.add(pageRow(kControlChange, kAnyChannel, 106, 1, Led::Rgb, cOff));
    t.add(pageRow(kControlChange, kAnyChannel, 107, 2, Led::Rgb, cOff));
    t.add(ccPad(kAnyChannel, 63, kApcBtnShift, Led::None));
    t.add(ccPad(kAnyChannel, 103, kApcBtnHalfSpeed, Led::Rgb));
    t.add(ccPad(kAnyChannel, 102, kApcBtnDoubleSpeed, Led::Rgb));
    t.add(ccPad(kAnyChannel, 118, kApcBtnClipRec, Led::Rgb, cRed));
    t.add(ccPad(kAnyChannel, 116, kApcBtnStopAllNote, Led::Rgb, cYellow));
    if (xl) {
        t.add(ccSustain(kAnyChannel, 65, Led::Rgb));
        t.add(ccPad(kAnyChannel, 66, kApcBtnClearAllNote, Led::Rgb, cOrange));
        for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(5 + i), fxSlot(i)));
        for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(13 + i), apcKnob(i)));
        t.add(ccTo(15, 21, kApcFxSlot6));
        t.add(ccTo(15, 22, kApcLpSlopeCc));
    } else {
        for (int i = 0; i < 8; i++) t.add(ccTo(15, (uint8_t)(13 + i), fxSlot(i)));
        t.add(ccTo(15, 21, kApcAbsolutePitchCc));
        t.add(ccTo(15, 22, kApcLpSlopeCc));
    }
    return t;
}
inline constexpr RowTable kLaunchControlXl3Rows = buildLaunchControl3(true);
inline constexpr RowTable kLaunchControl3Rows = buildLaunchControl3(false);

constexpr ProfileRow kKeyboardRows[] = {
    keys(0),
    bendTo(kAnyChannel, kApcModWheelCc),
    ccTo(kAnyChannel, kSustainCc, kSustainCc),
};

constexpr RowTable buildLaunchControlXl() {
    RowTable t{};
    const int8_t ch = 8;
    t.add(padRange(ch, 41, 44, apcLooper(0), Led::Rgb, 1));
    t.add(padRange(ch, 57, 60, apcLooper(4), Led::Rgb, 1));
    t.add(padRange(ch, 73, 76, apcLooper(8), Led::Rgb, 1));
    t.add(padRange(ch, 89, 92, apcLooper(12), Led::Rgb, 1));
    t.add(padRange(ch, 41, 44, apcLooper(16), Led::Rgb, 2));
    for (int i = 0; i < 4; i++) t.add(padNote(ch, (uint8_t)(57 + i), apcPreset(i), Led::Rgb, cOff, 2));
    for (int i = 0; i < 4; i++) t.add(padNote(ch, (uint8_t)(73 + i), apcPreset(4 + i), Led::Rgb, cOff, 2));
    t.add(padNote(ch, 89, apcPreset(8), Led::Rgb, cOff, 2));
    t.add(padNote(ch, 90, apcPreset(9), Led::Rgb, cOff, 2));
    t.add(padNote(ch, 91, (uint8_t)kApcQuantModePadNote, Led::Rgb, cOff, 2));
    t.add(padNote(ch, 92, (uint8_t)kApcPadAutomation, Led::Rgb, cOff, 2));
    t.add(padNote(ch, 105, kApcBtnShift, Led::Single));
    t.add(noteSustain(ch, 106, Led::Single, cOff));
    t.add(padNote(ch, 107, kApcBtnStopAllNote, Led::Single));
    t.add(padNote(ch, 108, kApcBtnClipRec, Led::Single));
    t.add(pageRow(kControlChange, ch, 104, 1, Led::Rgb, cOff));
    t.add(pageRow(kControlChange, ch, 105, 2, Led::Rgb, cOff));
    t.add(ccPad(ch, 106, kApcBtnHalfSpeed, Led::Rgb));
    t.add(ccPad(ch, 107, kApcBtnDoubleSpeed, Led::Rgb));
    for (int i = 0; i < 8; i++) t.add(ccTo(ch, (uint8_t)(77 + i), fxSlot(i)));
    t.add(ccTo(ch, 49, kApcAbsolutePitchCc));
    t.add(ccTo(ch, 50, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kLaunchControlXlRows = buildLaunchControlXl();
constexpr uint8_t kLaunchControlXlInit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x11, 0x77, 0x08, 0xF7, 0xB8, 0x00, 0x00 };
constexpr uint8_t kLaunchControlXlExit[] = { 0xB8, 0x00, 0x00 };

constexpr RowTable buildLaunchControl() {
    RowTable t{};
    const int8_t ch = 8;
    t.add(padRange(ch, 9, 12, apcLooper(0), Led::Rgb));
    t.add(padRange(ch, 25, 28, apcLooper(4), Led::Rgb));
    for (int i = 0; i < 8; i++) t.add(ccTo(ch, (uint8_t)(21 + i), apcKnob(i)));
    t.add(ccTo(ch, 41, kApcFxSlot6));
    t.add(ccTo(ch, 42, kApcLpSlopeCc));
    t.add(ccPad(ch, 114, kApcBtnShift, Led::None));
    t.add(ccSustain(ch, 115));
    t.add(ccPad(ch, 116, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(ch, 117, kApcBtnClearAllNote, Led::None));
    return t;
}
inline constexpr RowTable kLaunchControlRows = buildLaunchControl();
constexpr uint8_t kLaunchControlInit[] = { 0xF0, 0x00, 0x20, 0x29, 0x02, 0x0A, 0x77, 0x08, 0xF7, 0xB8, 0x00, 0x00 };

constexpr RowTable buildNanoKontrol2() {
    RowTable t{};
    for (int i = 0; i < 8; i++) t.add(ccPad(0, (uint8_t)(32 + i), apcLooper(i), Led::Single));
    for (int i = 0; i < 8; i++) t.add(ccPad(0, (uint8_t)(48 + i), apcLooper(8 + i), Led::Single));
    for (int i = 0; i < 4; i++) t.add(ccPad(0, (uint8_t)(64 + i), apcLooper(16 + i), Led::Single));
    t.add(ccPad(0, 68, (uint8_t)kApcLiveLedNote, Led::Single));
    t.add(ccPad(0, 69, kApcBtnDubFx, Led::Single));
    t.add(ccPad(0, 70, kApcBtnBuild, Led::Single));
    t.add(ccPad(0, 71, kApcBtnCloud, Led::Single));
    t.add(ccPad(0, 41, kApcBtnClearAllNote, Led::Single));
    t.add(ccPad(0, 42, kApcBtnStopAllNote, Led::Single));
    t.add(ccPad(0, 43, kApcBtnHalfSpeed, Led::Single));
    t.add(ccPad(0, 44, kApcBtnDoubleSpeed, Led::Single));
    t.add(ccPad(0, 45, kApcBtnClipRec, Led::Single));
    t.add(ccPad(0, 46, kApcBtnShift, Led::Single));
    t.add(ccPad(0, 58, 82, Led::None));
    t.add(ccPad(0, 59, 83, Led::None));
    t.add(ccSustain(0, 60));
    t.add(ccPad(0, 61, 84, Led::None));
    t.add(ccPad(0, 62, 85, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)i, fxSlot(i)));
    t.add(ccTo(0, 16, kApcAbsolutePitchCc));
    t.add(ccTo(0, 17, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kNanoKontrol2Rows = buildNanoKontrol2();
constexpr uint8_t kNanoKontrol2DumpRequest[] = { 0xF0, 0x42, 0x40, 0x00, 0x01, 0x13, 0x00, 0x1F, 0x10, 0x00, 0xF7 };
constexpr uint8_t kNanoKontrol2SceneHeader[] = { 0x00, 0x01, 0x13, 0x00, 0x7F, 0x7F, 0x02, 0x03, 0x05, 0x40 };
constexpr size_t kNanoKontrol2PackedLen = 388;
constexpr size_t kNanoKontrol2DataLen = 339;
constexpr size_t kNanoKontrol2LedModeIndex = 2;

inline size_t korgUnpack(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
    size_t o = 0;
    for (size_t g = 0; g < n; g += 8) {
        const uint8_t hi = in[g];
        for (size_t j = 1; j < 8 && g + j < n && o < cap; j++) out[o++] = (uint8_t)(in[g + j] | (((hi >> (j - 1)) & 1) << 7));
    }
    return o;
}

inline size_t korgPack(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
    size_t o = 0;
    for (size_t g = 0; g < n; g += 7) {
        if (o >= cap) break;
        const size_t hdr = o++;
        uint8_t hi = 0;
        for (size_t j = 0; j < 7 && g + j < n && o < cap; j++) {
            hi |= (uint8_t)(((in[g + j] >> 7) & 1) << j);
            out[o++] = in[g + j] & 0x7F;
        }
        out[hdr] = hi;
    }
    return o;
}

inline size_t nanoKontrol2ExternalLeds(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
    const size_t head = 3 + sizeof kNanoKontrol2SceneHeader;
    if (n != head + kNanoKontrol2PackedLen + 1 || in[0] != 0xF0 || in[1] != 0x42 || (in[2] & 0xF0) != 0x40 || in[n - 1] != 0xF7) return 0;
    if (memcmp(in + 3, kNanoKontrol2SceneHeader, sizeof kNanoKontrol2SceneHeader) != 0) return 0;
    if (cap < n) return 0;
    uint8_t data[kNanoKontrol2DataLen + 8] = {};
    const size_t got = korgUnpack(in + head, kNanoKontrol2PackedLen, data, sizeof data);
    if (got != kNanoKontrol2DataLen || data[kNanoKontrol2LedModeIndex] == 1) return 0;
    data[kNanoKontrol2LedModeIndex] = 1;
    memcpy(out, in, head);
    const size_t packed = korgPack(data, got, out + head, cap - head - 1);
    if (packed != kNanoKontrol2PackedLen) return 0;
    out[head + packed] = 0xF7;
    return head + packed + 1;
}

constexpr LedStyle singleCcStyle(uint8_t on) {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    s.singleOff = 0; s.singleOn = on; s.singleBlink = -1; s.singleChannel = 0;
    return s;
}

constexpr void addThreeBankPads(RowTable& t, int8_t ch) {
    addFourByFourLoopers(t, ch, 36, 0);
    for (int i = 0; i < 4; i++) t.add(padVel(ch, (uint8_t)(52 + i), apcLooper(16 + i), Led::None));
    t.add(padNote(ch, 56, kApcBtnShift, Led::None));
    t.add(noteSustain(ch, 57, Led::None));
    t.add(padNote(ch, 58, kApcBtnStopAllNote, Led::None));
    t.add(padNote(ch, 59, kApcBtnClearAllNote, Led::None));
    for (int i = 0; i < 4; i++) t.add(padNote(ch, (uint8_t)(60 + i), (uint8_t)(82 + i), Led::None));
    t.add(padNote(ch, 64, kApcBtnDubFx, Led::None));
    t.add(padNote(ch, 65, kApcBtnBuild, Led::None));
    t.add(padNote(ch, 66, kApcBtnCloud, Led::None));
    t.add(padNote(ch, 67, (uint8_t)kApcLiveLedNote, Led::None));
    for (int i = 0; i < kPresetCount; i++) t.add(padNote(ch, (uint8_t)(68 + i), apcPreset(i), Led::None));
    t.add(padNote(ch, 78, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(padNote(ch, 79, (uint8_t)kApcInputRoutePadNotes[0], Led::None));
    t.add(padNote(ch, 80, (uint8_t)kApcInputRoutePadNotes[1], Led::None));
    t.add(padNote(ch, 81, (uint8_t)kApcPadAutomation, Led::None));
    t.add(padNote(ch, 82, kApcBtnHalfSpeed, Led::None));
    t.add(padNote(ch, 83, kApcBtnDoubleSpeed, Led::None));
}

constexpr RowTable buildNanoPad2() {
    RowTable t{};
    const uint8_t scene2Bottom[8] = { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud };
    const uint8_t scene2Top[8] = { kApcBtnShift, 0, kApcBtnStopAllNote, kApcBtnClearAllNote, 82, 83, 84, 85 };
    const uint8_t scene3Top[8] = { apcPreset(8), apcPreset(9), (uint8_t)kApcQuantModePadNote, (uint8_t)kApcInputRoutePadNotes[0], (uint8_t)kApcInputRoutePadNotes[1], (uint8_t)kApcPadAutomation, kApcBtnHalfSpeed, kApcBtnDoubleSpeed };
    for (int i = 0; i < 8; i++) {
        t.add(padVel(0, (uint8_t)(36 + 2 * i), apcLooper(i), Led::None));
        t.add(padVel(0, (uint8_t)(37 + 2 * i), apcLooper(8 + i), Led::None));
        if (i < 4) t.add(padVel(0, (uint8_t)(52 + 2 * i), scene2Bottom[i], Led::None));
        else t.add(padNote(0, (uint8_t)(52 + 2 * i), scene2Bottom[i], Led::None));
        if (i == 1) t.add(noteSustain(0, 55, Led::None));
        else t.add(padNote(0, (uint8_t)(53 + 2 * i), scene2Top[i], Led::None));
        t.add(padNote(0, (uint8_t)(68 + 2 * i), apcPreset(i), Led::None));
        t.add(padNote(0, (uint8_t)(69 + 2 * i), scene3Top[i], Led::None));
    }
    t.add(padNote(0, 84, (uint8_t)kApcPlayModePadNote, Led::None));
    t.add(padNote(0, 85, (uint8_t)kApcParametersPadNote, Led::None));
    t.add(ccTo(0, 1, kApcAbsolutePitchCc));
    t.add(ccTo(0, 2, fxSlot(0)));
    return t;
}
inline constexpr RowTable kNanoPad2Rows = buildNanoPad2();

constexpr void addEightPadPerformRow(RowTable& t, int8_t ch, uint8_t first, Led led) {
    t.add(padNote(ch, first, kApcBtnShift, led, cWhite));
    t.add(noteSustain(ch, (uint8_t)(first + 1), led));
    t.add(padNote(ch, (uint8_t)(first + 2), kApcBtnStopAllNote, led, cYellow));
    t.add(padNote(ch, (uint8_t)(first + 3), kApcBtnClearAllNote, led, cOrange));
    t.add(padNote(ch, (uint8_t)(first + 4), kApcBtnDubFx, led, cGreen));
    t.add(padNote(ch, (uint8_t)(first + 5), kApcBtnBuild, led, cGreen));
    t.add(padNote(ch, (uint8_t)(first + 6), kApcBtnCloud, led, cGreen));
    t.add(padNote(ch, (uint8_t)(first + 7), (uint8_t)kApcLiveLedNote, led, cOff));
}

constexpr uint8_t kArturiaPadColours[kColourCount] = { 0x00, 0x04, 0x01, 0x05, 0x10, 0x7F, 0x11, 0x14, 0x05 };
constexpr uint8_t kArturiaPadPrefix[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x10 };

constexpr LedStyle arturiaSysexStyle() {
    LedStyle s{};
    s.proto = LedProto::Sysex;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kArturiaPadColours[i];
    s.blink = Blink::Software;
    s.sysexPrefix = kArturiaPadPrefix;
    s.sysexPrefixLen = sizeof kArturiaPadPrefix;
    return s;
}

constexpr uint8_t kMiniLabMk2TopKnobs[7] = { 74, 71, 76, 77, 93, 73, 75 };

constexpr RowTable buildMiniLabMk2() {
    RowTable t{};
    ProfileRow a0 = padRange(9, 36, 39, apcLooper(0), Led::Rgb); a0.ledFirst = 0x70; t.add(a0);
    ProfileRow a1 = padRange(9, 40, 43, apcLooper(4), Led::Rgb); a1.ledFirst = 0x74; t.add(a1);
    const size_t before = t.n;
    addEightPadPerformRow(t, 9, 44, Led::Rgb);
    for (size_t i = before; i < t.n; i++) t.rows[i].ledFirst = (int16_t)(0x78 + (i - before));
    for (int i = 0; i < 7; i++) t.add(ccTo(kAnyChannel, kMiniLabMk2TopKnobs[i], fxSlot(i + 1)));
    t.add(ccTo(kAnyChannel, 18, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, 19, kApcLpSlopeCc));
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMiniLabMk2Rows = buildMiniLabMk2();

constexpr RowTable buildMiniLab3() {
    RowTable t{};
    ProfileRow a = padRange(9, 36, 43, apcLooper(0), Led::Rgb);
    a.inLast = 39; a.ledFirst = 0x34; t.add(a);
    ProfileRow b = padRange(9, 40, 43, apcLooper(4), Led::Rgb); b.ledFirst = 0x38; t.add(b);
    const size_t before = t.n;
    addEightPadPerformRow(t, 9, 44, Led::Rgb);
    for (size_t i = before; i < t.n; i++) t.rows[i].ledFirst = (int16_t)(0x44 + (i - before));
    const uint8_t enc[8] = { 86, 87, 89, 90, 110, 111, 116, 117 };
    for (int i = 0; i < 8; i++) t.add(ccTo(kAnyChannel, enc[i], fxSlot(i)));
    t.add(ccTo(kAnyChannel, 14, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, 15, kApcLpSlopeCc));
    t.add(ccTo(kAnyChannel, 30, apcKnob(0)));
    t.add(ccTo(kAnyChannel, 31, apcKnob(1)));
    t.add(ccPad(kAnyChannel, 27, kApcBtnShift, Led::None));
    t.add(ccPad(kAnyChannel, 106, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 108, kApcBtnClipRec, Led::None));
    t.add(ccPad(kAnyChannel, 105, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMiniLab3Rows = buildMiniLab3();
constexpr uint8_t kMiniLab3Init[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x6A, 0x21, 0xF7 };
constexpr uint8_t kMiniLab3Exit[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x6A, 0x20, 0xF7 };

constexpr RowTable buildBeatStep() {
    RowTable t{};
    t.add(padRange(9, 36, 39, apcLooper(0), Led::None));
    t.add(padRange(9, 40, 43, apcLooper(4), Led::None));
    addEightPadPerformRow(t, 9, 44, Led::None);
    const uint8_t top[8] = { 10, 74, 71, 76, 77, 93, 73, 75 };
    for (int i = 0; i < 8; i++) t.add(ccTo(0, top[i], fxSlot(i)));
    t.add(ccTo(0, 114, kApcAbsolutePitchCc));
    t.add(ccTo(0, 18, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kBeatStepRows = buildBeatStep();

constexpr RowTable buildXTouchMini() {
    RowTable t{};
    const int8_t ch = 10;
    for (int i = 0; i < 8; i++) {
        ProfileRow r = padNote(ch, (uint8_t)(8 + i), apcLooper(i), Led::Single);
        r.ledFirst = (int16_t)i;
        t.add(r);
    }
    const size_t before = t.n;
    addEightPadPerformRow(t, ch, 16, Led::Single);
    for (size_t i = before; i < t.n; i++) t.rows[i].ledFirst = (int16_t)(8 + (i - before));
    for (int i = 0; i < 8; i++) t.add(padVel(ch, (uint8_t)(32 + i), apcLooper(8 + i), Led::None));
    for (int i = 0; i < 4; i++) t.add(padVel(ch, (uint8_t)(40 + i), apcLooper(16 + i), Led::None));
    t.add(padNote(ch, 44, kApcBtnClipRec, Led::None));
    t.add(padNote(ch, 45, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(padNote(ch, 46, (uint8_t)kApcInputRoutePadNotes[0], Led::None));
    t.add(padNote(ch, 47, (uint8_t)kApcInputRoutePadNotes[1], Led::None));
    for (int i = 0; i < 5; i++) t.add(padNote(ch, (uint8_t)i, (uint8_t)(82 + i), Led::None));
    t.add(padNote(ch, 5, kApcBtnHalfSpeed, Led::None));
    t.add(padNote(ch, 6, kApcBtnDoubleSpeed, Led::None));
    t.add(padNote(ch, 7, (uint8_t)kApcPadAutomation, Led::None));
    t.add(padNote(ch, 24, (uint8_t)kApcPlayModePadNote, Led::None));
    t.add(padNote(ch, 25, (uint8_t)kApcParametersPadNote, Led::None));
    for (int i = 0; i < 8; i++) t.add(ccTo(ch, (uint8_t)(1 + i), fxSlot(i)));
    t.add(ccTo(ch, 9, kApcAbsolutePitchCc));
    t.add(ccTo(ch, 10, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kXTouchMiniRows = buildXTouchMini();
constexpr uint8_t kXTouchMiniInit[] = { 0xB0, 0x7F, 0x00, 0xC0, 0x00 };

constexpr LedStyle xTouchStyle() {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    s.singleOff = 0; s.singleOn = 1; s.singleBlink = 2; s.singleChannel = 0;
    return s;
}

constexpr uint8_t kPushPalette[kColourCount] = { 0, 126, 127, 8, 125, 122, 49, 33, 3 };

constexpr LedStyle push2Style() {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kPushPalette[i];
    s.rgbChannel = 0;
    s.blink = Blink::Software;
    s.singleOff = 0; s.singleOn = 127; s.singleBlink = -1; s.singleChannel = 0;
    return s;
}

constexpr uint8_t kPush1Palette[kColourCount] = { 0, 21, 5, 13, 45, 3, 49, 33, 9 };

constexpr LedStyle push1Style() {
    LedStyle s = push2Style();
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kPush1Palette[i];
    s.singleOn = 4;
    return s;
}

constexpr RowTable buildPush(bool push2) {
    RowTable t{};
    addEightByEight(t, kNoteOn, 0, [](int r) { return (uint8_t)(36 + 8 * r); });
    for (int i = 0; i < 8; i++) t.add(ccPad(0, (uint8_t)(102 + i), (uint8_t)(kApcTrackFirst + i), push2 ? Led::Rgb : Led::None));
    for (int i = 0; i < 8; i++) t.add(ccPad(0, (uint8_t)(36 + i), kSceneTargets[i], push2 ? Led::Rgb : Led::None));
    t.add(ccPad(0, 49, kApcBtnShift, push2 ? Led::Single : Led::None));
    t.add(ccPad(0, 86, kApcBtnClipRec, push2 ? Led::Rgb : Led::None, cRed));
    t.add(ccPad(0, 29, kApcBtnStopAllNote, push2 ? Led::Rgb : Led::None, cYellow));
    t.add(octaveRow(kControlChange, 0, 54, false, push2 ? Led::Single : Led::None, cOff));
    t.add(octaveRow(kControlChange, 0, 55, true, push2 ? Led::Single : Led::None, cOff));
    for (int i = 0; i < 8; i++) t.add(relTo(0, (uint8_t)(71 + i), apcKnob(i), Xform::Relative2s));
    t.add(relTo(0, 79, kApcFxSlot6, Xform::Relative2s));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccSustain(kAnyChannel, kSustainCc));
    return t;
}
inline constexpr RowTable kPush2Rows = buildPush(true);
inline constexpr RowTable kPush1Rows = buildPush(false);
constexpr uint8_t kPush2Init[] = {
    0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, 8, 0x7F, 0x01, 0x48, 0x01, 0x00, 0x00, 0x00, 0x00, 0xF7,
    0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, 49, 0x40, 0x01, 0x00, 0x00, 0x7F, 0x01, 0x00, 0x00, 0xF7,
    0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, 33, 0x00, 0x00, 0x7F, 0x01, 0x7F, 0x01, 0x00, 0x00, 0xF7,
    0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x03, 3, 0x7F, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0xF7,
    0xF0, 0x00, 0x21, 0x1D, 0x01, 0x01, 0x05, 0xF7,
};

constexpr RowTable buildAlesisV() {
    RowTable t{};
    t.add(keys(0));
    t.add(padRange(9, 36, 39, apcLooper(0), Led::None));
    t.add(padRange(9, 40, 43, apcLooper(4), Led::None));
    for (int i = 0; i < 4; i++) t.add(ccTo(kAnyChannel, (uint8_t)(20 + i), fxSlot(i)));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kAlesisVRows = buildAlesisV();


constexpr uint8_t kRgbTriples[kColourCount * 3] = {
    0, 0, 0,   0, 127, 0,   127, 0, 0,   127, 100, 0,   0, 0, 127,   100, 100, 100,   90, 0, 127,   0, 110, 127,   127, 50, 0,
};
constexpr uint8_t kMiniLab3LedPrefix[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x02, 0x16 };
constexpr uint8_t kKeyLabEssentialMk3LedPrefix[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x04, 0x01, 0x16 };

constexpr LedStyle arturiaRgbStyle(const uint8_t* prefix, uint8_t prefixLen) {
    LedStyle s{};
    s.proto = LedProto::Sysex;
    s.blink = Blink::Software;
    s.sysexPrefix = prefix;
    s.sysexPrefixLen = prefixLen;
    s.rgbTriples = kRgbTriples;
    return s;
}

constexpr RowTable buildKeyLabEssentialMk3() {
    RowTable t{};
    ProfileRow a = padRange(10, 36, 39, apcLooper(0), Led::Rgb); a.ledFirst = 32; t.add(a);
    ProfileRow b = padRange(10, 40, 43, apcLooper(4), Led::Rgb); b.ledFirst = 28; t.add(b);
    const size_t before = t.n;
    addEightPadPerformRow(t, 10, 44, Led::Rgb);
    for (size_t i = before; i < t.n; i++) {
        const int k = (int)(i - before);
        t.rows[i].ledFirst = (int16_t)(k < 4 ? 40 + k : 36 + (k - 4));
    }
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(96 + i), apcKnob(i)));
    t.add(ccTo(0, 104, kApcFxSlot6));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(105 + i), fxSlot(i)));
    t.add(ccTo(0, 113, kApcLpSlopeCc));
    t.add(ccPad(0, 20, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(0, 22, kApcBtnClipRec, Led::None));
    t.add(ccPad(0, 24, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(ccPad(0, 25, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(0, 26, kApcBtnDoubleSpeed, Led::None));
    t.add(ccPad(0, 27, (uint8_t)kApcPadAutomation, Led::None));
    for (int i = 0; i < 4; i++) t.add(ccPad(0, (uint8_t)(44 + i), (uint8_t)(82 + i), Led::None));
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kKeyLabEssentialMk3Rows = buildKeyLabEssentialMk3();
constexpr uint8_t kKeyLabEssentialMk3Init[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x0F, 0x40, 0x5A, 0x01, 0xF7 };
constexpr uint8_t kKeyLabEssentialMk3Exit[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x0F, 0x40, 0x5A, 0x00, 0xF7 };

constexpr RowTable buildKeyLabMk2Daw(bool sixteenPads) {
    RowTable t{};
    for (int8_t ch : { (int8_t)9, (int8_t)10 }) {
        t.add(padRange(ch, 36, 39, apcLooper(0), Led::None));
        t.add(padRange(ch, 40, 43, apcLooper(4), Led::None));
        if (sixteenPads) {
            t.add(padRange(ch, 44, 47, apcLooper(8), Led::None));
            t.add(padRange(ch, 48, 51, apcLooper(12), Led::None));
        }
    }
    if (sixteenPads) {
        const uint8_t mute[8] = { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud };
        for (int i = 0; i < 8; i++) {
            if (i < 4) t.add(padVel(0, (uint8_t)(16 + i), mute[i], Led::None));
            else t.add(padNote(0, (uint8_t)(16 + i), mute[i], Led::None));
        }
        t.add(padNote(0, 24, kApcBtnShift, Led::None));
        t.add(noteSustain(0, 25, Led::None));
        t.add(padNote(0, 26, kApcBtnClearAllNote, Led::None));
        for (int i = 0; i < 5; i++) t.add(padNote(0, (uint8_t)(27 + i), (uint8_t)(82 + i), Led::None));
    }
    t.add(padNote(0, 93, kApcBtnStopAllNote, Led::None));
    t.add(padNote(0, 95, kApcBtnClipRec, Led::None));
    t.add(padNote(0, 86, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(padNote(0, 91, kApcBtnHalfSpeed, Led::None));
    t.add(padNote(0, 92, kApcBtnDoubleSpeed, Led::None));
    for (int i = 0; i < 8; i++) t.add(rowOf(kPitchBend, (int8_t)i, 0, 127, kControlChange, kApcPadChannel, fxSlot(i), true, Xform::Same, Led::None, cOff, 0));
    t.add(rowOf(kPitchBend, 8, 0, 127, kControlChange, kApcPadChannel, kApcLpSlopeCc, true, Xform::Same, Led::None, cOff, 0));
    for (int i = 0; i < 8; i++) t.add(relTo(0, (uint8_t)(16 + i), apcKnob(i), Xform::RelativeSigned));
    return t;
}
inline constexpr RowTable kKeyLabMk2DawRows = buildKeyLabMk2Daw(true);
inline constexpr RowTable kKeyLabEssentialMk1DawRows = buildKeyLabMk2Daw(false);
constexpr uint8_t kKeyLabLiveOn[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x11, 0x7F, 0xF7, 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x05, 0x02, 0xF7 };
constexpr uint8_t kKeyLabLiveOff[] = { 0xF0, 0x00, 0x20, 0x6B, 0x7F, 0x42, 0x02, 0x00, 0x40, 0x11, 0x00, 0xF7 };

constexpr ProfileRow kKeyboardKeysOnlyRows[] = {
    keys(0),
    bendTo(kAnyChannel, kApcModWheelCc),
    ccTo(kAnyChannel, kSustainCc, kSustainCc),
};

constexpr RowTable buildKeyStep37() {
    RowTable t{};
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    const uint8_t white[4] = { 74, 71, 76, 77 };
    const uint8_t blue[4] = { 73, 75, 79, 72 };
    for (int i = 0; i < 4; i++) t.add(ccTo(kAnyChannel, white[i], fxSlot(i)));
    for (int i = 0; i < 4; i++) t.add(ccTo(kAnyChannel, blue[i], fxSlot(4 + i)));
    t.add(ccTo(kAnyChannel, 18, kApcAbsolutePitchCc));
    t.add(ccTo(kAnyChannel, 19, kApcLpSlopeCc));
    return t;
}
inline constexpr RowTable kKeyStep37Rows = buildKeyStep37();

constexpr RowTable buildRolandAPro() {
    RowTable t{};
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    const uint8_t knobs[8] = { 74, 71, 65, 2, 5, 76, 77, 78 };
    const uint8_t sliders[8] = { 73, 75, 72, 91, 92, 93, 94, 95 };
    for (int i = 0; i < 8; i++) t.add(ccTo(0, knobs[i], apcKnob(i)));
    for (int i = 0; i < 8; i++) t.add(ccTo(0, sliders[i], fxSlot(i)));
    t.add(ccTo(0, 7, kApcFxSlot6));
    t.add(ccPad(0, 25, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(0, 28, kApcBtnClipRec, Led::None));
    t.add(ccPad(0, 22, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(0, 23, kApcBtnDoubleSpeed, Led::None));
    t.add(ccPad(0, 80, kApcBtnShift, Led::None));
    t.add(ccSustain(0, 81));
    return t;
}
inline constexpr RowTable kRolandAProRows = buildRolandAPro();

constexpr RowTable buildAlesisVi() {
    RowTable t{};
    t.add(keys(0));
    t.add(padRange(9, 36, 39, apcLooper(0), Led::None));
    t.add(padRange(9, 40, 43, apcLooper(4), Led::None));
    t.add(padRange(9, 44, 47, apcLooper(8), Led::None));
    t.add(padRange(9, 48, 51, apcLooper(12), Led::None));
    for (int i = 0; i < 8; i++) t.add(relTo(kAnyChannel, (uint8_t)(20 + i), fxSlot(i), Xform::RelativeSigned));
    for (int i = 0; i < 4; i++) t.add(relTo(kAnyChannel, (uint8_t)(28 + i), apcKnob(i), Xform::RelativeSigned));
    t.add(ccPad(kAnyChannel, 118, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 114, kApcBtnClipRec, Led::None));
    t.add(ccPad(kAnyChannel, 115, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(ccPad(kAnyChannel, 116, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(kAnyChannel, 117, kApcBtnDoubleSpeed, Led::None));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kAlesisViRows = buildAlesisVi();


constexpr uint8_t kFirePadPrefix[] = { 0xF0, 0x47, 0x7F, 0x43, 0x65, 0x00, 0x04 };

constexpr LedStyle fireStyle() {
    LedStyle s = arturiaRgbStyle(kFirePadPrefix, sizeof kFirePadPrefix);
    s.singleOff = 0; s.singleOn = 2; s.singleBlink = -1; s.singleChannel = 0;
    s.singleUsesCc = true;
    s.maxSysexPerFlush = 8;
    return s;
}

constexpr RowTable buildFire() {
    RowTable t{};
    const uint8_t leftStart[4] = { 102, 86, 70, 54 };
    for (int r = 0; r < 4; r++) {
        ProfileRow row = padRange(0, leftStart[r], (uint8_t)(leftStart[r] + 7), (uint8_t)(r * kApcCols));
        row.ledFirst = (int16_t)(leftStart[r] - 54);
        t.add(row);
    }
    ProfileRow top = padRange(0, 110, 117, (uint8_t)(4 * kApcCols));
    top.ledFirst = 110 - 54;
    t.add(top);
    const size_t before = t.n;
    addPerformRow(t, kNoteOn, 0, [](int) { return (uint8_t)94; }, 0);
    for (size_t i = before; i < t.n; i++) t.rows[i].ledFirst = (int16_t)(t.rows[i].inFirst - 54);
    ProfileRow k1 = gridKeys(kNoteOn, 0, 78, 85, (uint8_t)kKeybedGridBase); k1.ledFirst = 78 - 54; t.add(k1);
    ProfileRow k2 = gridKeys(kNoteOn, 0, 62, 69, (uint8_t)(kKeybedGridBase + kKeybedRowInterval)); k2.ledFirst = 62 - 54; t.add(k2);
    for (int i = 0; i < 4; i++) t.add(padNote(0, (uint8_t)(0x24 + i), (uint8_t)(82 + i), Led::Single));
    { ProfileRow r = padNote(0, 0x2C, kApcBtnDubFx, Led::Single); r.ledOn = 4; t.add(r); }
    { ProfileRow r = padNote(0, 0x2D, kApcBtnBuild, Led::Single); r.ledOn = 4; t.add(r); }
    { ProfileRow r = padNote(0, 0x2E, kApcBtnCloud, Led::Single); r.ledOn = 4; t.add(r); }
    { ProfileRow r = padNote(0, 0x2F, (uint8_t)kApcLiveLedNote, Led::Single); r.ledOn = 4; t.add(r); }
    { ProfileRow r = padNote(0, 0x30, kApcBtnShift, Led::Single); r.ledOn = 4; t.add(r); }
    t.add(noteSustain(0, 0x31, Led::Single, cOff));
    { ProfileRow r = padNote(0, 0x32, (uint8_t)kApcQuantModePadNote, Led::Single); r.ledOn = 4; t.add(r); }
    t.add(padNote(0, 0x34, kApcBtnStopAllNote, Led::Single));
    { ProfileRow r = padNote(0, 0x35, kApcBtnClipRec, Led::Single); r.ledOn = 4; t.add(r); }
    t.add(padNote(0, 0x22, kApcBtnHalfSpeed, Led::Single));
    t.add(padNote(0, 0x23, kApcBtnDoubleSpeed, Led::Single));
    t.add(octaveRow(kNoteOn, 0, 0x1F, true, Led::Single, cOff));
    t.add(octaveRow(kNoteOn, 0, 0x20, false, Led::Single, cOff));
    t.add(padNote(0, 0x21, (uint8_t)kApcPadAutomation, Led::Single));
    for (int i = 0; i < 4; i++) t.add(relTo(0, (uint8_t)(0x10 + i), fxSlot(i), Xform::Relative2s));
    t.add(relTo(0, 0x76, kApcAbsolutePitchCc, Xform::Relative2s));
    return t;
}
inline constexpr RowTable kFireRows = buildFire();
constexpr uint8_t kFireExit[] = { 0xB0, 0x7F, 0x00 };

constexpr uint8_t kApc64Init[] = { 0xF0, 0x47, 0x00, 0x53, 0x19, 0x00, 0x01, 0x00, 0xF7 };
constexpr uint8_t kApcMiniMk2Init[] = { 0xF0, 0x47, 0x7F, 0x4F, 0x62, 0x00, 0x01, 0x00, 0xF7 };

constexpr RowTable buildApc64() {
    RowTable t{};
    addEightByEight(t, kNoteOn, kAnyChannel, [](int r) { return (uint8_t)(r * 8); });
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(64 + i), (uint8_t)(kApcTrackFirst + i)));
    for (int i = 0; i < 8; i++) t.add(padNote(0, (uint8_t)(112 + i), kSceneTargets[i]));
    t.add(padNote(0, 120, kApcBtnShift, Led::Rgb, cWhite));
    t.add(padNote(0, 92, kApcBtnClipRec, Led::Rgb, cRed));
    t.add(padNote(0, 93, kApcBtnStopAllNote, Led::Rgb, cYellow));
    t.add(padNote(0, 73, kApcBtnClearAllNote, Led::Rgb, cOrange));
    t.add(padNote(0, 75, (uint8_t)kApcQuantModePadNote, Led::Rgb));
    t.add(octaveRow(kNoteOn, 0, 94, true));
    t.add(octaveRow(kNoteOn, 0, 95, false));
    t.add(padNote(0, 96, kApcBtnHalfSpeed));
    t.add(padNote(0, 97, kApcBtnDoubleSpeed));
    for (int i = 0; i < 8; i++) t.add(rowOf(kPitchBend, (int8_t)i, 0, 127, kControlChange, kApcPadChannel, fxSlot(i), true, Xform::Same, Led::None, cOff, 0));
    t.add(relTo(0, 90, kApcAbsolutePitchCc, Xform::Relative2s));
    return t;
}
inline constexpr RowTable kApc64Rows = buildApc64();

constexpr RowTable buildMpkLivePreset(int pads, int knobs, int faders, int switches, bool loop) {
    RowTable t{};
    const uint8_t white[16] = { 60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79, 81, 83, 84, 86 };
    for (int i = 0; i < pads; i++) t.add(padVel(1, white[i], apcLooper(i), Led::None));
    for (int r = 0; r < pads / 4; r++) t.add(padRange(9, (uint8_t)(36 + r * 4), (uint8_t)(39 + r * 4), apcLooper(r * 4), Led::None));
    for (int i = 0; i < knobs; i++) t.add(ccTo(kAnyChannel, (uint8_t)(22 + i), apcKnob(i)));
    for (int i = 0; i < faders; i++) t.add(ccTo(kAnyChannel, (uint8_t)(12 + i), fxSlot(i)));
    const uint8_t sw[8] = { kApcBtnShift, 0, kApcBtnClearAllNote, (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud, (uint8_t)kApcQuantModePadNote };
    for (int i = 0; i < switches; i++) {
        if (i == 1) t.add(ccSustain(kAnyChannel, 33));
        else t.add(ccPad(kAnyChannel, (uint8_t)(32 + i), sw[i], Led::None));
    }
    t.add(ccPad(kAnyChannel, 117, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(kAnyChannel, 119, kApcBtnClipRec, Led::None));
    if (loop) {
        t.add(ccPad(kAnyChannel, 114, (uint8_t)kApcPadAutomation, Led::None));
        t.add(ccPad(kAnyChannel, 115, kApcBtnHalfSpeed, Led::None));
        t.add(ccPad(kAnyChannel, 116, kApcBtnDoubleSpeed, Led::None));
    }
    t.add(keys(0));
    t.add(bendTo(kAnyChannel, kApcModWheelCc));
    t.add(ccTo(kAnyChannel, kSustainCc, kSustainCc));
    return t;
}
inline constexpr RowTable kMpk249Rows = buildMpkLivePreset(16, 8, 8, 8, true);
inline constexpr RowTable kMpk225Rows = buildMpkLivePreset(8, 8, 0, 0, true);
inline constexpr RowTable kMpd232Rows = buildMpkLivePreset(16, 8, 8, 8, false);
inline constexpr RowTable kMpd226Rows = buildMpkLivePreset(16, 4, 4, 4, false);

constexpr uint8_t kOxygenPalette[kColourCount] = { 0, 12, 3, 11, 63, 63, 3, 12, 11 };

constexpr LedStyle oxygenStyle() {
    LedStyle s{};
    s.proto = LedProto::Velocity;
    for (int i = 0; i < kColourCount; i++) s.rgb[i] = kOxygenPalette[i];
    s.rgbChannel = 0;
    s.blink = Blink::Software;
    s.singleOff = 0; s.singleOn = 127; s.singleBlink = -1; s.singleChannel = 0;
    return s;
}

constexpr RowTable buildOxygenProDaw(bool mini) {
    RowTable t{};
    if (mini) {
        t.add(padRange(0, 48, 51, apcLooper(0), Led::Rgb));
        t.add(padRange(0, 40, 43, apcLooper(4), Led::Rgb));
    } else {
        t.add(padRange(0, 36, 39, apcLooper(0), Led::Rgb));
        t.add(padRange(0, 44, 47, apcLooper(4), Led::Rgb));
        t.add(padRange(0, 40, 43, apcLooper(8), Led::Rgb));
        t.add(padRange(0, 48, 51, apcLooper(12), Led::Rgb));
    }
    t.add(ccPad(12, 105, kApcBtnShift, Led::None));
    for (int i = 0; i < (mini ? 4 : 8); i++) t.add(ccTo(0, (uint8_t)(22 + i), apcKnob(i)));
    if (!mini) {
        for (int i = 0; i < 8; i++) t.add(ccTo(0, (uint8_t)(12 + i), fxSlot(i)));
        t.add(ccTo(0, 41, kApcFxSlot6));
        const uint8_t fb[8] = { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud };
        for (int i = 0; i < 8; i++) t.add(ccTrigger(0, (uint8_t)(32 + i), fb[i]));
    }
    t.add(ccPad(0, 117, kApcBtnStopAllNote, Led::None));
    t.add(ccPad(0, 119, kApcBtnClipRec, Led::None));
    t.add(ccPad(0, 114, (uint8_t)kApcQuantModePadNote, Led::None));
    t.add(ccPad(0, 115, kApcBtnHalfSpeed, Led::None));
    t.add(ccPad(0, 116, kApcBtnDoubleSpeed, Led::None));
    t.add(ccPad(0, 107, 82, Led::None));
    t.add(ccPad(0, 108, 83, Led::None));
    t.add(relTo(0, 103, kApcAbsolutePitchCc, Xform::RelativeSigned));
    return t;
}
inline constexpr RowTable kOxygenProDawRows = buildOxygenProDaw(false);
inline constexpr RowTable kOxygenProMiniDawRows = buildOxygenProDaw(true);
constexpr uint8_t kOxygenProInit[] = {
    0xF0, 0x00, 0x01, 0x05, 0x7F, 0x00, 0x00, 0x6D, 0x00, 0x01, 0x02, 0xF7,
    0xF0, 0x00, 0x01, 0x05, 0x7F, 0x00, 0x00, 0x6B, 0x00, 0x01, 0x01, 0xF7,
    0xF0, 0x00, 0x01, 0x05, 0x7F, 0x00, 0x00, 0x6C, 0x00, 0x01, 0x03, 0xF7,
};
constexpr uint8_t kOxygenProExit[] = {
    0xF0, 0x00, 0x01, 0x05, 0x7F, 0x00, 0x00, 0x6C, 0x00, 0x01, 0x00, 0xF7,
    0xF0, 0x00, 0x01, 0x05, 0x7F, 0x00, 0x00, 0x6D, 0x00, 0x01, 0x00, 0xF7,
};

constexpr RowTable buildMackie() {
    RowTable t{};
    for (int i = 0; i < 8; i++) t.add(padVel(0, (uint8_t)i, apcLooper(i), Led::Single));
    for (int i = 0; i < 8; i++) t.add(padVel(0, (uint8_t)(8 + i), apcLooper(8 + i), Led::Single));
    const uint8_t solo[8] = { apcLooper(16), apcLooper(17), apcLooper(18), apcLooper(19), (uint8_t)kApcLiveLedNote, kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud };
    for (int i = 0; i < 8; i++) {
        if (i < 4) t.add(padVel(0, (uint8_t)(16 + i), solo[i], Led::Single));
        else t.add(padNote(0, (uint8_t)(16 + i), solo[i], Led::Single));
    }
    t.add(padNote(0, 24, kApcBtnShift, Led::Single));
    t.add(noteSustain(0, 25, Led::Single, cOff));
    t.add(padNote(0, 26, kApcBtnClearAllNote, Led::Single));
    for (int i = 0; i < 5; i++) t.add(padNote(0, (uint8_t)(27 + i), (uint8_t)(82 + i), Led::Single));
    t.add(padNote(0, 93, kApcBtnStopAllNote, Led::Single));
    t.add(padNote(0, 95, kApcBtnClipRec, Led::Single));
    t.add(padNote(0, 91, kApcBtnHalfSpeed, Led::Single));
    t.add(padNote(0, 92, kApcBtnDoubleSpeed, Led::Single));
    t.add(padNote(0, 54, (uint8_t)kApcPlayModePadNote, Led::None));
    t.add(padNote(0, 55, (uint8_t)kApcParametersPadNote, Led::None));
    for (int i = 0; i < 8; i++) t.add(rowOf(kPitchBend, (int8_t)i, 0, 127, kControlChange, kApcPadChannel, fxSlot(i), true, Xform::Same, Led::None, cOff, 0));
    t.add(rowOf(kPitchBend, 8, 0, 127, kControlChange, kApcPadChannel, kApcLpSlopeCc, true, Xform::Same, Led::None, cOff, 0));
    for (int i = 0; i < 8; i++) t.add(relTo(0, (uint8_t)(16 + i), apcKnob(i), Xform::RelativeSigned));
    return t;
}
inline constexpr RowTable kMackieRows = buildMackie();

}
#endif

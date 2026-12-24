#ifndef ALOOP_CONTROL_NAMES_H
#define ALOOP_CONTROL_NAMES_H

#include "apc_grid.h"
#include "controller_profile.h"

#include <string>

namespace aloop {

inline std::string noteName(int n) {
    static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return std::string(names[((n % 12) + 12) % 12]) + std::to_string(n / 12 - 1);
}

inline std::string apcShort(uint8_t type, uint8_t ch, uint8_t d1) {
    if (type == kControlChange && d1 == kSustainCc) return "SUS";
    if (ch == kApcKeybedChannel) return noteName(d1);
    if (type == kControlChange) {
        if (d1 == kApcModWheelCc) return "BEND";
        if (d1 == kApcAbsolutePitchCc) return "PITCH";
        if (d1 == kApcLpSlopeCc) return "SLOPE";
        if (d1 == kApcSynthModulationCc) return "MOD";
        if (d1 == kApcTouchedLoopVolumeCc) return "LOOP";
        if (d1 == kApcAllLoopsVolumeCc) return "LOOPS";
        if (d1 >= kApcDialTurnFirstCc && d1 < kApcDialTurnFirstCc + kFxKnobCount) return "FX" + std::to_string(d1 - kApcDialTurnFirstCc + 1);
        if (d1 >= kApcStationDialTurnFirstCc && d1 < kApcStationDialTurnFirstCc + kFxKnobCount) return "STN" + std::to_string(d1 - kApcStationDialTurnFirstCc + 1);
        if (d1 >= kApcPlayedDialTurnFirstCc && d1 < kApcPlayedDialTurnFirstCc + kPlayedDials) return playedDialName(d1 - kApcPlayedDialTurnFirstCc);
        for (int k = 0; k < kFxKnobCount; k++) if (kFxKnobCcNumbers[k] == d1) return "FX" + std::to_string(k + 1);
        return "cc" + std::to_string(d1);
    }
    if (d1 < kApcRows * kApcCols) {
        const int l = gridLooperIndex(d1 / kApcCols, d1 % kApcCols);
        if (l >= 0) return "L" + std::to_string(l + 1);
        const int p = gridPresetIndex(d1 / kApcCols, d1 % kApcCols);
        if (p >= 0) return "P" + std::to_string(p + 1);
        if (d1 == kApcQuantModePadNote) return "QUANT";
        if (d1 == kApcPlayModePadNote) return "PLAY";
        if (d1 == kApcParametersPadNote) return "PARAM";
        if (d1 == kApcPadAutomation) return "AUTO";
        if (d1 == kApcInputRoutePadNotes[0]) return "IN 1";
        if (d1 == kApcInputRoutePadNotes[1]) return "IN 2";
        if (d1 == kApcBeatPadNotes[0]) return "MET";
        for (int g = 1; g < 4; g++) if (d1 == kApcBeatPadNotes[g]) return "SH" + std::to_string(g + 1);
        return "-";
    }
    switch (d1) {
    case kApcBtnShift: return "SHIFT";
    case kApcLiveLedNote: return "LIVE";
    case kApcBtnSampleRec: return "SMP";
    case kApcBtnDrumRec: return "DRM";
    case kApcBtnDubFx: return "DUB";
    case kApcBtnBuild: return "BUILD";
    case kApcBtnCloud: return "CLOUD";
    case kApcBtnHalfSpeed: return "1/2x";
    case kApcBtnDoubleSpeed: return "2x";
    case kApcBtnStopAllNote: return "STOP";
    case kApcBtnClearAllNote: return "CLEAR";
    case kApcBtnRec: return "SAVE";
    case kApcReceiverTransportNote: return "KO";
    case kApcTapTempoNote: return "TAP";
    case kApcKeyboardPatternNote: return "PATT";
    default: break;
    }
    if (d1 >= 82 && d1 <= 86) return "MR" + std::to_string(1 << (d1 - 82));
    return "-";
}

inline std::string padNameOnAScreen(uint8_t note) {
    if (note < kApcRows * kApcCols) {
        const int preset = gridPresetIndex(note / kApcCols, note % kApcCols);
        if (preset >= 0) return "A" + std::to_string(preset + 1);
    }
    if (note >= kApcBtnMicrorepeatFirst && note < kApcBtnMicrorepeatFirst + 5) return "1/" + std::to_string(1 << (note - kApcBtnMicrorepeatFirst));
    return apcShort(kNoteOn, kApcPadChannel, note);
}

}

#endif

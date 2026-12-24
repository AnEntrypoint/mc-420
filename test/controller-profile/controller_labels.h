#ifndef ALOOP_CONTROLLER_LABELS_H
#define ALOOP_CONTROLLER_LABELS_H

#include "control_names.h"
#include "controller_registry.h"

#include <cstdio>
#include <string>

namespace aloop {

inline std::string apcLabel(uint8_t type, uint8_t ch, uint8_t d1) {
    char buf[64];
    if (type == kControlChange && d1 == kSustainCc) return "sustain";
    if (ch == kApcKeybedChannel) { std::snprintf(buf, sizeof buf, "key %d", d1); return buf; }
    if (type == kControlChange) {
        if (d1 == kApcModWheelCc) return "pitch bend (centre-sprung)";
        if (d1 == kApcAbsolutePitchCc) return "absolute pitch";
        if (d1 == kApcLpSlopeCc) return "LP slope";
        if (d1 == kApcSynthModulationCc) return "synth modulation";
        if (d1 == kApcTouchedLoopVolumeCc) return "volume of the last touched loop";
        if (d1 == kApcAllLoopsVolumeCc) return "volume of all loops";
        if (d1 >= kApcDialTurnFirstCc && d1 < kApcDialTurnFirstCc + kFxKnobCount) { std::snprintf(buf, sizeof buf, "FX slot %d", d1 - kApcDialTurnFirstCc + 1); return buf; }
        if (d1 >= kApcStationDialTurnFirstCc && d1 < kApcStationDialTurnFirstCc + kFxKnobCount) { std::snprintf(buf, sizeof buf, "station dial %d (synth, or the chosen bank)", d1 - kApcStationDialTurnFirstCc + 1); return buf; }
        if (d1 >= kApcPlayedDialTurnFirstCc && d1 < kApcPlayedDialTurnFirstCc + kPlayedDials) { std::snprintf(buf, sizeof buf, "%s, always", playedDialName(d1 - kApcPlayedDialTurnFirstCc)); return buf; }
        for (int k = 0; k < kFxKnobCount; k++) if (kFxKnobCcNumbers[k] == d1) { std::snprintf(buf, sizeof buf, "FX slot %d", k + 1); return buf; }
        std::snprintf(buf, sizeof buf, "cc%d", d1);
        return buf;
    }
    const int row = d1 / kApcCols, col = d1 % kApcCols;
    if (d1 < kApcRows * kApcCols) {
        const int looper = gridLooperIndex(row, col);
        if (looper >= 0) { std::snprintf(buf, sizeof buf, "looper %d", looper + 1); return buf; }
        const int preset = gridPresetIndex(row, col);
        if (preset >= 0) { std::snprintf(buf, sizeof buf, "preset %d", preset + 1); return buf; }
        if (d1 == kApcQuantModePadNote) return "quant mode";
        if (d1 == kApcPlayModePadNote) return "play mode";
        if (d1 == kApcParametersPadNote) return "parameters";
        if (d1 == kApcPadAutomation) return "automation";
        if (d1 == kApcInputRoutePadNotes[0]) return "input 1 route";
        if (d1 == kApcInputRoutePadNotes[1]) return "input 2 route";
        for (int g = 0; g < 4; g++) if (d1 == kApcBeatPadNotes[g]) { std::snprintf(buf, sizeof buf, g ? "shuffle %d" : "metronome / shuffle %d", g + 1); return buf; }
        std::snprintf(buf, sizeof buf, "grid %d", d1);
        return buf;
    }
    switch (d1) {
    case kApcBtnShift: return "SHIFT";
    case kApcLiveLedNote: return "live pitch engage";
    case kApcBtnSampleRec: return "sample rec";
    case kApcBtnDrumRec: return "drum rec";
    case kApcBtnDubFx: return "station DUB";
    case kApcBtnBuild: return "station BUILD";
    case kApcBtnCloud: return "station CLOUD (SHIFT: synth)";
    case kApcBtnHalfSpeed: return "half speed";
    case kApcBtnDoubleSpeed: return "double speed";
    case kApcBtnStopAllNote: return "stop all";
    case kApcBtnClearAllNote: return "clear all";
    case kApcBtnRec: return "save to USB";
    case kApcReceiverTransportNote: return "KO start/stop";
    case kApcTapTempoNote: return "tap tempo";
    case kApcKeyboardPatternNote: return "the keyboard's own pattern, start/stop on our bar";
    default: break;
    }
    if (d1 >= 82 && d1 <= 86) { std::snprintf(buf, sizeof buf, "microrepeat 1/%d", 1 << (d1 - 82)); return buf; }
    std::snprintf(buf, sizeof buf, "note %d", d1);
    return buf;
}

enum class Category : uint8_t { Looper, Preset, Modifier, Transport, FxBank, Knob, Keys, Grid, Repeat, Internal, Unmapped };

inline Category apcCategory(uint8_t type, uint8_t ch, uint8_t d1) {
    if (type == kControlChange && d1 == kSustainCc) return Category::Modifier;
    if (ch == kApcKeybedChannel) return Category::Keys;
    if (type == kControlChange) return Category::Knob;
    if (d1 < kApcRows * kApcCols) {
        if (gridLooperIndex(d1 / kApcCols, d1 % kApcCols) >= 0) return Category::Looper;
        if (gridPresetIndex(d1 / kApcCols, d1 % kApcCols) >= 0) return Category::Preset;
        if (apcShort(type, ch, d1) == "-") return Category::Unmapped;
        return Category::Grid;
    }
    if (d1 == kApcBtnShift || d1 == kApcLiveLedNote) return Category::Modifier;
    if (d1 == kApcBtnDubFx || d1 == kApcBtnBuild || d1 == kApcBtnCloud) return Category::FxBank;
    if ((d1 >= 82 && d1 <= 86) || d1 == kApcBtnHalfSpeed || d1 == kApcBtnDoubleSpeed) return Category::Repeat;
    return Category::Transport;
}

inline const ProfileRow* matchRow(const ControllerProfile& p, int page, const MidiMsg& in, int& k) {
    for (size_t r = 0; r < p.rowCount; r++) {
        const ProfileRow& row = p.rows[r];
        if (!rowTypeMatches(row.inType, in.type)) continue;
        if (row.inChannel != kAnyChannel && in.channel != (uint8_t)row.inChannel) continue;
        if (row.page != 0 && row.page != page) continue;
        const bool rangeIsD1 = row.inType != kPitchBend;
        if (rangeIsD1 && (in.d1 < row.inFirst || in.d1 > row.inLast)) continue;
        k = rangeIsD1 ? in.d1 - row.inFirst : 0;
        return &row;
    }
    return nullptr;
}

struct MessageRow { std::string page, message, does; };

inline int pageCountOf(const ControllerProfile& p) {
    ControllerSurface s(p);
    return s.pageCount();
}

inline std::vector<MessageRow> messageRows(const ControllerProfile& p) {
    std::vector<MessageRow> out;
    for (size_t r = 0; r < p.rowCount; r++) {
        const ProfileRow& row = p.rows[r];
        const char* kind = isNoteType(row.inType) ? "note" : row.inType == kControlChange ? "cc" : row.inType == kPitchBend ? "pitch bend" : "msg";
        char ch[8];
        if (row.inChannel == kAnyChannel) std::snprintf(ch, sizeof ch, "any"); else std::snprintf(ch, sizeof ch, "%d", row.inChannel + 1);
        char msg[48];
        if (row.inType == kPitchBend) std::snprintf(msg, sizeof msg, "pitch bend ch %s", ch);
        else if (row.inFirst == row.inLast) std::snprintf(msg, sizeof msg, "%s %d ch %s", kind, row.inFirst, ch);
        else std::snprintf(msg, sizeof msg, "%s %d-%d ch %s", kind, row.inFirst, row.inLast, ch);
        std::string does;
        switch (row.xform) {
        case Xform::Page: does = row.outFirst ? "page " + std::to_string(row.outFirst) : "toggle page 1/2"; break;
        case Xform::PageNext: does = "next page (cycles 1-" + std::to_string(pageCountOf(p)) + ")"; break;
        case Xform::PagePrev: does = "previous page (cycles 1-" + std::to_string(pageCountOf(p)) + ")"; break;
        case Xform::PageHold: does = "page " + std::to_string(row.outFirst) + " while held"; break;
        case Xform::PageFader: does = "pad page 1-" + std::to_string(row.outFirst) + " by position"; break;
        case Xform::OctaveDown: does = "octave down (grid keys)"; break;
        case Xform::OctaveUp: does = "octave up (grid keys)"; break;
        default:
            if (row.outFixed || row.inFirst == row.inLast) does = apcLabel(row.outType, row.outChannel, row.outFirst);
            else if (row.outChannel == kApcKeybedChannel) does = "keys " + std::to_string(row.outFirst) + "-" + std::to_string(row.outFirst + row.inLast - row.inFirst);
            else {
                for (int k = 0; k <= row.inLast - row.inFirst; k++) {
                    if (k) does += ", ";
                    does += apcLabel(row.outType, row.outChannel, (uint8_t)(row.outFirst + k));
                }
            }
            if (row.xform == Xform::Relative2s || row.xform == Xform::RelativeSigned || row.xform == Xform::RelativeOffset || row.xform == Xform::EndlessAbsolute) does += " (relative)";
            break;
        }
        out.push_back({ row.page ? std::to_string(row.page) : "all", msg, does });
    }
    return out;
}

inline std::string deviceName(const ControllerProfile& p) {
    std::string n = p.name;
    for (const char* suffix : { " DAW", " control", " keys", " InControl" }) {
        const size_t L = std::strlen(suffix);
        if (n.size() > L && n.compare(n.size() - L, L, suffix) == 0) return n.substr(0, n.size() - L);
    }
    return n;
}

}
#endif

#ifndef ALOOP_KEYBOARD_MAP_H
#define ALOOP_KEYBOARD_MAP_H

#include "controller_profile.h"
#include "controller_registry.h"
#include "dial_turn.h"

#include <cstdint>

namespace aloop {

constexpr uint8_t kMapChannel = 14;
constexpr uint8_t kMapSynthChannel = 13;

constexpr uint8_t kRawSynthChannel = 14;
constexpr uint8_t kRawFunctionsChannel = 15;

constexpr uint8_t kMapDrumFirstNote = 52;
constexpr int kMapDrums = 12;
constexpr uint8_t kMapEffectsHeldNote = 110;
constexpr uint8_t kMapDropTakeNote = 111;
constexpr uint8_t kMapEffectKeyFirstNote = 40;
enum class EffectKey : uint8_t { ThrowReverb, ThrowDelay, Freeze, LowCut, SweepUp, Gate, TapeStop, Cut };
constexpr uint8_t kMapAutomationHeldNote = 48;
constexpr uint8_t kMapWholeLoopHeldNote = 49;
constexpr uint8_t kMapLoopMeantFirstNote = 64;
constexpr uint8_t kMapSwitchFirstNote = 123;
enum class StageSwitch : uint8_t { FromTheTop, Automation, Quantise, Input1, Input2 };
constexpr int kStageSwitches = 5;
constexpr uint8_t kMapLoadFirstNote = 113;
constexpr int kMapPlaces = 10;
constexpr uint8_t kMapDialFirstCc = 20;
constexpr int kMapDials = 16;
constexpr uint8_t kMapLoopLevelFirstCc = 36;
constexpr int kMapLoops = 20;
constexpr uint8_t kMapTempoCc = 56;
constexpr uint8_t kMapWholeTempoLowBitsCc = 57;
constexpr uint8_t kMapWholeTempoCc = 89;
constexpr double kWholeTempoStepsPerBpm = 50.0;
constexpr uint8_t kMapFaderFirstCc = 70;
constexpr uint8_t kMapSynthLevelCc = 70;
constexpr uint8_t kMapAllLoopsCc = 71;
constexpr uint8_t kMapDrumsLevelCc = 72;
constexpr uint8_t kMapSynthLengthCc = 73;
constexpr uint8_t kMapFaderLowBitsFirstCc = 102;
constexpr int kMapFaders = 4;

constexpr uint8_t kSynthNextSoundNote = 1;
constexpr uint8_t kSynthAsItCameNote = 2;
constexpr uint8_t kSynthFamilyCc = 112;
constexpr uint8_t kSynthSoundCc = 113;
constexpr uint8_t kSynthKitCc = 114;
constexpr uint8_t kSoundNumberCc = 115;
constexpr uint8_t kKitNumberCc = 116;

constexpr bool within(uint8_t v, int first, int count) { return v >= first && v < first + count; }

constexpr bool isMapNote(uint8_t note) { return note == kMapEffectsHeldNote || note == kMapDropTakeNote || note == kMapAutomationHeldNote || note == kMapWholeLoopHeldNote || within(note, kMapEffectKeyFirstNote, kEffectKeys) || within(note, kMapLoadFirstNote, kMapPlaces) || within(note, kMapSwitchFirstNote, kStageSwitches); }

enum class MapRoute : uint8_t { AsPlayed, Mapped, Nothing };

inline MapRoute functionOnTheMap(const MidiMsg& raw, MidiMsg& out) {
    out.channel = kApcPadChannel;
    if (isNoteType(raw.type)) {
        if (within(raw.d1, kMapDrumFirstNote, kMapDrums)) return MapRoute::Nothing;
        if (isMapNote(raw.d1)) out.channel = kMapChannel;
        else if (raw.d1 == kApcBtnStopAllNote) out.d1 = kApcStopOrPlayNote;
        return MapRoute::Mapped;
    }
    if (raw.type != kControlChange) return MapRoute::Nothing;
    if (within(raw.d1, kMapDialFirstCc, kMapDials)) out.d1 = (uint8_t)(kApcPlayedDialFineFirstCc + raw.d1 - kMapDialFirstCc);
    else if (raw.d1 == kMapAllLoopsCc) out.d1 = kApcAllLoopsVolumeCc;
    else if (within(raw.d1, kMapLoopLevelFirstCc, kMapLoops) || raw.d1 == kMapTempoCc || raw.d1 == kMapWholeTempoLowBitsCc || raw.d1 == kMapWholeTempoCc || raw.d1 == kMapSynthLevelCc || raw.d1 == kMapDrumsLevelCc || raw.d1 == kMapSynthLengthCc) out.channel = kMapChannel;
    else return MapRoute::Nothing;
    return MapRoute::Mapped;
}

inline MapRoute routeOnTheMap(const MidiMsg& raw, MidiMsg& out) {
    const bool note = isNoteType(raw.type);
    out = raw;
    switch (raw.channel) {
        case kLinkedPadsChannel:
            if (note && within(raw.d1, kLinkedLoopFirstNote, kLinkedLoopPads)) return MapRoute::AsPlayed;
            out.channel = kMapChannel;
            return note && (within(raw.d1, kMapDrumFirstNote, kMapDrums) || within(raw.d1, kMapLoopMeantFirstNote, kMapLoops)) ? MapRoute::Mapped : MapRoute::Nothing;
        case kLinkedKeysChannel: return MapRoute::AsPlayed;
        case kRawSynthChannel:
            out.channel = kMapSynthChannel;
            return note || raw.type == kControlChange ? MapRoute::Mapped : MapRoute::Nothing;
        case kRawFunctionsChannel: return functionOnTheMap(raw, out);
        default: return MapRoute::Nothing;
    }
}

}

#endif

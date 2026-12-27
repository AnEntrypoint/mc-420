#ifndef ALOOP_GRID_DISPATCH_H
#define ALOOP_GRID_DISPATCH_H

#include "apc_grid.h"
#include "controller_profile.h"
#include "controller_rows.h"
#include "dial_turn.h"
#include "keyboard_map.h"
#include "looper_commands.h"
#include "receiver_transport.h"
#include "../dsp/audio_thread.h"
#include "../portal/keys_take.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace aloop {

inline uint32_t controlMapKey(bool isNote, int num) { return ((uint32_t)isNote << 8) | (uint32_t)(num & 0xFF); }

constexpr int kMidiKeyCount = 512;

inline void bindControls(ParamStore& ps, const std::unordered_map<uint32_t, std::string>& nameOfKey, const std::unordered_map<std::string, float>& defaults, int16_t* slotOfKey) {
    std::fill_n(slotOfKey, kMidiKeyCount, (int16_t)-1);
    for (const auto& [key, name] : nameOfKey) {
        const auto known = defaults.find(name);
        const float resting = known != defaults.end() ? known->second : 0.0f;
        const bool isPressedAndLetGo = (key >> 8 & 1u) != 0;
        if (isPressedAndLetGo) ps.bindHeld(name, resting);
        else ps.bind(name, resting);
        slotOfKey[key % kMidiKeyCount] = (int16_t)ps.getSlot(name);
    }
}

inline bool dispatchMapMessage(ApcGrid& grid, const MidiMsg& msg, unsigned now, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if ((msg.channel != kMapChannel && msg.channel != kMapSynthChannel) || !(isNoteType(msg.type) || msg.type == kControlChange)) return false;
    const bool isRelease = isNoteType(msg.type) && !messagePressed(msg);
    if (!grid.followsTheMap() && !isRelease) return false;
    Sampler* const sampler = audio ? audio->sampler() : nullptr;
    Lv2Host* const homeFx = audio ? audio->homeFx() : nullptr;
    const int steps = (int)msg.d2 - kDialTurnCentre;
    if (msg.channel == kMapSynthChannel) {
        if (isRelease) return true;
        if (isNoteType(msg.type)) {
            if (msg.d1 == kSynthNextSoundNote) grid.stepSynthSound(1);
            else if (msg.d1 == kSynthAsItCameNote) grid.synthAsItCame();
        } else if (msg.d1 == kSynthFamilyCc) grid.stepSynthFamily(steps);
        else if (msg.d1 == kSynthSoundCc) grid.stepSynthSound(steps);
        else if (msg.d1 == kSynthKitCc) grid.stepKit(steps, sampler);
        else if (msg.d1 == kSoundNumberCc) grid.chooseSound(soundOfNumber(msg.d2), ps);
        else if (msg.d1 == kKitNumberCc) grid.chooseKit(kitOfNumber(msg.d2));
        else grid.turnSynthParameter(msg.d1, (float)steps * kFineDialTurn, ps);
        return true;
    }
    if (msg.type == kControlChange) {
        if (within(msg.d1, kMapLoopLevelFirstCc, kMapLoops)) grid.turnLoopLevel(msg.d1 - kMapLoopLevelFirstCc, (float)steps * kFineDialTurn, ps);
        else if (msg.d1 == kMapTempoCc) grid.turnTempo(steps, link);
        else if (msg.d1 == kMapWholeTempoLowBitsCc) grid.wholeTempoLowBits(msg.d2);
        else if (msg.d1 == kMapWholeTempoCc) grid.onWholeTempo(msg.d2, link);
        else if (msg.d1 == kMapSynthLevelCc) grid.turnSynthFader(SynthFader::Level, msg.d2);
        else if (msg.d1 == kMapDrumsLevelCc) grid.onDrumsLevel(msg.d2, ps);
        else if (msg.d1 == kMapSynthLengthCc) grid.turnSynthFader(SynthFader::Length, msg.d2);
        return true;
    }
    if (within(msg.d1, kMapDrumFirstNote, kMapDrums)) {
        if (isRelease) grid.onMapDrumRelease(msg.d1 - kMapDrumFirstNote, sampler);
        else grid.onMapDrum(msg.d1 - kMapDrumFirstNote, msg.d2, sampler);
    } else if (within(msg.d1, kMapLoopMeantFirstNote, kMapLoops)) {
        grid.onLoopMeant(msg.d1 - kMapLoopMeantFirstNote, !isRelease);
    } else if (msg.d1 == kMapAutomationHeldNote) {
        grid.onAutomationHeld(!isRelease, now);
    } else if (msg.d1 == kMapWholeLoopHeldNote) {
        grid.onWholeLoopHeld(!isRelease);
    } else if (msg.d1 == kMapEffectsHeldNote) {
        if (isRelease) grid.onEffectsRelease(ps, sampler, homeFx);
        else grid.onEffectsPress();
    } else if (within(msg.d1, kMapEffectKeyFirstNote, kEffectKeys)) {
        grid.onEffectKey(msg.d1 - kMapEffectKeyFirstNote, !isRelease, ps, homeFx);
    } else if (!isRelease && msg.d1 == kMapDropTakeNote) grid.dropRunningTake(now, ps, link, audio);
    else if (!isRelease && within(msg.d1, kMapLoadFirstNote, kMapPlaces)) grid.loadPlace(msg.d1 - kMapLoadFirstNote);
    else if (const int input = msg.d1 - kMapSwitchFirstNote - (int)StageSwitch::Input1; input >= 0 && input < kApcInputRouteCount) grid.onInputPad(input, !isRelease, ps);
    else if (!isRelease && within(msg.d1, kMapSwitchFirstNote, kStageSwitches)) grid.onStageSwitch(msg.d1 - kMapSwitchFirstNote, ps);
    return true;
}

inline void dispatchGridMessage(ApcGrid& grid, const MidiMsg& msg, unsigned now, ParamStore& ps, LinkBridge* link, AudioThread* audio,
                                const int16_t* slotOfKey) {
    const uint8_t type = msg.type;
    const uint8_t channel = msg.channel;
    const uint8_t d1 = msg.d1;
    const uint8_t d2 = msg.d2;
    if (audio) grid.attachSynth(audio->synth());

    if (channel == kMomentChannel) { grid.playMoment(d1, messagePressed(msg), ps, audio ? audio->homeFx() : nullptr); return; }
    if (channel == kHarmonyChannel) { if (messagePressed(msg)) grid.chooseHarmony(d1, ps); return; }
    if (dispatchMapMessage(grid, msg, now, ps, link, audio)) return;
    if (type == 0xB0 && d1 == 64) { grid.onSustainPedal(d2 >= 64, ps, audio ? audio->sampler() : nullptr); return; }
    if (channel == 0) {
        if (d1 == kApcBtnShift) {
            if (type == 0x90 && d2 > 0) { grid.onShiftPress(ps); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onShiftRelease(ps); return; }
        }
        if (d1 == kApcLiveLedNote && isNoteType(type) && grid.followsTheMap()) { grid.setLive(messagePressed(msg), ps); return; }
        if (d1 == kApcLiveLedNote && isNoteType(type)) {
            if (messagePressed(msg)) grid.onLivePress(now, ps);
            else grid.onLiveRelease(now, ps);
            return;
        }
        if (type == 0xB0 && d1 == 1)  { grid.onModWheel(d2, ps); return; }
        if (type == 0xB0 && d1 == kApcSynthModulationCc) { grid.onSynthModulation(d2); return; }
        if (type == kControlChange && d1 == kApcTouchedLoopVolumeCc) { grid.onTouchedLoopVolume(d2, ps); return; }
        if (type == kControlChange && d1 == kApcAllLoopsVolumeCc) { grid.onAllLoopsVolume(d2, ps); return; }
        if (type == kControlChange && d1 == kApcLpSlopeCc) { grid.onSlopeFader(d2, ps); return; }
        if (d1 == kApcTapTempoNote && isNoteType(type)) { if (messagePressed(msg)) grid.onTapTempo(currentPressMicros(), link); return; }
        if (d1 == kApcReceiverTransportNote && isNoteType(type)) { if (messagePressed(msg)) toggleClockReceivers(); return; }
        if (type == 0xB0 && d1 == 52) { grid.onAbsolutePitch(d2, ps); return; }
        if (type == 0xB0 && (d1 == 48 || d1 == 49 || d1 == 50 || d1 == 51 || d1 == 53 || d1 == 54 || d1 == 55 || d1 == 57)) {
            grid.onFxKnobCC((int)d1, d2, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
            return;
        }
        if (d1 == kApcUndoNote && isNoteType(type)) { if (messagePressed(msg)) grid.onUndo(ps, link, audio); return; }
        if (d1 == kApcPunchNote && isNoteType(type)) {
            if (messagePressed(msg)) grid.onPunchPress(now, ps, link, audio);
            else grid.onPunchRelease(now, ps, link, audio);
            return;
        }
        if (d1 >= kApcHoldPageFirstNote && d1 <= kApcHoldPageLastNote && isNoteType(type)) {
            if (messagePressed(msg)) grid.holdPage(d1 - kApcHoldPageFirstNote);
            else grid.letGoOfPage(d1 - kApcHoldPageFirstNote);
            return;
        }
        if (d1 == kApcHoldStationNote && isNoteType(type)) {
            if (messagePressed(msg)) grid.holdPage(grid.secondPageOfTheStation());
            else grid.letGoOfPage(grid.secondPageOfTheStation());
            return;
        }
        if (d1 == kApcStopOrPlayNote && isNoteType(type)) { if (messagePressed(msg)) grid.onStopOrPlay(now, ps, link, audio); return; }
        if (d1 == kApcNextStationNote && isNoteType(type)) { if (messagePressed(msg)) grid.onNextStation(now, ps); return; }
        const DialTurn turn = dialTurnOf(msg);
        if (turn.set == DialSet::Played || turn.set == DialSet::Station) {
            Sampler* const sampler = audio ? audio->sampler() : nullptr;
            Lv2Host* const homeFx = audio ? audio->homeFx() : nullptr;
            if (turn.set == DialSet::Played) grid.turnPlayedDial(turn.dial, turn.by, ps, sampler, homeFx);
            else grid.turnStationDial(turn.dial, turn.by, ps, sampler, homeFx);
            return;
        }
        if (type == kControlChange && d1 >= kApcDialTurnFirstCc && d1 < kApcDialTurnFirstCc + kFxKnobCount) {
            grid.turnDialBy(d1 - kApcDialTurnFirstCc, (int)d2 - kDialTurnCentre, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
            return;
        }
        if (d1 >= 82 && d1 <= 86) {
            if (type == 0x90 && d2 > 0) { grid.onMicrorepeatOn((int)d1, ps); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onMicrorepeatOff((int)d1, ps); return; }
        }
        if ((d1 == kApcBtnDubFx || d1 == kApcBtnBuild || d1 == kApcBtnCloud) && isNoteType(type)) {
            const FxBank station = d1 == kApcBtnDubFx ? FxBank::Dub : d1 == kApcBtnBuild ? FxBank::Build : FxBank::Cloud;
            if (messagePressed(msg)) grid.onStationPress(station, now, ps);
            else grid.onStationRelease(station, now, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
            return;
        }
        if (d1 == kApcHoldBigMovesNote && isNoteType(type)) {
            if (messagePressed(msg)) grid.onBigMovesPress();
            else grid.onBigMovesRelease(ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
            return;
        }
        if (d1 == 65) {
            if (type == 0x90 && d2 > 0) { grid.onSamplerBtn65Press(audio ? audio->sampler() : nullptr); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onSamplerBtn65Release(audio ? audio->sampler() : nullptr); return; }
        }
        if (d1 == 66) {
            if (type == 0x90 && d2 > 0) { grid.onSamplerBtn66Press(now, audio ? audio->sampler() : nullptr); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onSamplerBtn66Release(now, audio ? audio->sampler() : nullptr); return; }
        }
        if (d1 == kApcPadAutomation) {
            if (type == 0x90 && d2 > 0) { grid.onAutomationPress(now); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onAutomationRelease(now); return; }
        }
        if (d1 == 15 || d1 == 23 || d1 == 31 || d1 == 39) {
            if (type == 0x90 && d2 > 0) { grid.onShuffleButtonPress((int)d1, ps, link); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onShuffleButtonRelease((int)d1, ps); return; }
        }
        if (d1 < kApcRows * kApcCols) {
            if (type == 0x90 && d2 > 0) { grid.onPadPress((int)d1, now, ps, link, audio); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onPadRelease((int)d1, now, ps, link, audio); return; }
        }
        if (d1 == kApcBtnStopAll && isNoteType(type)) {
            if (messagePressed(msg)) grid.onStopAllPress(now, ps, link, audio);
            else grid.onStopAllRelease(ps, audio ? audio->homeFx() : nullptr);
            return;
        }
        if (type == 0x90 && d2 > 0 && d1 == kApcBtnRec) { grid.onRecPress(ps, audio); return; }
        if (d1 == 0x5B) {
            if (type == 0x90 && d2 > 0) { grid.onClearAll(now, true, ps, link, audio); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onClearAll(now, false, ps, link, audio); return; }
        }
    }

    if (isKeysTakeKey(channel, d1) && isNoteType(type)) {
        Sampler* const sampler = audio ? audio->sampler() : nullptr;
        if (d1 == kKeysTakeKeepNote) { if (messagePressed(msg)) grid.onKeysTakeKept(sampler); }
        else if (messagePressed(msg)) grid.onKeysTakeOnTrial(sampler);
        else grid.onSamplerBtn65Release(sampler);
        return;
    }

    if (channel == kApcKeybedChannel && isNoteType(type) && grid.heldPage() >= 0) {
        const int first = d1 >= kKeybedGridBase ? kKeybedGridBase : kApcFirstDrumKey;
        const int key = (int)d1 - first;
        if (key >= 0 && key < 2 * kFxKnobCount) {
            if (messagePressed(msg)) {
                const int dial = key % kFxKnobCount;
                const int steps = key < kFxKnobCount ? 8 : -8;
                grid.turnDialBy(dial, steps, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
            }
            return;
        }
    }

    if (channel == 1) {
        if (type == 0x90 && d2 > 0) { grid.onKeybedNoteOn((int)d1, (int)d2, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr, now); return; }
        if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onKeybedNoteOff((int)d1, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr); return; }
    }

    uint32_t key = 0; float val = 0;
    if (type == 0xB0) { key = controlMapKey(false, d1); val = d2 / 127.0f; }
    else if (type == 0x90 && d2 > 0) { key = controlMapKey(true, d1); val = 1.0f; }
    else if (type == 0x80 || (type == 0x90 && d2 == 0)) { key = controlMapKey(true, d1); val = 0.0f; }
    else return;
    if (!slotOfKey) return;
    ps.publishBySlot(slotOfKey[key], val);
}

}

#endif

#ifndef ALOOP_GRID_DISPATCH_H
#define ALOOP_GRID_DISPATCH_H

#include "apc_grid.h"
#include "controller_profile.h"
#include "looper_commands.h"
#include "receiver_transport.h"
#include "../dsp/audio_thread.h"
#include "../portal/keys_take.h"

#include <cstdint>

namespace aloop {

inline uint32_t controlMapKey(bool isNote, int num) { return ((uint32_t)isNote << 8) | (uint32_t)(num & 0xFF); }

inline void dispatchGridMessage(ApcGrid& grid, const MidiMsg& msg, unsigned now, ParamStore& ps, LinkBridge* link, AudioThread* audio,
                                const int16_t* slotOfKey) {
    const uint8_t type = msg.type;
    const uint8_t channel = msg.channel;
    const uint8_t d1 = msg.d1;
    const uint8_t d2 = msg.d2;
    if (audio) grid.attachSynth(audio->synth());

    if (type == 0xB0 && d1 == 64) { grid.onSustainPedal(d2 >= 64, ps, audio ? audio->sampler() : nullptr); return; }
    if (channel == 0) {
        if (d1 == kApcBtnShift) {
            if (type == 0x90 && d2 > 0) { grid.onShiftPress(ps); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onShiftRelease(ps); return; }
        }
        if (d1 == kApcLiveLedNote && type == 0x90 && d2 > 0) { grid.onLiveEngageToggle(ps); return; }
        if (type == 0xB0 && d1 == 1)  { grid.onModWheel(d2, ps); return; }
        if (type == 0xB0 && d1 == kApcSynthModulationCc) { grid.onSynthModulation(d2); return; }
        if (type == kControlChange && d1 == kApcTouchedLoopVolumeCc) { grid.onTouchedLoopVolume(d2, ps); return; }
        if (type == kControlChange && d1 == kApcAllLoopsVolumeCc) { grid.onAllLoopsVolume(d2, ps); return; }
        if (d1 == kApcTapTempoNote && isNoteType(type)) { if (messagePressed(msg)) grid.onTapTempo(currentPressMicros(), link); return; }
        if (d1 == kApcReceiverTransportNote && isNoteType(type)) { if (messagePressed(msg)) toggleClockReceivers(); return; }
        if (type == 0xB0 && d1 == 52) { grid.onAbsolutePitch(d2, ps); return; }
        if (type == 0xB0 && (d1 == 48 || d1 == 49 || d1 == 50 || d1 == 51 || d1 == 53 || d1 == 54 || d1 == 55 || d1 == 57)) {
            grid.onFxKnobCC((int)d1, d2, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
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
        if (d1 == kApcBtnDubFx    && type == 0x90 && d2 > 0) { grid.onDubFxPress(now, ps); return; }
        if (d1 == kApcBtnLofiFx) {
            if (type == 0x90 && d2 > 0) { grid.onLofiFxPress(now, ps, audio ? audio->sampler() : nullptr); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onLofiFxRelease(now, ps, audio ? audio->sampler() : nullptr); return; }
        }
        if (d1 == kApcBtnGuitarFx) {
            if (type == 0x90 && d2 > 0) { grid.onGuitarFxPress(now, ps); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onGuitarFxRelease(ps); return; }
        }
        if (d1 == 65) {
            if (type == 0x90 && d2 > 0) { grid.onSamplerBtn65Press(audio ? audio->sampler() : nullptr); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onSamplerBtn65Release(audio ? audio->sampler() : nullptr); return; }
        }
        if (d1 == 66) {
            if (type == 0x90 && d2 > 0) { grid.onSamplerBtn66Press(now, audio ? audio->sampler() : nullptr); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onSamplerBtn66Release(audio ? audio->sampler() : nullptr); return; }
        }
        if (d1 == kApcPadGateMod) {
            if (type == 0x90 && d2 > 0) { grid.onGateModPress(); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onGateModRelease(); return; }
        }
        if (d1 == 15 || d1 == 23 || d1 == 31 || d1 == 39) {
            if (type == 0x90 && d2 > 0) { grid.onShuffleButtonPress((int)d1, ps); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onShuffleButtonRelease((int)d1, ps); return; }
        }
        if (d1 < kApcRows * kApcCols) {
            if (type == 0x90 && d2 > 0) { grid.onPadPress((int)d1, now, ps, link, audio); return; }
            if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onPadRelease((int)d1, now, ps, link, audio); return; }
        }
        if (type == 0x90 && d2 > 0 && d1 == kApcBtnStopAll) { grid.onStopImmediate(now, ps, link, audio); return; }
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

    if (channel == 1) {
        if (type == 0x90 && d2 > 0) { grid.onKeybedNoteOn((int)d1, (int)d2, ps, audio ? audio->sampler() : nullptr); return; }
        if (type == 0x80 || (type == 0x90 && d2 == 0)) { grid.onKeybedNoteOff((int)d1, ps, audio ? audio->sampler() : nullptr); return; }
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

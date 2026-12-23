#ifndef ALOOP_OWN_SEQUENCER_GUARD_H
#define ALOOP_OWN_SEQUENCER_GUARD_H

#include "controller_profile.h"
#include "two_mode_keyboard.h"

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>

namespace aloop {

class OwnSequencerGuard {
public:
    static constexpr int64_t kPressureProvesWithinMicros = 80000;
    static constexpr int64_t kRecoveryFollowsStopWithinMicros = 100000;
    static constexpr uint8_t kAllSoundOffCc = 120;
    static constexpr uint8_t kAllNotesOffCc = 123;

    explicit OwnSequencerGuard(const ControllerProfile& p, bool sequencePlays = false) : m_guards(p.playsItsOwnSequence), m_hasTwoModes(p.hasItsOwnSynthMode), m_padChannels(p.pressureProvesPadsOn), m_sequencePlays(sequencePlays) {
        for (auto& channel : m_waitingSince) for (auto& at : channel) at = kNotWaiting;
        if (!m_guards) return;
        ControllerSurface surface(p);
        for (int channel = 0; channel < 16; channel++) for (int note = 0; note < 128; note++) {
            MidiMsg out[ControllerSurface::kMaxOut];
            if (!padsOn((uint8_t)channel) || surface.map({ kNoteOn, (uint8_t)channel, (uint8_t)note, 127 }, out) != 1 || !isNoteType(out[0].type)) continue;
            m_shifts[channel].set((size_t)note, out[0].d1 == kApcBtnShift);
            m_harmlessWithShift[channel].set((size_t)note, out[0].d1 == kApcBtnClearAllNote || out[0].d1 == kApcBtnLofiFx);
        }
    }

    bool sequencePlays() const { return m_sequencePlays; }
    const TwoModeKeyboard& twoModes() const { return m_twoModes; }
    void resumeModes(const TwoModeKeyboard& before, int64_t atMicros) {
        m_twoModes = before;
        m_twoModes.linkReturned(atMicros);
    }
    void wasAwayLong() { m_twoModes.wasAwayLong(); }
    void finishesRecordings(std::function<bool(const MidiMsg&)> finishes) { m_finishes = std::move(finishes); }
    void keyboardTells(bool controlsPlayUs) { m_twoModes.tells(controlsPlayUs); }
    void keyboardLeavesForItsSynth() { m_twoModes.leavesForItsSynth(); }
    bool keyboardTellsUs() const { return m_hasTwoModes && m_twoModes.isTelling(); }
    void keyboardStopsTelling() { m_twoModes.stopsTelling(); }
    void toggleKeyboardPattern() { if (m_hasTwoModes) m_twoModes.togglePattern(); }
    void shareModes(const TwoModeKeyboard& onTheOtherPort) {
        m_twoModes = onTheOtherPort;
        m_twoModes.playsOnAnotherPort();
    }
    bool wouldTake(const MidiMsg& in, int64_t atMicros) { return !m_hasTwoModes || m_twoModes.admits(in, atMicros); }

    void tempoByte(uint8_t byte, int64_t atMicros) {
        if (m_hasTwoModes) m_twoModes.realtime(byte, atMicros);
        if (!isTransportByte(byte)) return;
        if (byte != kTransportStop) { m_sequencePlays = true; return; }
        if (m_sequencePlays) m_stoppedAt = atMicros;
        m_sequencePlays = false;
    }

    template <class Abandon, class Emit>
    void take(const MidiMsg& in, int64_t atMicros, Abandon&& abandonGestures, Emit&& emit) {
        if (m_hasTwoModes && m_twoModes.onlyFinishes() && m_finishes && (in.channel & 15) == TwoModeKeyboard::kPadsChannel && isNoteType(in.type) && messagePressed(in) && m_finishes(in)) {
            m_twoModes.holdsPad(in.d1);
            emit(in, atMicros);
            return;
        }
        const bool pressesKey = isNoteType(in.type) && messagePressed(in) && (in.channel & 15) != TwoModeKeyboard::kPadsChannel;
        const int stillHeldOn = m_hasTwoModes && pressesKey ? m_twoModes.channelHolding(in.d1) : TwoModeKeyboard::kNoChannel;
        if (m_hasTwoModes && !m_twoModes.admits(in, atMicros)) return;
        if (stillHeldOn != TwoModeKeyboard::kNoChannel) {
            m_twoModes.releaseWasLost(stillHeldOn, in);
            emit(MidiMsg{ kNoteOff, (uint8_t)stillHeldOn, in.d1, 0 }, atMicros);
        }
        if (!m_guards) { emit(in, atMicros); return; }
        const uint8_t channel = in.channel & 15, note = in.d1 & 127;
        if (in.type == kControlChange && (in.d1 == kAllSoundOffCc || in.d1 == kAllNotesOffCc)) {
            if (m_stoppedAt != kNotWaiting && atMicros - m_stoppedAt <= kRecoveryFollowsStopWithinMicros) m_sequencePlays = true;
            releaseChannel(channel, atMicros, abandonGestures, emit);
            return;
        }
        const bool padsHere = padsOn(channel);
        if (in.type == kChannelPressure && padsHere) {
            const bool fingerArrives = in.d1 > 0 && m_pressure[channel] == 0;
            m_pressure[channel] = in.d1;
            if (fingerArrives && m_held[channel].none()) proveTheOnlyWaitingPad(channel, atMicros, emit);
            return;
        }
        if (!isNoteType(in.type)) { emit(in, atMicros); return; }
        if (!messagePressed(in)) {
            m_waitingSince[channel][note] = kNotWaiting;
            if (!m_held[channel].test(note)) return;
            m_held[channel].reset(note);
            emit(in, atMicros);
            return;
        }
        const bool withShift = !m_sequencePlays && m_harmlessWithShift[channel].test(note) && (m_held[channel] & m_shifts[channel]).any();
        if (padsHere && !withShift) {
            m_waitingSince[channel][note] = atMicros;
            m_velocity[channel][note] = in.d2;
            return;
        }
        if (m_sequencePlays) return;
        m_held[channel].set(note);
        emit(in, atMicros);
    }

private:
    static constexpr int64_t kNotWaiting = INT64_MIN / 2;

    bool padsOn(uint8_t channel) const { return (m_padChannels >> channel) & 1; }

    template <class Emit>
    void proveTheOnlyWaitingPad(uint8_t channel, int64_t atMicros, Emit&& emit) {
        int only = -1, waiting = 0;
        for (int note = 0; note < 128; note++) {
            if (m_waitingSince[channel][note] == kNotWaiting) continue;
            only = note;
            waiting++;
        }
        if (only < 0) return;
        const int64_t struckAt = m_waitingSince[channel][only];
        if (waiting == 1) m_waitingSince[channel][only] = kNotWaiting;
        if (waiting != 1 || atMicros - struckAt > kPressureProvesWithinMicros) return;
        m_held[channel].set((size_t)only);
        emit(MidiMsg{ kNoteOn, channel, (uint8_t)only, m_velocity[channel][only] }, struckAt);
    }

    template <class Abandon, class Emit>
    void releaseChannel(uint8_t channel, int64_t atMicros, Abandon&& abandonGestures, Emit&& emit) {
        for (auto& at : m_waitingSince[channel]) at = kNotWaiting;
        m_pressure[channel] = 0;
        if (m_held[channel].none()) return;
        abandonGestures();
        for (int note = 0; note < 128; note++) {
            if (!m_held[channel].test((size_t)note)) continue;
            m_held[channel].reset((size_t)note);
            emit(MidiMsg{ kNoteOff, channel, (uint8_t)note, 0 }, atMicros);
        }
    }

    std::function<bool(const MidiMsg&)> m_finishes;
    bool             m_guards;
    bool             m_hasTwoModes;
    TwoModeKeyboard  m_twoModes;
    uint16_t         m_padChannels;
    bool             m_sequencePlays = false;
    int64_t          m_stoppedAt = kNotWaiting;
    std::bitset<128> m_held[16];
    std::bitset<128> m_shifts[16];
    std::bitset<128> m_harmlessWithShift[16];
    uint8_t          m_pressure[16] = {};
    int64_t          m_waitingSince[16][128];
    uint8_t          m_velocity[16][128] = {};
};

class ModesAcrossLinks {
public:
    static constexpr int64_t kOutlivesLinkMicros = 10000000;

    void leave(const ControllerProfile& profile, const OwnSequencerGuard& guard, int64_t atMicros) {
        if (profile.hasItsOwnSynthMode) m_leftBy[&profile] = Left{ guard.twoModes(), atMicros };
    }
    void resume(const ControllerProfile& profile, OwnSequencerGuard& guard, int64_t atMicros) const {
        const auto left = m_leftBy.find(&profile);
        if (left == m_leftBy.end()) return;
        if (atMicros - left->second.atMicros < kOutlivesLinkMicros) guard.resumeModes(left->second.modes, atMicros);
        else if (left->second.modes.playedUs()) guard.wasAwayLong();
    }

private:
    struct Left {
        TwoModeKeyboard modes;
        int64_t atMicros = 0;
    };
    std::map<const ControllerProfile*, Left> m_leftBy;
};

}

#endif

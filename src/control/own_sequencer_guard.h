#ifndef ALOOP_OWN_SEQUENCER_GUARD_H
#define ALOOP_OWN_SEQUENCER_GUARD_H

#include "controller_profile.h"

#include <bitset>
#include <cstdint>

namespace aloop {

class OwnSequencerGuard {
public:
    static constexpr int64_t kPressureProvesWithinMicros = 80000;
    static constexpr int64_t kRecoveryFollowsStopWithinMicros = 100000;
    static constexpr uint8_t kAllSoundOffCc = 120;
    static constexpr uint8_t kAllNotesOffCc = 123;

    explicit OwnSequencerGuard(const ControllerProfile& p) : m_guards(p.playsItsOwnSequence), m_padChannels(p.pressureProvesPadsOn) {
        for (auto& channel : m_waitingSince) for (auto& at : channel) at = kNotWaiting;
    }

    void transport(uint8_t transportByte, int64_t atMicros) {
        if (transportByte != kTransportStop) { m_sequencePlays = true; return; }
        if (m_sequencePlays) m_stoppedAt = atMicros;
        m_sequencePlays = false;
    }

    template <class Abandon, class Emit>
    void take(const MidiMsg& in, int64_t atMicros, Abandon&& abandonGestures, Emit&& emit) {
        if (!m_guards) { emit(in, atMicros); return; }
        const uint8_t channel = in.channel & 15, note = in.d1 & 127;
        if (in.type == kControlChange && (in.d1 == kAllSoundOffCc || in.d1 == kAllNotesOffCc)) {
            if (m_stoppedAt != kNotWaiting && atMicros - m_stoppedAt <= kRecoveryFollowsStopWithinMicros) m_sequencePlays = true;
            releaseChannel(channel, atMicros, abandonGestures, emit);
            return;
        }
        const bool padsHere = (m_padChannels >> channel) & 1;
        if (in.type == kChannelPressure && padsHere) {
            if (in.d1 > 0) provePads(channel, atMicros, emit);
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
        if (padsHere && (m_sequencePlays || m_held[channel].none())) {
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

    template <class Emit>
    void provePads(uint8_t channel, int64_t atMicros, Emit&& emit) {
        std::bitset<128> justStruck;
        for (int note = 0; note < 128; note++) justStruck[(size_t)note] = atMicros - m_waitingSince[channel][note] <= kPressureProvesWithinMicros;
        const bool anyMayBeThePattern = m_sequencePlays && justStruck.count() > 1;
        for (int note = 0; note < 128; note++) {
            if (!justStruck[(size_t)note]) continue;
            const int64_t struckAt = m_waitingSince[channel][note];
            m_waitingSince[channel][note] = kNotWaiting;
            if (anyMayBeThePattern) continue;
            m_held[channel].set((size_t)note);
            emit(MidiMsg{ kNoteOn, channel, (uint8_t)note, m_velocity[channel][note] }, struckAt);
        }
    }

    template <class Abandon, class Emit>
    void releaseChannel(uint8_t channel, int64_t atMicros, Abandon&& abandonGestures, Emit&& emit) {
        for (auto& at : m_waitingSince[channel]) at = kNotWaiting;
        if (m_held[channel].none()) return;
        abandonGestures();
        for (int note = 0; note < 128; note++) {
            if (!m_held[channel].test((size_t)note)) continue;
            m_held[channel].reset((size_t)note);
            emit(MidiMsg{ kNoteOff, channel, (uint8_t)note, 0 }, atMicros);
        }
    }

    bool             m_guards;
    uint16_t         m_padChannels;
    bool             m_sequencePlays = false;
    int64_t          m_stoppedAt = kNotWaiting;
    std::bitset<128> m_held[16];
    int64_t          m_waitingSince[16][128];
    uint8_t          m_velocity[16][128] = {};
};

}

#endif

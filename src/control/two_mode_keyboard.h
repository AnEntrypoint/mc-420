#ifndef ALOOP_TWO_MODE_KEYBOARD_H
#define ALOOP_TWO_MODE_KEYBOARD_H

#include "controller_profile.h"

#include <algorithm>
#include <climits>
#include <cstdint>

namespace aloop {

class TwoModeKeyboard {
public:
    static constexpr int64_t kBurstMicros = 100000;
    static constexpr int64_t kAnswersOurStopMicros = 1000000;
    static constexpr int64_t kLeadsWithinMicros = 1500000;
    static constexpr int64_t kTracksRestWithinMicros = 4000000;
    static constexpr uint8_t kKeysChannelAtPowerOn = 0;
    static constexpr int kTracks = 4;
    static constexpr uint8_t kPadsChannel = 9;
    static constexpr uint8_t kFirstKnobCc = 20;
    static constexpr uint8_t kLastKnobCc = 35;
    static constexpr uint8_t kFirstFaderCc = 70;
    static constexpr uint8_t kLastFaderCc = 77;

    enum class Mode : uint8_t { Unknown, ItsOwnSynth, PlaysUs, StoppedOrLeft };

    Mode mode() const { return m_mode; }
    bool patternWanted() const { return m_patternWanted; }

    void togglePattern(int64_t atMicros) {
        m_patternWanted = !m_patternWanted;
        if (!m_patternWanted) m_stopToldAt = atMicros;
    }

    void linkReturned(int64_t atMicros) {
        m_patternWanted = false;
        m_offs = 0;
        m_pulseAt = kNever;
        m_stopToldAt = atMicros;
    }

    void realtime(uint8_t byte, int64_t atMicros) {
        m_pulseAt = atMicros;
        if (!isTransportByte(byte)) return;
        m_sequencePlays = byte != kTransportStop;
        if (m_sequencePlays) return;
        m_stoppedAt = atMicros;
        m_otherTrackAt = kNever;
        if (m_mode == Mode::StoppedOrLeft && atMicros - m_uncertainSince <= kBurstMicros) m_mode = Mode::PlaysUs;
    }

    bool admits(const MidiMsg& in, int64_t atMicros) {
        const uint8_t channel = in.channel & 15;
        if (ControllerSurface::letsEverythingGo(in)) { notesOff(channel, atMicros); return false; }
        const bool isNote = isNoteType(in.type);
        if (isNote && !messagePressed(in)) return true;
        if (isKnobOrFader(in, channel)) { m_mode = Mode::PlaysUs; return true; }
        if (m_mode == Mode::ItsOwnSynth) return false;
        if (isNote && channel >= kTracks && !(channel == kPadsChannel && m_mode == Mode::Unknown)) m_mode = Mode::PlaysUs;
        if (m_mode != Mode::PlaysUs) return false;
        if (!isNote || channel >= kTracks) return true;
        if (channel != kKeysChannelAtPowerOn) { m_otherTrackAt = atMicros; return false; }
        return leads(atMicros) && !m_sequencePlays && atMicros - m_otherTrackAt > kTracksRestWithinMicros;
    }

private:
    static bool isKnobOrFader(const MidiMsg& in, uint8_t channel) {
        return in.type == kControlChange && channel == 0
            && ((in.d1 >= kFirstKnobCc && in.d1 <= kLastKnobCc) || (in.d1 >= kFirstFaderCc && in.d1 <= kLastFaderCc));
    }

    bool leads(int64_t atMicros) const { return atMicros - m_pulseAt <= kLeadsWithinMicros; }

    void notesOff(uint8_t channel, int64_t atMicros) {
        if (m_offs > 0 && atMicros - m_firstOffAt > kBurstMicros) m_offs = 0;
        if (m_offs == 0) m_firstOffAt = atMicros;
        m_offChannels[m_offs++] = channel;
        if (m_offs < kTracks) return;
        m_offs = 0;
        const uint8_t* c = m_offChannels;
        if (std::all_of(c, c + kTracks, [c](uint8_t each) { return each == c[0]; })) { m_mode = Mode::PlaysUs; return; }
        bool isEveryTrack = true;
        for (int track = 0; track < kTracks; track++) isEveryTrack = isEveryTrack && c[track] == track;
        const bool certainlyAStop = isEveryTrack && (atMicros - m_stoppedAt <= kBurstMicros || atMicros - m_stopToldAt <= kAnswersOurStopMicros);
        if (!isEveryTrack) m_mode = Mode::ItsOwnSynth;
        if (certainlyAStop || m_mode != Mode::PlaysUs) return;
        m_mode = Mode::StoppedOrLeft;
        m_uncertainSince = atMicros;
    }

    static constexpr int64_t kNever = INT64_MIN / 2;

    Mode    m_mode = Mode::Unknown;
    bool    m_sequencePlays = false;
    bool    m_patternWanted = false;
    int     m_offs = 0;
    uint8_t m_offChannels[kTracks] = {};
    int64_t m_firstOffAt = kNever;
    int64_t m_pulseAt = kNever;
    int64_t m_otherTrackAt = kNever;
    int64_t m_stoppedAt = kNever;
    int64_t m_stopToldAt = kNever;
    int64_t m_uncertainSince = kNever;
};

}

#endif

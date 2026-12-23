#ifndef ALOOP_TWO_MODE_KEYBOARD_H
#define ALOOP_TWO_MODE_KEYBOARD_H

#include "controller_profile.h"

#include <bitset>
#include <climits>
#include <cstdint>

namespace aloop {

class TwoModeKeyboard {
public:
    static constexpr int64_t kBurstGoesOnWithinMicros = 50000;
    static constexpr int64_t kSwitchTakesAtMostMicros = 25000;
    static constexpr int64_t kLeadsWithinMicros = 1500000;
    static constexpr int64_t kTracksRestWithinMicros = 4000000;
    static constexpr int kQuietPulsesProveRest = 384;
    static constexpr int kNoChannel = -1;
    static constexpr int kChannels = 16;
    static constexpr int kSwitchLength = 4;
    static constexpr int kStopLength = 8;
    static constexpr uint8_t kKeysChannelAtPowerOn = 0;
    static constexpr uint8_t kPadsChannel = 9;
    static constexpr uint8_t kFirstChannelOnlyKeysUse = 12;
    static constexpr uint8_t kFunctionsChannel = 15;
    static constexpr uint8_t kFirstKnobCc = 20;
    static constexpr uint8_t kLastKnobCc = 35;
    static constexpr uint8_t kFirstFaderCc = 70;
    static constexpr uint8_t kLastFaderCc = 77;

    enum class Mode : uint8_t { Unknown, ItsOwnSynth, PlaysUs };

    Mode mode() const { return m_mode; }
    bool patternWanted() const { return m_patternWanted; }
    bool stoppedByItself() const { return m_stoppedByItself; }
    void togglePattern() {
        m_patternWanted = !m_patternWanted;
        m_stoppedByItself = false;
    }
    void playsOnAnotherPort() {
        stopsTelling();
        forgetHeld();
    }

    void tells(bool controlsPlayUs) {
        m_tells = true;
        m_controlsPlayUs = controlsPlayUs;
    }
    void leavesForItsSynth() {
        m_tells = false;
        m_mode = Mode::ItsOwnSynth;
        m_drumsOnPadsChannel = true;
        forgetHeld();
    }
    bool isTelling() const { return m_tells; }
    void stopsTelling() {
        if (!m_tells) return;
        m_tells = false;
        m_mode = Mode::PlaysUs;
        m_drumsOnPadsChannel = false;
    }
    bool playedUs() const { return m_tells || m_mode == Mode::PlaysUs || onlyFinishes(); }
    void wasAwayLong() { m_playedUsLongAgo = true; }
    bool onlyFinishes() const { return !m_tells && m_mode == Mode::Unknown && m_playedUsLongAgo; }
    void holdsPad(uint8_t note) { m_held[kPadsChannel].set(note & 127); }

    int channelHolding(uint8_t note) const {
        for (int channel = 0; channel < kChannels; channel++)
            if (channel != kPadsChannel && m_held[channel].test(note & 127)) return channel;
        return kNoChannel;
    }
    void releaseWasLost(int heldOn, const MidiMsg& pressedAgain) {
        if (heldOn != (pressedAgain.channel & 15)) m_held[heldOn].reset(pressedAgain.d1 & 127);
    }

    void linkReturned(int64_t atMicros) {
        settleBurst();
        stopsTelling();
        m_mayStillRun = m_mayStillRun || m_sequencePlays || m_patternWanted;
        if (m_mayStillRun) m_otherTrackAt = atMicros;
        m_quietPulses = 0;
        m_sequencePlays = m_sequenceKnown = m_patternWanted = m_stoppedByItself = false;
        m_pulseAt = kNever;
        forgetHeld();
    }

    void realtime(uint8_t byte, int64_t atMicros) {
        if (atMicros - m_pulseAt > kLeadsWithinMicros) m_quietPulses = 0;
        m_pulseAt = atMicros;
        if (!isTransportByte(byte)) {
            if (m_sequenceKnown || ++m_quietPulses < kQuietPulsesProveRest) return;
            m_sequenceKnown = true;
            m_mayStillRun = false;
            return;
        }
        m_sequencePlays = byte != kTransportStop;
        m_sequenceKnown = true;
        m_mayStillRun = false;
    }

    bool admits(const MidiMsg& in, int64_t atMicros) {
        const uint8_t channel = in.channel & 15, note = in.d1 & 127;
        if (m_offs > 0 && atMicros - m_lastOffAt > kBurstGoesOnWithinMicros) settleBurst();
        if (ControllerSurface::letsEverythingGo(in)) {
            forgetHeld();
            noteOffs(channel, atMicros);
            return false;
        }
        if (m_tells) return admitsAsTold(in, channel, note);
        const bool isNote = isNoteType(in.type);
        if (isNote && channel < kFirstChannelOnlyKeysUse && (channel != kPadsChannel || m_drumsOnPadsChannel)) m_quietPulses = 0;
        if (isNote && !messagePressed(in)) return releases(channel, note, atMicros);
        if (isKnobOrFader(in, channel)) {
            if (m_mode == Mode::Unknown) m_drumsOnPadsChannel = false;
            m_mode = Mode::PlaysUs;
            return true;
        }
        if (m_mode != Mode::PlaysUs) {
            if (isNote && channel == kPadsChannel) m_drumsOnPadsChannel = true;
            return false;
        }
        if (in.type == kPitchBend && channel != kPadsChannel) m_keysChannel = channel;
        if (!isNote) return true;
        if (!isPlayed(channel, atMicros)) {
            if (m_mayStillRun || !mayBeKeys(channel) || (channel == m_keysChannel && channel != kKeysChannelAtPowerOn && !tracksRestAt(atMicros))) m_otherTrackAt = atMicros;
            return false;
        }
        if (channel != kPadsChannel) m_keysChannel = channel;
        m_held[channel].set(note);
        return true;
    }

private:
    bool admitsAsTold(const MidiMsg& in, uint8_t channel, uint8_t note) {
        if (in.type == kControlChange && in.d1 == kSustainCc) return channel == kFirstChannelOnlyKeysUse;
        if (!isNoteType(in.type)) return m_controlsPlayUs && channel != kPadsChannel;
        if ( !messagePressed(in)) {
            const bool held = m_held[channel].test(note);
            m_held[channel].reset(note);
            return held;
        }
        if (channel == kFunctionsChannel ? !m_controlsPlayUs : channel != kPadsChannel && channel != kFirstChannelOnlyKeysUse) return false;
        m_held[channel].set(note);
        return true;
    }

    static constexpr int64_t kNever = INT64_MIN / 2;

    static bool isKnobOrFader(const MidiMsg& in, uint8_t channel) {
        return in.type == kControlChange && channel == 0
            && ((in.d1 >= kFirstKnobCc && in.d1 <= kLastKnobCc) || (in.d1 >= kFirstFaderCc && in.d1 <= kLastFaderCc));
    }

    bool mayBeKeys(int channel) const { return channel == m_keysChannel || channel == kKeysChannelAtPowerOn || channel == kPadsChannel; }

    bool tracksRestAt(int64_t atMicros) const { return atMicros - m_otherTrackAt > kTracksRestWithinMicros; }

    bool isPlayed(uint8_t channel, int64_t atMicros) const {
        const bool tracksRest = tracksRestAt(atMicros);
        if (channel == kPadsChannel) return !m_drumsOnPadsChannel || !(m_sequencePlays || m_patternWanted || (m_mayStillRun && !tracksRest));
        if (channel >= kFirstChannelOnlyKeysUse) return true;
        if (m_sequencePlays || atMicros - m_pulseAt > kLeadsWithinMicros) return false;
        return m_sequenceKnown || ((channel == m_keysChannel || channel == kKeysChannelAtPowerOn) && tracksRest);
    }

    bool releases(uint8_t channel, uint8_t note, int64_t atMicros) {
        if (m_held[channel].test(note)) { m_held[channel].reset(note); return true; }
        if (channel == kPadsChannel || !isPlayed(channel, atMicros)) return false;
        for (int pressedOn = 0; pressedOn < kChannels; pressedOn++) {
            if (pressedOn == kPadsChannel || !m_held[pressedOn].test(note)) continue;
            m_held[pressedOn].reset(note);
            return true;
        }
        return false;
    }

    void forgetHeld() { for (auto& notes : m_held) notes.reset(); }

    void noteOffs(uint8_t channel, int64_t atMicros) {
        if (m_offs == 0) {
            m_firstOffAt = atMicros;
            m_firstOffChannel = channel;
            m_offsAlike = m_offsCountUp = true;
            m_offsReachPads = false;
        }
        m_offsAlike = m_offsAlike && channel == m_firstOffChannel;
        m_offsCountUp = m_offsCountUp && (m_offs >= kStopLength || channel == m_offs);
        m_offsReachPads = m_offsReachPads || channel == kPadsChannel;
        m_offs++;
        m_lastOffAt = atMicros;
        if (m_offs == kSwitchLength && m_offsAlike && atMicros - m_firstOffAt <= kSwitchTakesAtMostMicros) {
            m_mode = Mode::PlaysUs;
            m_keysChannel = channel;
        }
        if (m_offs != kStopLength || !m_offsCountUp || !m_patternWanted) return;
        m_patternWanted = false;
        m_stoppedByItself = true;
    }

    void settleBurst() {
        const bool leavesControllerMode = m_offs >= kSwitchLength && m_offs < kStopLength && !m_offsAlike;
        m_offs = 0;
        if (!leavesControllerMode) return;
        m_mode = Mode::ItsOwnSynth;
        m_drumsOnPadsChannel = m_offsReachPads;
    }

    Mode    m_mode = Mode::Unknown;
    bool    m_tells = false;
    bool    m_controlsPlayUs = false;
    bool    m_playedUsLongAgo = false;
    bool    m_sequencePlays = false;
    bool    m_sequenceKnown = false;
    bool    m_mayStillRun = false;
    bool    m_patternWanted = false;
    bool    m_stoppedByItself = false;
    bool    m_drumsOnPadsChannel = false;
    bool    m_offsAlike = false;
    bool    m_offsCountUp = false;
    bool    m_offsReachPads = false;
    uint8_t m_keysChannel = 0;
    uint8_t m_firstOffChannel = 0;
    int     m_offs = 0;
    int64_t m_firstOffAt = kNever;
    int64_t m_lastOffAt = kNever;
    int64_t m_pulseAt = kNever;
    int64_t m_otherTrackAt = kNever;
    int     m_quietPulses = 0;
    std::bitset<128> m_held[kChannels];
};

}

#endif

#ifndef ALOOP_INPUT_EDGES_H
#define ALOOP_INPUT_EDGES_H

#include "controller_profile.h"

#include <array>
#include <bitset>
#include <cstdint>

namespace aloop {

class InputEdges {
public:
    static constexpr int kSources = 32;
    static constexpr int kKeys = kChannelsWithMeanings * 128;
    static constexpr int kNoSource = -1;
    static constexpr uint8_t kApcPitchCentre = 64;
    static constexpr int kLanes = 2;
    static constexpr int kKeyLane = 0;
    static constexpr int kPadLane = 1;
    static constexpr uint8_t kKeybedChannel = 1;
    static constexpr uint8_t kPadChannel = 9;

    static int laneOf(const MidiMsg& raw) { return raw.channel == kPadChannel ? kPadLane : kKeyLane; }

    int open() {
        for (int s = 0; s < kSources; s++) {
            if (m_open[s]) continue;
            m_open[s] = true;
            return s;
        }
        return kNoSource;
    }

    bool isFreshKey(int source, const MidiMsg& m, int lane) const {
        return valid(source) && m.channel == kKeybedChannel && m.type == kNoteOn && m.d2 > 0 && !m_held[source][lane].test((size_t)keyOf(m));
    }

    MidiMsg standsFor(int source, const MidiMsg& key, const MidiMsg& meant, int lane) {
        m_meaning[source][lane][key.d1 & 127] = (int16_t)keyOf(meant);
        return meant;
    }

    MidiMsg asItWasPressed(int source, const MidiMsg& m, int lane) {
        if (!valid(source) || m.channel != kKeybedChannel || !isNoteType(m.type)) return m;
        int16_t& meaning = m_meaning[source][lane][m.d1 & 127];
        if (meaning == kItself) return m;
        const MidiMsg meant{ m.type, (uint8_t)(meaning >> 7), (uint8_t)(meaning & 127), m.d2 };
        if (!messagePressed(m)) meaning = kItself;
        return meant;
    }

    bool retriggersKey(int source, const MidiMsg& m, int lane = kKeyLane) const {
        return valid(source) && m.type == kNoteOn && m.d2 > 0 && m.channel == kKeybedChannel && m_holders[keyOf(m)] > 0 && !m_held[source][lane].test((size_t)keyOf(m));
    }

    bool admit(int source, const MidiMsg& m, int lane = kKeyLane) {
        if (!valid(source)) return true;
        if (m.type == kControlChange && m.d1 == kSustainCc) return admitSustain(source, m.d2 >= 64);
        const bool on = m.type == kNoteOn && m.d2 > 0;
        const bool off = m.type == kNoteOff || (m.type == kNoteOn && m.d2 == 0);
        if (!on && !off) return true;
        const int key = keyOf(m);
        if (on) {
            if (m_held[source][lane].test((size_t)key)) return false;
            m_held[source][lane].set((size_t)key);
            return ++m_holders[key] == 1 || m.channel == kKeybedChannel;
        }
        if (!m_held[source][lane].test((size_t)key)) return false;
        m_held[source][lane].reset((size_t)key);
        return --m_holders[key] == 0;
    }

    template <class Emit>
    void close(int source, Emit&& emit) {
        if (!valid(source)) return;
        letGo(source, emit);
        m_open[source] = false;
    }

    template <class Emit>
    void letGo(int source, Emit&& emit) {
        if (!valid(source)) return;
        for (int at = 0; at < kKeys * kLanes; at++) {
            const int key = at % kKeys, lane = at / kKeys;
            if (key < 128) m_meaning[source][lane][key] = kItself;
            if (!m_held[source][lane].test((size_t)key)) continue;
            m_held[source][lane].reset((size_t)key);
            if (--m_holders[key] == 0) emit(MidiMsg{ kNoteOff, (uint8_t)(key >> 7), (uint8_t)(key & 127), 0 });
        }
        if (m_sustain[source]) {
            m_sustain[source] = false;
            if (--m_sustainHolders == 0) emit(MidiMsg{ kControlChange, 0, kSustainCc, 0 });
        }
        if (m_bent[source]) {
            m_bent[source] = false;
            emit(MidiMsg{ kControlChange, 0, kApcAbsolutePitchCc, kApcPitchCentre });
        }
    }

    void bent(int source, bool away) { if (valid(source)) m_bent[source] = away; }

    bool wouldChangeAnythingByLettingGo(int source) const { return holdsAnything(source) || (valid(source) && m_bent[source]); }

    bool holdsAnything(int source) const {
        return valid(source) && (m_held[source][kKeyLane].any() || m_held[source][kPadLane].any() || m_sustain[source]);
    }

private:
    bool valid(int source) const { return source >= 0 && source < kSources && m_open[source]; }
    static int keyOf(const MidiMsg& m) { return ((m.channel % kChannelsWithMeanings) << 7) | (m.d1 & 127); }

    bool admitSustain(int source, bool down) {
        if (down == m_sustain[source]) return false;
        m_sustain[source] = down;
        return down ? ++m_sustainHolders == 1 : --m_sustainHolders == 0;
    }

    static constexpr int16_t kItself = -1;
    using Meanings = std::array<std::array<std::array<int16_t, 128>, kLanes>, kSources>;
    static Meanings everyKeyIsItself() {
        Meanings all;
        for (auto& source : all) for (auto& lane : source) lane.fill(kItself);
        return all;
    }

    Meanings m_meaning = everyKeyIsItself();
    std::bitset<kKeys> m_held[kSources][kLanes];
    uint8_t m_holders[kKeys] = {};
    bool m_sustain[kSources] = {};
    bool m_bent[kSources] = {};
    bool m_open[kSources] = {};
    uint8_t m_sustainHolders = 0;
};

}

#endif

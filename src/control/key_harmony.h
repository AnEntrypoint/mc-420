#ifndef ALOOP_KEY_HARMONY_H
#define ALOOP_KEY_HARMONY_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

namespace aloop {

constexpr int kScaleSteps = 12;

struct Scale {
    const char* name;
    uint16_t steps;
};

struct Chord {
    const char* name;
    std::array<int8_t, 5> steps;
    int notes;
};

constexpr uint16_t stepsOf(std::initializer_list<int> semitones) {
    uint16_t steps = 0;
    for (const int s : semitones) steps = (uint16_t)(steps | 1u << s);
    return steps;
}

constexpr Scale kScales[] = {
    { "MINOR", stepsOf({ 0, 2, 3, 5, 7, 8, 10 }) },
    { "PHRYGIAN", stepsOf({ 0, 1, 3, 5, 7, 8, 10 }) },
    { "DORIAN", stepsOf({ 0, 2, 3, 5, 7, 9, 10 }) },
    { "HARMONIC", stepsOf({ 0, 2, 3, 5, 7, 8, 11 }) },
    { "PENTATONIC", stepsOf({ 0, 3, 5, 7, 10 }) },
    { "MAJOR", stepsOf({ 0, 2, 4, 5, 7, 9, 11 }) },
    { "BLUES", stepsOf({ 0, 3, 5, 6, 7, 10 }) },
    { "WHOLE", stepsOf({ 0, 2, 4, 6, 8, 10 }) },
};
constexpr int kScaleCount = (int)(sizeof kScales / sizeof kScales[0]);

constexpr Chord kChords[] = {
    { "MINOR", { 0, 3, 7 }, 3 },
    { "MAJOR", { 0, 4, 7 }, 3 },
    { "MINOR 7", { 0, 3, 7, 10 }, 4 },
    { "MAJOR 7", { 0, 4, 7, 11 }, 4 },
    { "MINOR 9", { 0, 3, 7, 10, 14 }, 5 },
    { "SUS 2", { 0, 2, 7 }, 3 },
    { "SUS 4", { 0, 5, 7 }, 3 },
    { "DIMINISHED", { 0, 3, 6 }, 3 },
    { "FIFTH", { 0, 7, 12 }, 3 },
    { "OCTAVES", { 0, 12, 24 }, 3 },
    { "FOURTHS", { 0, 5, 10, 15 }, 4 },
    { "DUB MINOR", { 0, 7, 15, 26 }, 4 },
};
constexpr int kChordCount = (int)(sizeof kChords / sizeof kChords[0]);
constexpr int kMostChordNotes = 5;

struct SoundingNotes {
    std::array<uint8_t, kMostChordNotes> note{};
    int count = 0;
};

class KeyHarmony {
public:
    bool chordIsOn() const { return m_chord >= 0; }
    bool scaleIsOn() const { return m_scaleOn; }
    bool isOn() const { return chordIsOn() || m_scaleOn; }
    const char* chordName() const { return chordIsOn() ? kChords[m_chord].name : ""; }
    const char* scaleName() const { return kScales[m_scale].name; }
    int root() const { return m_root; }

    void pressChord(int chord) { m_chord = chord == m_chord || chord < 0 || chord >= kChordCount ? -1 : chord; }
    void switchScale(bool on) { m_scaleOn = on; }
    void rootIs(int semitone) {
        m_root = ((semitone % kScaleSteps) + kScaleSteps) % kScaleSteps;
        m_scaleOn = true;
    }
    void scaleAt(float dial01) {
        m_scaleDial = std::clamp(dial01, 0.0f, 1.0f);
        m_scale = std::clamp((int)(m_scaleDial * kScaleCount), 0, kScaleCount - 1);
        m_scaleOn = true;
    }
    float scaleDial() const { return m_scaleDial; }
    float packed() const { return (float)((m_chord + 1) | (m_scaleOn ? 1 << 4 : 0) | m_scale << 5 | m_root << 8); }

    int inScale(int key) const {
        if (!m_scaleOn) return key;
        while (key > 0 && !(kScales[m_scale].steps >> ((key + kScaleSteps - m_root) % kScaleSteps) & 1)) key--;
        return key;
    }

    SoundingNotes notesOf(int key) const {
        SoundingNotes sounding;
        const int lowest = inScale(key);
        if (!chordIsOn()) {
            sounding.note[(size_t)sounding.count++] = (uint8_t)lowest;
            return sounding;
        }
        const Chord& chord = kChords[m_chord];
        for (int n = 0; n < chord.notes; n++) {
            int note = lowest + chord.steps[(size_t)n];
            while (note > 127) note -= kScaleSteps;
            const auto end = sounding.note.begin() + sounding.count;
            if (std::find(sounding.note.begin(), end, (uint8_t)note) == end) sounding.note[(size_t)sounding.count++] = (uint8_t)note;
        }
        return sounding;
    }

private:
    int m_chord = -1;
    int m_scale = 0;
    float m_scaleDial = 0.0f;
    int m_root = 0;
    bool m_scaleOn = false;
};

struct HarmonyNames {
    char scale[20] = "";
    char chord[16] = "";
    bool any() const { return scale[0] || chord[0]; }
};

inline HarmonyNames harmonyNames(int packed) {
    static constexpr const char* kRoots[kScaleSteps] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    HarmonyNames names;
    const int chord = (packed & 15) - 1;
    if (chord >= 0 && chord < kChordCount) std::snprintf(names.chord, sizeof names.chord, "%s", kChords[chord].name);
    if (packed & 1 << 4) std::snprintf(names.scale, sizeof names.scale, "%s %s", kRoots[(packed >> 8 & 15) % kScaleSteps], kScales[packed >> 5 & 7].name);
    return names;
}

}

#endif

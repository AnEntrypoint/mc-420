#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cstdint>
#include <cstdio>

#include "sound_places.h"
#include "sweet_spots.h"
#include "sweet_travel.h"

namespace aloop {

namespace synthpatch {

enum Dial : int {
    Width, Motion, MotionSpeed, Envelope, Bite, SubNoise, Interval, Glide,
    Attack, Decay, Sustain, Release,
    Cutoff, Resonance, Engine, Drive, Level,
    ToFilter, ToShape, ToPitch, ToLevel, ToPan, ToBite, ToWidth,
    WaveSine, WaveSawDown, WaveSawUp, WaveSquare, WaveRandom,
    Shape, Pitch, Reverb, Delay, DelayTime, FilterType,
    Harmonics, Morph, Aux,
    FilterAttack, FilterDecay, FilterSustain, FilterRelease,
    KeyFollow, Velocity, PitchEnvelope, Length, Contour, Space, MotionRate, Octave,
    StrengthToShape, StrengthToMorph, StrengthToDrive,
    MotionAnyStart, MotionLate, MotionDies, SlideCloses,
    TiedGlide, HeldBack, Sinks, StrikeShape, StrikePuff,
    kDials
};

constexpr int kLayers = 2;
constexpr int kLayerDials = 8;
constexpr int kEngines = 16;
constexpr int kFilterTypes = 8;
constexpr int kOctaves = 5;
constexpr int kSemitones = 24;
constexpr int kWidthVoices = 7;
constexpr float kOffAroundCentre = 0.004f;
constexpr float kAttackLow = 0.00390625f, kAttackHigh = 4.0f;
constexpr float kFallLow = 0.005f, kFallHigh = 10.0f;
constexpr float kLengthOctaves = 3.0f;
constexpr float kMotionWaitLow = 0.02f, kMotionWaitHigh = 3.0f;
constexpr float kMotionGrowsForPartOfItsWait = 0.6f;
constexpr float kSlideClosesSemitones = 24.0f, kSlideOfFullEffect = 7.0f;
constexpr float kSlideClosesSeconds = 0.006f, kSlideOpensSeconds = 0.14f;
constexpr float kMotionDiesLow = 0.1f, kMotionDiesHigh = 8.0f;
constexpr float kSinksSemitones = 60.0f, kSinksWaitSeconds = 1.9f, kSinksSeconds = 1.4f;

inline float layerDefaults[kLayers][kLayerDials] = {
    {0.03f, 0.5f, 0.5f, 0.5f, 0.7f, 0.2f, 0.45f, 0.3f},
    {0.06f, 0.6f, 0.1f, 0.4f, 0.0f, 0.0f, 0.0f, 0.5f},
};

inline constexpr int kDialOfLayer[kLayers][kLayerDials] = {
    {Engine, Harmonics, Shape, Morph, Cutoff, Resonance, Contour, Space},
    {FilterType, Envelope, Drive, MotionRate, Motion, Aux, Glide, Octave},
};

struct Bank {
    int dial[kLayerDials];
    constexpr Bank() : dial{ Engine, Harmonics, Shape, Morph, Cutoff, Resonance, Contour, Space } {}
    constexpr Bank(int a, int b, int c, int d, int e, int f, int g, int h) : dial{ a, b, c, d, e, f, g, h } {}
};

struct Beats { float beats; const char* name; };
inline constexpr Beats kMotionSteps[] = {
    {0.0f, "FREE"}, {32.0f, "8 BARS"}, {16.0f, "4 BARS"}, {8.0f, "2 BARS"}, {4.0f, "1/1"}, {2.0f, "1/2"}, {1.0f, "1/4"}, {0.5f, "1/8"}, {0.25f, "1/16"}, {0.125f, "1/32"},
};
inline constexpr int kMotionStepCount = (int)(sizeof kMotionSteps / sizeof kMotionSteps[0]);
inline constexpr Beats kDelaySteps[] = {
    {0.0f, "250 ms"}, {0.125f, "1/32"}, {0.25f, "1/16"}, {1.0f / 3.0f, "1/8T"}, {0.375f, "1/16."}, {0.5f, "1/8"}, {2.0f / 3.0f, "1/4T"}, {0.75f, "1/8."}, {1.0f, "1/4"}, {1.5f, "1/4."}, {2.0f, "1/2"},
};
inline constexpr int kDelayStepCount = (int)(sizeof kDelaySteps / sizeof kDelaySteps[0]);

inline int zoneOf(float v01, int count) { return std::clamp((int)(v01 * (float)count), 0, count - 1); }
constexpr float inZone(int zone, int count) { return ((float)zone + 0.5f) / (float)count; }
inline float logBetween(float lo, float hi, float t) { return lo * std::pow(hi / lo, t); }
inline float placeBetween(float lo, float hi, float x) { return std::clamp(std::log(std::max(x, lo) / lo) / std::log(hi / lo), 0.0f, 1.0f); }

inline bool offAtCentre(float v01) { return std::fabs(v01 - 0.5f) < kOffAroundCentre; }
inline int semitonesAt(float v01) { return (int)std::lround((v01 - 0.5f) * 2.0f * (float)kSemitones); }
inline float atSemitones(int semitones) { return 0.5f + (float)semitones / (float)(2 * kSemitones); }
inline float cutoffHz(float v01) { return std::min(20000.0f, 440.0f * std::exp2((-40.5f + 110.5f * v01) / 12.0f)); }
inline float lengthScale(float v01) { return std::exp2((v01 - 0.5f) * 2.0f * kLengthOctaves); }

struct Envelope4 { float attack, decay, sustain, release; };
inline Envelope4 contourAt(float t) {
    const float attack = t < 0.5f ? logBetween(0.001f, 0.01f, t / 0.5f) : logBetween(0.01f, 2.0f, std::pow((t - 0.5f) / 0.5f, 1.5f));
    const float decay = logBetween(0.1f, 2.5f, std::min(1.0f, t / 0.6f));
    const float s = std::clamp((t - 0.15f) / 0.25f, 0.0f, 1.0f);
    return { attack, decay, s * s * (3.0f - 2.0f * s), logBetween(0.08f, 6.0f, t) };
}
constexpr float kFilterSustainOfContour = 0.3f;

inline float spaceReverb(float space) { return std::pow(space, 1.2f); }
inline float spaceDelay(float space) { return space > 0.5f ? (space - 0.5f) * 1.2f : 0.0f; }

constexpr bool isTarget(int n) { return n >= ToFilter && n <= ToWidth; }
constexpr bool isWave(int n) { return n >= WaveSine && n <= WaveRandom; }
constexpr bool isSwitch(int n) { return isTarget(n) || isWave(n) || n == MotionAnyStart || n == TiedGlide; }

struct Placed { int dial; float v; };

namespace start {

enum EngineName { Waves, Fold, Fm, Formant, Harmonic, Wavetable, Chord, Speech, Swarm, Noise, Particle, String, Modal, Kick, Snare, Hat };
enum FilterName { Ladder, Ob24, Diode, K35Low, Band, K35High, Notch, Comb };

inline Placed engine(EngineName e) { return { Engine, inZone(e, kEngines) }; }
inline Placed filter(FilterName f) { return { FilterType, inZone(f, kFilterTypes) }; }
inline Placed attack(float s) { return { Attack, placeBetween(kAttackLow, kAttackHigh, s) }; }
inline Placed decay(float s) { return { Decay, placeBetween(kFallLow, kFallHigh, s) }; }
inline Placed release(float s) { return { Release, placeBetween(kFallLow, kFallHigh, s) }; }
inline Placed filterAttack(float s) { return { FilterAttack, placeBetween(kAttackLow, kAttackHigh, s) }; }
inline Placed filterDecay(float s) { return { FilterDecay, placeBetween(kFallLow, kFallHigh, s) }; }
inline Placed filterRelease(float s) { return { FilterRelease, placeBetween(kFallLow, kFallHigh, s) }; }
inline Placed hz(float cutoff) { return { Cutoff, std::clamp((12.0f * std::log2(cutoff / 440.0f) + 40.5f) / 110.5f, 0.0f, 1.0f) }; }
inline Placed interval(int semitones) { return { Interval, semitones == 0 ? 0.5f + 2.0f * kOffAroundCentre : atSemitones(semitones) }; }
inline Placed octave(int octaves) { return { Octave, inZone(octaves + kOctaves / 2, kOctaves) }; }
inline Placed sub(float amount) { return { SubNoise, 0.5f - 0.5f * amount }; }
inline Placed noise(float amount) { return { SubNoise, 0.5f + 0.5f * amount }; }
inline Placed envelope(float amount) { return { Envelope, 0.5f + 0.5f * amount }; }
inline Placed pitchEnvelope(float amount) { return { PitchEnvelope, 0.5f + 0.5f * amount }; }
inline Placed loudness(float db) { return { Level, std::min(1.0f, 0.8f * std::pow(10.0f, db / 60.0f)) }; }
inline Placed glide(float place) { return { Glide, 0.5f + 0.5f * place }; }
inline Placed speed(int step) { return { MotionSpeed, inZone(step, kMotionStepCount) }; }
inline Placed delayTime(int step) { return { DelayTime, inZone(step, kDelayStepCount) }; }
inline Placed motion(float depth) { return { Motion, std::sqrt(std::clamp(depth, 0.0f, 1.0f)) }; }
inline Placed rateHz(float hz) { return { MotionRate, placeBetween(0.05f, 20.0f, hz) }; }
inline Placed pitch(int semitones) { return { Pitch, atSemitones(semitones) }; }
enum SpeedStep { Bars8 = 1, Bars4, Bars2, Whole, Half, Quarter, Eighth, Sixteenth };
enum DelayStep { DottedEighth = 7, DottedQuarter = 9 };

}

constexpr int kMostPlaced = 48;
struct Sound {
    const char* family;
    const char* name;
    Placed placed[kMostPlaced];
    int count;
    Bank bank{};
};

struct State {
    float values[kDials] = {};
    int sound = 0;
    int shape = 0;
};

inline const Sound* sounds(int& count);

inline int bankDialAt(int soundIndex, int knob) {
    if (knob < 0 || knob >= kLayerDials) return 0;
    int count = 0;
    const Sound* const all = sounds(count);
    if (count <= 0) return kDialOfLayer[0][knob];
    const int at = ((soundIndex % count) + count) % count;
    return all[at].bank.dial[knob];
}
inline int knobDialAt(int layer, int soundIndex, int knob) {
    if (layer < 0 || layer >= kLayers || knob < 0 || knob >= kLayerDials) return 0;
    return layer == 1 ? kDialOfLayer[1][knob] : bankDialAt(soundIndex, knob);
}

inline SweetTravel travelAt(int layer, int soundIndex, int knob) {
    if (layer != 0 || knob < 0 || knob >= kLayerDials || soundIndex < 0 || soundIndex >= kSoundPlaces) return SweetTravel(SweetRange{});
    const SweetSpots& spots = kSweetSpots[soundIndex];
    return SweetTravel(SweetRange{ (float)spots.low[knob] / 255.0f, (float)spots.high[knob] / 255.0f });
}

class Patch {
public:
    Patch() { load(baseOf(kStartSound)); }

    static constexpr int kStartSound = 0;

    static bool has(int n) { return n >= 0 && n < kDials; }
    float value(int n) const { return n >= 0 && n < kDials ? m_values[n].load(std::memory_order_relaxed) : 0.0f; }
    float base(int n) const { return n >= 0 && n < kDials ? m_base[n].load(std::memory_order_relaxed) : 0.0f; }
    unsigned changes() const { return m_changes.load(std::memory_order_acquire); }
    int sound() const { return m_sound.load(std::memory_order_relaxed); }
    int shape() const { return m_shape.load(std::memory_order_relaxed); }

    template <class Send> void set(int n, float v01, Send&& send) {
        if (!has(n)) return;
        const float v = std::clamp(v01, 0.0f, 1.0f);
        if (isWave(n)) {
            const int chosen = v > 0.5f ? n : (value(n) > 0.5f ? WaveSine : -1);
            if (chosen < 0) return;
            for (int w = WaveSine; w <= WaveRandom; w++) put(w, w == chosen ? 1.0f : 0.0f);
            send(chosen, 1.0f);
            changed();
            return;
        }
        const float moved = v - value(n);
        put(n, isSwitch(n) ? (v > 0.5f ? 1.0f : 0.0f) : v);
        send(n, value(n));
        if (n >= Attack && n <= Release) {
            const int filters = FilterAttack + (n - Attack);
            put(filters, std::clamp(value(filters) + moved, 0.0f, 1.0f));
            send(filters, value(filters));
        }
        if (n == Contour) mirrorContour(v, m_values);
        if (n == Space) mirrorSpace(v, m_values);
        changed();
    }

    template <class Send> void recall(const State& s, Send&& send) {
        for (int n : { (int)Contour, (int)Space }) send(n, s.values[n]);
        for (int n = 0; n < kDials; n++) {
            if (!has(n) || n == Contour || n == Space) continue;
            if (isWave(n) ? s.values[n] > 0.5f : true) send(n, s.values[n]);
        }
        for (int n = 0; n < kDials; n++) put(n, s.values[n]);
        const State came = baseOf(s.sound, s.shape);
        for (int n = 0; n < kDials; n++) m_base[n].store(came.values[n], std::memory_order_relaxed);
        m_sound.store(came.sound, std::memory_order_relaxed);
        m_shape.store(came.shape, std::memory_order_relaxed);
        changed();
    }

    State state() const {
        State s;
        for (int n = 0; n < kDials; n++) s.values[n] = value(n);
        s.sound = sound();
        s.shape = shape();
        return s;
    }

    static State baseOf(int index, int shape = 0) {
        int count = 0;
        const Sound* const all = sounds(count);
        const int at = ((index % count) + count) % count;
        const int shaped = std::clamp(shape, 0, kSoundShapes - 1);
        State s = stateOf(all[at], shaped ? &kShapesOfSounds[at].shape[shaped - 1] : nullptr);
        s.sound = at;
        s.shape = shaped;
        return s;
    }

    static State stateOf(const Sound& sound, const ShapePlaces* shape = nullptr) {
        State s;
        const auto placedByTheShape = [&sound, shape](int dial) {
            if (!shape) return -1.0f;
            if (dial == Level) return ShapePlaces::place(shape->level);
            for (int k = 0; k < kLayerDials; k++) if (sound.bank.dial[k] == dial) return ShapePlaces::place(shape->dial[k]);
            return -1.0f;
        };
        const auto placedAt = [&sound, &placedByTheShape](int dial, float otherwise) {
            if (const float v = placedByTheShape(dial); v >= 0.0f) return v;
            for (int k = 0; k < sound.count; k++) if (sound.placed[k].dial == dial) return sound.placed[k].v;
            return otherwise;
        };
        std::atomic<float> v[kDials];
        for (auto& each : v) each.store(0.0f, std::memory_order_relaxed);
        for (int n : { (int)SubNoise, (int)Interval, (int)Pitch, (int)KeyFollow, (int)PitchEnvelope, (int)Length, (int)StrengthToShape, (int)StrengthToMorph, (int)StrengthToDrive }) v[n] = n == KeyFollow ? 0.0f : 0.5f;
        v[Level] = 0.8f;
        v[ToFilter] = v[ToShape] = v[WaveSine] = 1.0f;
        for (int l = 0; l < kLayers; l++)
            for (int d = 0; d < kLayerDials; d++) v[kDialOfLayer[l][d]] = fromLayer(l, d, layerDefaults[l][d]);
        mirrorContour(placedAt(Contour, v[Contour]), v);
        mirrorSpace(placedAt(Space, v[Space]), v);
        for (int n = Attack; n <= Release; n++) {
            const int filters = FilterAttack + (n - Attack);
            v[filters] = n == Sustain ? kFilterSustainOfContour * placedAt(n, v[n]) : placedAt(n, v[filters]);
        }
        for (int k = 0; k < sound.count; k++) {
            const Placed p = sound.placed[k];
            if (isWave(p.dial)) for (int w = WaveSine; w <= WaveRandom; w++) v[w] = 0.0f;
            v[p.dial] = p.v;
        }
        for (int n = 0; n < kDials; n++) if (const float shaped = placedByTheShape(n); shaped >= 0.0f) v[n] = shaped;
        for (int n = 0; n < kDials; n++) s.values[n] = v[n].load(std::memory_order_relaxed);
        return s;
    }

    static int soundCount() {
        int count = 0;
        sounds(count);
        return count;
    }
    int soundBy(int steps) const {
        return kSoundAtPlace[(((place() + steps) % kSoundPlaces) + kSoundPlaces) % kSoundPlaces];
    }
    int familyBy(int steps) const {
        const int family = (((place() / kSoundPlacesInAFamily + steps) % kSoundFamilies) + kSoundFamilies) % kSoundFamilies;
        return kSoundAtPlace[family * kSoundPlacesInAFamily];
    }
    int place() const { return kPlaceOfSound[(size_t)sound()]; }
    const char* soundName() const { int count = 0; return sounds(count)[sound()].name; }
    const char* shapeName() const { return kSoundShapeNames[shape()]; }
    const char* familyName() const { return kSoundFamilyNames[place() / kSoundPlacesInAFamily]; }

    static float fromDial(int n, float v) { return n == Motion ? std::sqrt(v) : v; }
    static float toDial(int n, float v) { return n == Motion ? v * v : v; }
    static float fromLayer(int layer, int dial, float v) { return fromDial(kDialOfLayer[layer][dial], v); }
    static float toLayer(int n, float v) { return toDial(n, v); }

    static const char* dialName(int n) {
        static constexpr const char* kNames[kDials] = {
            "WIDTH", "MOTION", "SPEED", "ENVELOPE", "BITE", "SUB NOISE", "INTERVAL", "GLIDE",
            "ATTACK", "DECAY", "SUSTAIN", "RELEASE", "CUTOFF", "RESONANCE", "ENGINE", "DRIVE", "LEVEL",
            "TO FILTER", "TO SHAPE", "TO PITCH", "TO LEVEL", "TO PAN", "TO BITE", "TO WIDTH",
            "SINE", "SAW DOWN", "SAW UP", "SQUARE", "RANDOM",
            "SHAPE", "PITCH", "REVERB", "DELAY", "DLY TIME", "FILTER",
            "HARMONIC", "MORPH", "AUX", "FILT ATT", "FILT DEC", "FILT SUS", "FILT REL",
            "KEY TRACK", "VELOCITY", "PITCH ENV", "LENGTH", "CONTOUR", "SPACE", "FREE RATE", "OCTAVE",
            "VEL SHAPE", "VEL MORPH", "VEL DRIVE",
            "ANY START", "LATE", "DIES", "SLIDE SHUT",
            "TIED GLIDE", "HELD BACK", "SINKS", "HIT SHAPE", "HIT PUFF",
        };
        return n >= 0 && n < kDials ? kNames[n] : "";
    }

    int text(int n, char* out, size_t room) const {
        if (room == 0) return 0;
        out[0] = 0;
        if (!has(n)) return 0;
        const float v = value(n);
        static constexpr const char* kEngineNames[kEngines] = {
            "WAVES", "FOLD", "FM", "FORMANT", "HARMONIC", "WAVETABLE", "CHORD", "SPEECH",
            "SWARM", "NOISE", "PARTICLE", "STRING", "MODAL", "KICK", "SNARE", "HAT" };
        static constexpr const char* kFilterNames[kFilterTypes] = { "LADDER", "OB 24", "DIODE", "K35 LOW", "BAND", "K35 HIGH", "NOTCH", "COMB" };
        switch (n) {
        case Width: return std::snprintf(out, room, "%.1f", 1.0 + (kWidthVoices - 1) * (double)v);
        case MotionSpeed: {
            const int step = zoneOf(v, kMotionStepCount);
            return step > 0 ? std::snprintf(out, room, "%s", kMotionSteps[step].name) : hertz(logBetween(0.05f, 20.0f, value(MotionRate)), out, room);
        }
        case MotionRate: return hertz(logBetween(0.05f, 20.0f, v), out, room);
        case DelayTime: return std::snprintf(out, room, "%s", kDelaySteps[zoneOf(v, kDelayStepCount)].name);
        case Envelope: case PitchEnvelope: case StrengthToShape: case StrengthToMorph: case StrengthToDrive: return std::snprintf(out, room, "%+d%%", (int)std::lround((v - 0.5f) * 200.0f));
        case SubNoise: return offAtCentre(v) ? std::snprintf(out, room, "OFF") : std::snprintf(out, room, "%s %d", v < 0.5f ? "SUB" : "NOISE", (int)std::lround(std::fabs(v - 0.5f) * 200.0f));
        case Interval: return offAtCentre(v) ? std::snprintf(out, room, "OFF") : semitonesAt(v) == 0 ? std::snprintf(out, room, "DETUNED") : std::snprintf(out, room, "%+d", semitonesAt(v));
        case Pitch: return std::snprintf(out, room, "%+d", semitonesAt(v));
        case Octave: return std::snprintf(out, room, "%+d OCT", zoneOf(v, kOctaves) - kOctaves / 2);
        case Glide: return v < 0.5f ? std::snprintf(out, room, "POLY") : v < 0.53f ? std::snprintf(out, room, "MONO") : seconds(std::exp2(-8.0f + 10.0f * (v - 0.5f) * 1.4f), out, room);
        case Attack: case FilterAttack: return seconds(logBetween(kAttackLow, kAttackHigh, v), out, room);
        case Decay: case Release: case FilterDecay: case FilterRelease: return seconds(logBetween(kFallLow, kFallHigh, v), out, room);
        case Cutoff: return hertz(cutoffHz(v), out, room);
        case Engine: return std::snprintf(out, room, "%s", kEngineNames[zoneOf(v, kEngines)]);
        case FilterType: return std::snprintf(out, room, "%s", kFilterNames[zoneOf(v, kFilterTypes)]);
        case Level: return v <= 0.001f ? std::snprintf(out, room, "OFF") : std::snprintf(out, room, "%+.1f dB", 60.0 * std::log10((double)v / 0.8));
        case MotionLate: return v <= 0.0f ? std::snprintf(out, room, "OFF") : seconds(logBetween(kMotionWaitLow, kMotionWaitHigh, v), out, room);
        case MotionDies: return v <= 0.0f ? std::snprintf(out, room, "OFF") : seconds(logBetween(kMotionDiesLow, kMotionDiesHigh, v), out, room);
        case Length: return std::snprintf(out, room, "x%.2f", (double)lengthScale(v));
        default: break;
        }
        if (isSwitch(n)) return std::snprintf(out, room, "%s", v > 0.5f ? "ON" : "OFF");
        return std::snprintf(out, room, "%d%%", (int)std::lround(v * 100.0f));
    }

private:
    static int hertz(float hz, char* out, size_t room) {
        if (hz >= 1000.0f) return std::snprintf(out, room, "%.1f kHz", (double)hz / 1000.0);
        return std::snprintf(out, room, hz < 10.0f ? "%.2f Hz" : "%.0f Hz", (double)hz);
    }
    static int seconds(float s, char* out, size_t room) {
        if (s >= 1.0f) return std::snprintf(out, room, "%.2f s", (double)s);
        return std::snprintf(out, room, s < 0.01f ? "%.1f ms" : "%.0f ms", (double)s * 1000.0);
    }
    static void mirrorContour(float contour, std::atomic<float>* v) {
        const Envelope4 e = contourAt(contour);
        v[Attack] = v[FilterAttack] = placeBetween(kAttackLow, kAttackHigh, e.attack);
        v[Decay] = v[FilterDecay] = placeBetween(kFallLow, kFallHigh, e.decay);
        v[Sustain] = e.sustain;
        v[FilterSustain] = kFilterSustainOfContour * e.sustain;
        v[Release] = v[FilterRelease] = placeBetween(kFallLow, kFallHigh, e.release);
    }
    static void mirrorSpace(float space, std::atomic<float>* v) {
        v[Reverb] = space;
        v[Delay] = spaceDelay(space);
    }
    void put(int n, float v) { m_values[n].store(v, std::memory_order_relaxed); }
    void changed() { m_changes.fetch_add(1, std::memory_order_release); }
    void load(const State& s) {
        for (int n = 0; n < kDials; n++) {
            put(n, s.values[n]);
            m_base[n].store(s.values[n], std::memory_order_relaxed);
        }
        m_sound.store(s.sound, std::memory_order_relaxed);
        m_shape.store(s.shape, std::memory_order_relaxed);
    }

    std::atomic<float> m_values[kDials];
    std::atomic<float> m_base[kDials];
    std::atomic<int> m_sound{0};
    std::atomic<int> m_shape{0};
    std::atomic<unsigned> m_changes{0};
};

}

}

#include "synth_sounds.h"

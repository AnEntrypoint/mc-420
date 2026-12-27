#pragma once

#include "synth_patch.h"

#include <initializer_list>

namespace aloop {

namespace synthpatch {

namespace start {

enum EngineName { Waves, Fold, Fm, Formant, Harmonic, Wavetable, Chord, Speech, Swarm, Noise, Particle };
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
enum SpeedStep { Bars8 = 1, Bars4, Bars2, Whole, Half, Quarter, Eighth, Sixteenth };
enum DelayStep { DottedEighth = 7, DottedQuarter = 9 };

}

inline const Sound* sounds(int& count) {
    using namespace start;
    static constexpr const char* kBass = "BASS";
    static constexpr const char* kLead = "LEAD";
    static constexpr const char* kStab = "STAB";
    static constexpr const char* kPad = "PAD";
    struct Table {
        Sound all[32];
        int count = 0;
        void add(const char* family, const char* name, std::initializer_list<Placed> placed) {
            Sound& s = all[count++];
            s.family = family;
            s.name = name;
            s.count = 0;
            for (const Placed& p : placed) if (s.count < kMostPlaced) s.placed[s.count++] = p;
        }
        Table() {
            add(kBass, "ROUND", { loudness(2.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 0.3f}, hz(260), {Resonance, 0.1f}, envelope(0.14f), {Drive, 0.25f}, sub(0.25f), {KeyFollow, 0.4f}, {Space, 0}, octave(-1), glide(0.02f), attack(0.004f), decay(0.5f), {Sustain, 0.75f}, release(0.09f), filterDecay(0.18f), {FilterSustain, 0.2f} });
            add(kBass, "ROLLER", { loudness(5.8f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 0.0f}, hz(190), {Resonance, 0.22f}, envelope(0.36f), {Drive, 0.45f}, {KeyFollow, 0.5f}, {Velocity, 0.3f}, {Space, 0}, octave(-1), glide(0.0f), attack(0.004f), decay(0.16f), {Sustain, 0.35f}, release(0.05f), filterDecay(0.07f), {FilterSustain, 0.0f}, filterRelease(0.05f) });
            add(kBass, "ACID", { loudness(2.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 0.0f}, filter(Diode), hz(230), {Resonance, 0.82f}, envelope(0.42f), {Drive, 0.45f}, {KeyFollow, 0.3f}, {Velocity, 0.5f}, {Space, 0}, octave(-1), glide(0.35f), attack(0.004f), decay(1.2f), {Sustain, 0.5f}, release(0.06f), filterDecay(0.22f), {FilterSustain, 0.0f} });
            add(kBass, "REESE", { loudness(2.0f), engine(Waves), {Harmonics, 0.53f}, {Shape, 0.5f}, {Morph, 0.0f}, hz(420), {Resonance, 0.15f}, envelope(0.08f), {Drive, 0.4f}, sub(0.2f), {Width, 0.35f}, {Motion, 0.4f}, speed(Bars2), {ToShape, 0}, {Space, 0}, octave(-1), glide(0.2f), attack(0.006f), decay(1.0f), {Sustain, 0.9f}, release(0.15f) });
            add(kBass, "DUB SUB", { loudness(1.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.4f}, {Morph, 0.6f}, hz(120), {Resonance, 0.05f}, envelope(0.05f), {Drive, 0.15f}, sub(1.0f), {KeyFollow, 0.5f}, {Space, 0}, octave(0), glide(0.25f), attack(0.008f), decay(0.9f), {Sustain, 0.85f}, release(0.2f) });
            add(kBass, "WOBBLE", { loudness(-6.0f), engine(Wavetable), {Harmonics, 0.3f}, {Shape, 0.35f}, {Morph, 0.5f}, filter(Ob24), hz(300), {Resonance, 0.35f}, envelope(0.0f), {Drive, 0.5f}, sub(0.3f), {Motion, 0.85f}, speed(Eighth), {Space, 0}, octave(-1), glide(0.2f), attack(0.005f), {Sustain, 1.0f}, release(0.1f) });
            add(kBass, "FM BASS", { loudness(4.0f), engine(Fm), {Harmonics, 0.5f}, {Shape, 0.45f}, {Morph, 0.55f}, hz(700), {Resonance, 0.1f}, envelope(0.25f), {Drive, 0.3f}, {Velocity, 0.4f}, {Space, 0}, octave(-1), glide(0.0f), attack(0.004f), decay(0.3f), {Sustain, 0.45f}, release(0.07f), filterDecay(0.12f), {FilterSustain, 0.1f} });
            add(kBass, "GROWL", { loudness(-7.0f), engine(Formant), {Harmonics, 0.45f}, {Shape, 0.4f}, {Morph, 0.35f}, filter(K35Low), hz(900), {Resonance, 0.3f}, envelope(0.1f), {Drive, 0.55f}, sub(0.3f), {Bite, 0.4f}, {Motion, 0.65f}, speed(Quarter), {WaveSawDown, 1}, {Space, 0}, octave(-1), glide(0.15f), attack(0.005f), {Sustain, 0.85f}, release(0.1f) });

            add(kLead, "START", {});
            add(kLead, "HOLLOW", { loudness(-4.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.42f}, {Morph, 0.6f}, hz(1900), {Resonance, 0.3f}, envelope(0.15f), {Drive, 0.4f}, {Width, 0.2f}, {Motion, 0.35f}, speed(Quarter), {ToFilter, 0}, {Reverb, 0.3f}, {Delay, 0.2f}, delayTime(DottedEighth), glide(0.45f), attack(0.015f), {Sustain, 0.8f}, release(0.3f) });
            add(kLead, "SQUELCH", { loudness(-5.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 0.0f}, filter(Diode), hz(480), {Resonance, 0.88f}, envelope(0.38f), {Drive, 0.55f}, {Velocity, 0.4f}, {Motion, 0.5f}, speed(Bars4), {ToShape, 0}, {Reverb, 0.12f}, {Delay, 0.25f}, delayTime(DottedEighth), glide(0.4f), attack(0.004f), decay(0.8f), {Sustain, 0.5f}, release(0.09f), filterDecay(0.18f), {FilterSustain, 0.0f} });
            add(kLead, "PSY SYNC", { loudness(-7.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.8f}, {Morph, 0.2f}, filter(Ob24), hz(1800), {Resonance, 0.45f}, envelope(0.2f), {Bite, 0.55f}, interval(7), {Drive, 0.35f}, {Motion, 0.7f}, speed(Bars2), {WaveSawUp, 1}, {Reverb, 0.2f}, {Delay, 0.3f}, delayTime(DottedEighth), glide(0.2f), attack(0.004f), decay(0.25f), {Sustain, 0.6f}, release(0.12f) });
            add(kLead, "TWISTER", { loudness(-6.0f), engine(Fm), {Harmonics, 0.42f}, {Shape, 0.55f}, {Morph, 0.65f}, filter(Band), hz(1600), {Resonance, 0.5f}, envelope(0.25f), {Drive, 0.4f}, {Motion, 0.75f}, speed(Sixteenth), {WaveRandom, 1}, {Reverb, 0.2f}, {Delay, 0.35f}, delayTime(DottedEighth), glide(0.1f), attack(0.004f), decay(0.2f), {Sustain, 0.5f}, release(0.15f) });
            add(kLead, "VOX", { loudness(5.5f), engine(Speech), {Harmonics, 0.2f}, {Shape, 0.5f}, {Morph, 0.4f}, hz(5000), {Resonance, 0.1f}, {Drive, 0.5f}, {Width, 0.3f}, {Motion, 0.7f}, speed(Whole), {ToFilter, 0}, {Reverb, 0.3f}, {Delay, 0.25f}, delayTime(DottedQuarter), glide(0.4f), attack(0.02f), {Sustain, 0.85f}, release(0.3f) });
            add(kLead, "SIREN", { loudness(4.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 1.0f}, hz(2600), {Resonance, 0.2f}, {Motion, 0.62f}, speed(Quarter), {ToFilter, 0}, {ToShape, 0}, {ToPitch, 1}, {WaveSquare, 1}, {Reverb, 0.3f}, {Delay, 0.55f}, delayTime(DottedEighth), glide(0.3f), attack(0.005f), {Sustain, 1.0f}, release(0.15f) });
            add(kLead, "DETUNED", { loudness(4.0f), engine(Waves), {Harmonics, 0.55f}, {Shape, 0.5f}, {Morph, 0.0f}, hz(3200), {Resonance, 0.15f}, envelope(0.1f), {Width, 0.9f}, {Drive, 0.2f}, {Reverb, 0.3f}, {Delay, 0.2f}, delayTime(DottedEighth), attack(0.005f), decay(0.6f), {Sustain, 0.7f}, release(0.25f) });

            add(kStab, "DUB CHORD", { loudness(2.0f), engine(Chord), {Harmonics, 0.4f}, {Shape, 0.35f}, {Morph, 0.4f}, hz(420), {Resonance, 0.35f}, envelope(0.34f), {Drive, 0.4f}, noise(0.12f), {Reverb, 0.45f}, {Delay, 0.55f}, delayTime(DottedEighth), attack(0.004f), decay(0.35f), {Sustain, 0.0f}, release(0.3f), filterDecay(0.22f), {FilterSustain, 0.0f} });
            add(kStab, "MINOR", { loudness(3.0f), engine(Chord), {Harmonics, 0.32f}, {Shape, 0.3f}, {Morph, 0.2f}, hz(700), {Resonance, 0.3f}, envelope(0.35f), {Width, 0.3f}, {Drive, 0.4f}, {Reverb, 0.35f}, {Delay, 0.3f}, delayTime(DottedEighth), attack(0.004f), decay(0.22f), {Sustain, 0.0f}, release(0.18f), filterDecay(0.12f), {FilterSustain, 0.0f} });
            add(kStab, "WAREHOUSE", { loudness(-8.0f), engine(Fold), {Harmonics, 0.35f}, {Shape, 0.55f}, {Morph, 0.45f}, filter(K35Low), hz(900), {Resonance, 0.45f}, envelope(0.25f), {Drive, 0.6f}, interval(7), {Velocity, 0.4f}, {Reverb, 0.4f}, {Delay, 0}, attack(0.004f), decay(0.18f), {Sustain, 0.0f}, release(0.15f), filterDecay(0.1f), {FilterSustain, 0.0f} });
            add(kStab, "METAL", { loudness(-6.0f), engine(Fm), {Harmonics, 0.55f}, {Shape, 0.6f}, {Morph, 0.5f}, filter(Band), hz(1400), {Resonance, 0.3f}, envelope(0.15f), {Bite, 0.6f}, interval(6), {Drive, 0.3f}, {Reverb, 0.45f}, {Delay, 0.25f}, delayTime(DottedEighth), attack(0.004f), decay(0.2f), {Sustain, 0.0f}, release(0.2f) });
            add(kStab, "ZAP", { loudness(1.0f), engine(Waves), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 1.0f}, hz(6000), {Resonance, 0.3f}, pitchEnvelope(0.6f), {Drive, 0.3f}, {Reverb, 0.2f}, {Delay, 0.4f}, delayTime(DottedEighth), attack(0.004f), decay(0.2f), {Sustain, 0.0f}, release(0.12f), filterDecay(0.08f), {FilterSustain, 0.0f} });
            add(kStab, "PLUCK", { loudness(-2.0f), engine(Harmonic), {Harmonics, 0.35f}, {Shape, 0.1f}, {Morph, 0.4f}, hz(1100), {Resonance, 0.2f}, envelope(0.4f), {Drive, 0.35f}, {Width, 0.25f}, {Velocity, 0.5f}, {Reverb, 0.3f}, {Delay, 0.4f}, delayTime(DottedEighth), attack(0.004f), decay(0.4f), {Sustain, 0.0f}, release(0.35f), filterDecay(0.15f), {FilterSustain, 0.0f} });
            add(kStab, "ORGAN", { loudness(0.0f), engine(Harmonic), {Harmonics, 0.2f}, {Shape, 0.12f}, {Morph, 0.2f}, hz(2200), {Resonance, 0.05f}, {Drive, 0.3f}, sub(0.4f), {Width, 0.2f}, {Reverb, 0.25f}, {Delay, 0.2f}, delayTime(DottedEighth), attack(0.004f), decay(0.25f), {Sustain, 0.45f}, release(0.08f) });
            add(kStab, "TUNNEL", { loudness(-1.0f), engine(Particle), {Harmonics, 0.6f}, {Shape, 0.75f}, {Morph, 0.6f}, filter(Comb), hz(600), {Resonance, 0.6f}, {Drive, 0.3f}, noise(0.3f), {Reverb, 0.6f}, {Delay, 0.4f}, delayTime(DottedQuarter), attack(0.004f), decay(0.3f), {Sustain, 0.0f}, release(0.4f) });

            add(kPad, "DARK", { loudness(1.0f), engine(Waves), {Harmonics, 0.54f}, {Shape, 0.4f}, {Morph, 0.3f}, hz(380), {Resonance, 0.2f}, envelope(0.12f), {Width, 0.7f}, {Motion, 0.5f}, speed(Bars4), {Reverb, 0.55f}, {Delay, 0}, attack(0.7f), decay(2.0f), {Sustain, 0.8f}, release(2.5f), filterAttack(1.5f), {FilterSustain, 0.5f} });
            add(kPad, "DRONE", { loudness(-1.0f), engine(Swarm), {Harmonics, 0.25f}, {Shape, 0.7f}, {Morph, 0.7f}, hz(700), {Resonance, 0.3f}, sub(0.4f), {Motion, 0.65f}, speed(Bars8), {Reverb, 0.6f}, {Delay, 0}, attack(1.2f), {Sustain, 1.0f}, release(4.0f) });
            add(kPad, "WARM", { loudness(-3.0f), engine(Harmonic), {Harmonics, 0.3f}, {Shape, 0.08f}, {Morph, 0.3f}, hz(1100), {Resonance, 0.1f}, {Width, 0.6f}, {Motion, 0.4f}, speed(Bars2), {Reverb, 0.5f}, {Delay, 0.15f}, delayTime(DottedQuarter), attack(0.5f), {Sustain, 0.9f}, release(2.0f) });
            add(kPad, "GLASS", { loudness(-4.0f), engine(Wavetable), {Harmonics, 0.6f}, {Shape, 0.6f}, {Morph, 0.4f}, hz(3500), {Resonance, 0.1f}, interval(12), {Width, 0.5f}, {Motion, 0.5f}, speed(Bars4), {ToFilter, 0}, {Reverb, 0.6f}, {Delay, 0.3f}, delayTime(DottedQuarter), attack(0.4f), {Sustain, 0.8f}, release(2.5f) });
            add(kPad, "CHOIR", { loudness(5.0f), engine(Speech), {Harmonics, 0.05f}, {Shape, 0.4f}, {Morph, 0.3f}, hz(2400), {Resonance, 0.05f}, {Width, 0.8f}, {Motion, 0.45f}, speed(Bars2), {Reverb, 0.6f}, {Delay, 0}, attack(0.5f), {Sustain, 0.9f}, release(1.8f) });
            add(kPad, "WIND", { loudness(-1.0f), engine(Noise), {Harmonics, 0.5f}, {Shape, 0.5f}, {Morph, 0.4f}, octave(2), hz(3200), {Resonance, 0.45f}, {Drive, 0.4f}, {Motion, 0.7f}, speed(Bars4), {Reverb, 0.6f}, {Delay, 0.2f}, delayTime(DottedQuarter), attack(0.9f), {Sustain, 0.9f}, release(2.5f) });
            add(kPad, "FIFTHS", { loudness(-4.0f), engine(Waves), {Harmonics, 0.53f}, {Shape, 0.5f}, {Morph, 0.1f}, hz(800), {Resonance, 0.25f}, interval(7), {Width, 0.6f}, {Motion, 0.55f}, speed(Bars8), {Reverb, 0.5f}, {Delay, 0.2f}, delayTime(DottedQuarter), attack(0.35f), {Sustain, 0.85f}, release(1.6f) });
            add(kPad, "PULSE", { loudness(1.0f), engine(Waves), {Harmonics, 0.53f}, {Shape, 0.5f}, {Morph, 0.0f}, hz(1400), {Resonance, 0.3f}, {Drive, 0.4f}, {Width, 0.5f}, {Motion, 1.0f}, speed(Eighth), {ToShape, 0}, {ToLevel, 1}, {WaveSawDown, 1}, {Reverb, 0.45f}, {Delay, 0.35f}, delayTime(DottedEighth), attack(0.05f), {Sustain, 1.0f}, release(0.8f) });
        }
    };
    static const Table table;
    count = table.count;
    return table.all;
}

}

}

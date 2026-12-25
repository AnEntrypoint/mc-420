#pragma once

#include "synth_patch.h"

#include "shelf_sounds.h"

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
    count = (int)(sizeof kShelfSounds / sizeof *kShelfSounds);
    return kShelfSounds;
}

}

}

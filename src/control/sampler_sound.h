#ifndef ALOOP_SAMPLER_SOUND_H
#define ALOOP_SAMPLER_SOUND_H

#include "../dsp/sampler/sampler.h"

namespace aloop {

constexpr int kSoundDials = 8;

struct GranularDials {
    bool dialTouched[kSoundDials] = {};
    float scanRate = 1.0f;
    float freeze = 0.0f;
    float transposeCents = 0.0f;
    float densityHz = 20.0f;
    float sprayCents = 0.0f;
    int pitchQuantize = Sampler::kGrainPitchContinuousSpray;
    static constexpr float kReverseOfTheGrainSet = -1.0f;
    float reverse = kReverseOfTheGrainSet;
};

struct SamplerSound {
    Sampler::Envelopes envelopes{};
    GranularDials granular;
    float dials[kSoundDials] = {};
    bool granulator = false;
};

}

#endif

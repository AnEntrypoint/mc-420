#ifndef DUBFX_PITCH_POLY_FFI_H
#define DUBFX_PITCH_POLY_FFI_H

#include "soladSnacOctaver.h"
#include "vowelFormant.h"
#include "snacPeriodTracker.h"

static const int DUBFX_POLY_VOICES = 6;
static const int DUBFX_POLY_BS = 16;
static const float DUBFX_POLY_SR = 48000.0f;
static constexpr float DUBFX_POLY_CONF_GATE = 0.85f;

struct DubfxPolyVoice {
    EngineSoladSnac eng;
    LpcFormantShifter formant{DUBFX_POLY_SR};
    SibilanceDetector sibilance;
    float lastScale = 1.0f;
    float lastFormant = 0.0f;
    bool  lastEngaged = false;
    float inBuf[DUBFX_POLY_BS] = {};
    float outBuf[DUBFX_POLY_BS] = {};
    int   pos = 0;
};

struct DubfxPolyBank {
    SnacPeriodTracker shared;
    DubfxPolyVoice voices[DUBFX_POLY_VOICES];
    DubfxPolyBank() {
        for (int v = 0; v < DUBFX_POLY_VOICES; v++) {
            voices[v].eng.attachSharedTracker(&shared);
            voices[v].formant.setAnalysisPhase(v, DUBFX_POLY_VOICES);
        }
    }
};

static DubfxPolyBank dubfx_poly_bank;

static inline SnacPeriodTracker& dubfx_poly_shared_snac() { return dubfx_poly_bank.shared; }

static inline bool dubfx_poly_confident() {
    return dubfx_poly_bank.shared.confidence() >= DUBFX_POLY_CONF_GATE;
}

static inline DubfxPolyVoice& dubfx_poly_voice(int idx) {
    if (idx < 0) idx = 0;
    if (idx >= DUBFX_POLY_VOICES) idx = DUBFX_POLY_VOICES - 1;
    return dubfx_poly_bank.voices[idx];
}

[[gnu::noinline]] static void dubfx_poly_reengage(DubfxPolyVoice& v) {
    v.eng.reengage();
    v.formant.resetFilterState();
    v.pos = 0;
    for (int i = 0; i < DUBFX_POLY_BS; i++) { v.inBuf[i] = 0.0f; v.outBuf[i] = 0.0f; }
}

static inline void dubfx_poly_apply(DubfxPolyVoice& v, float scale, float formantDepth, float engaged) {
    if (scale != v.lastScale) { v.eng.setPitchScale(scale); v.lastScale = scale; }
    const SnacPeriodTracker& snac = dubfx_poly_shared_snac();
    if (snac.m_periodValid && snac.m_periodF > 0.0f && scale > 0.0f && dubfx_poly_confident())
        v.formant.setOutputPeriodSamples(snac.m_periodF / scale);
    if (formantDepth != v.lastFormant) {
        v.lastFormant = formantDepth;
        v.formant.setFormantOctaves(formantDepth);
    }
    bool eng = engaged >= 0.5f;
    if (eng && !v.lastEngaged) dubfx_poly_reengage(v);
    v.lastEngaged = eng;
}

static inline void dubfx_poly_shape_block(DubfxPolyVoice& v) {
    bool shiftFormants = v.lastFormant != 0.0f;
    if (shiftFormants) v.formant.beginBlock(DUBFX_POLY_BS);
    for (int i = 0; i < DUBFX_POLY_BS; i++) {
        float wet = v.outBuf[i];
        if (shiftFormants) wet = v.formant.process(wet);
        else v.formant.observe(wet);
        float sib = v.sibilance.update(v.inBuf[i], v.eng.periodOk());
        if (sib > 0.0f) {
            wet = wet * (1.0f - sib * 0.85f) + v.inBuf[i] * (sib * 0.85f);
        }
        v.outBuf[i] = wet;
    }
}

[[gnu::noinline]] static void dubfx_poly_run_block(DubfxPolyVoice& v) {
    v.eng.processBlock(v.inBuf, v.outBuf, DUBFX_POLY_BS);
    dubfx_poly_shape_block(v);
    v.pos = 0;
}

extern "C" inline float dubfx_pitch_tick_poly(float x, float voiceIdx, float scale, float formant, float engaged) {
    DubfxPolyVoice& v = dubfx_poly_voice((int)(voiceIdx + 0.5f));
    if (voiceIdx < 0.5f) dubfx_poly_shared_snac().tick(x);
    dubfx_poly_apply(v, scale, formant, engaged);

    if (!v.lastEngaged) return x;

    float y = v.outBuf[v.pos];
    v.inBuf[v.pos] = x;
    v.pos++;
    if (v.pos >= DUBFX_POLY_BS) dubfx_poly_run_block(v);
    return y;
}

extern "C" inline float dubfx_pitch_confidence_poly(float, float engaged) {
    return engaged >= 0.5f ? dubfx_poly_bank.shared.confidence() : 0.0f;
}

#endif

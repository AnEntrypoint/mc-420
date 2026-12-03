#ifndef DUBFX_PITCH_FFI_H
#define DUBFX_PITCH_FFI_H

#include "soladSnacOctaver.h"

static const int DUBFX_BS = 16;

struct DubfxMonoShifter {
    EngineSoladSnac eng;
    float lastScale = 1.0f;
    float lastFormant = 0.0f;
    bool lastEngaged = false;
    float inBuf[DUBFX_BS] = {};
    float outBuf[DUBFX_BS] = {};
    int pos = 0;
};

static DubfxMonoShifter dubfx_mono;

static inline EngineSoladSnac& dubfx_engine() { return dubfx_mono.eng; }

[[gnu::noinline]] static void dubfx_pitch_reengage() { dubfx_mono.eng.reengage(); }

static inline void dubfx_pitch_apply(float scale, float formantDepth, float engaged) {
    DubfxMonoShifter& m = dubfx_mono;
    if (scale != m.lastScale) { m.eng.setPitchScale(scale); m.lastScale = scale; }
    if (formantDepth != m.lastFormant) { m.eng.setFormantDepth(formantDepth); m.lastFormant = formantDepth; }
    bool eng = engaged >= 0.5f;
    if (eng && !m.lastEngaged) dubfx_pitch_reengage();
    m.lastEngaged = eng;
}

[[gnu::noinline]] static void dubfx_pitch_run_block() {
    dubfx_mono.eng.processBlock(dubfx_mono.inBuf, dubfx_mono.outBuf, DUBFX_BS);
    dubfx_mono.pos = 0;
}

extern "C" inline float dubfx_pitch_tick(float x, float scale, float formant, float engaged) {
    dubfx_pitch_apply(scale, formant, engaged);

    DubfxMonoShifter& m = dubfx_mono;
    if (!m.lastEngaged) return x;

    float y = m.outBuf[m.pos];
    m.inBuf[m.pos] = x;
    m.pos++;
    if (m.pos >= DUBFX_BS) dubfx_pitch_run_block();
    return y;
}

#endif

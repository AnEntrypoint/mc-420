#ifndef ALOOP_OUTPUT_MIX_H
#define ALOOP_OUTPUT_MIX_H

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace aloop {

inline void rampGainBlock(float& now, float target, float step, float* gain, int n) {
    if (now == target) {
        std::fill(gain, gain + n, target);
        return;
    }
    for (int i = 0; i < n; i++) {
        if (now < target) { now += step; if (now > target) now = target; }
        else if (now > target) { now -= step; if (now < target) now = target; }
        gain[i] = now;
    }
}

inline void mixMasterBlock(const float* loopSum, float loopGate, const float* fx, const float* mixOnly,
                           const float* gain, float* master, int n) {
    for (int i = 0; i < n; i++) master[i] = (loopSum[i] * loopGate + fx[i] + mixOnly[i]) * gain[i];
}

inline void sumBlock(const float* a, const float* b, float* out, int n) {
    for (int i = 0; i < n; i++) out[i] = a[i] + b[i];
}

inline void interleaveOutput(const float* first, const float* second, const float* rest, float* out, int n, int ch) {
    if (ch == 2) {
        for (int i = 0; i < n; i++) { out[2 * i] = first[i]; out[2 * i + 1] = second[i]; }
        return;
    }
    for (int i = 0; i < n; i++) {
        float* frame = out + (size_t)i * ch;
        frame[0] = first[i];
        if (ch > 1) frame[1] = second[i];
        for (int c = 2; c < ch; c++) frame[c] = rest[i];
    }
}

inline int16_t clampToInt16(float x) {
    const float v = x * 32768.0f;
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

inline void mirrorToInt16(const float* x, int16_t* out, int n, int ch) {
    if (ch == 2) {
        for (int i = 0; i < n; i++) { const int16_t s = clampToInt16(x[i]); out[2 * i] = s; out[2 * i + 1] = s; }
        return;
    }
    for (int i = 0; i < n; i++) {
        const int16_t s = clampToInt16(x[i]);
        for (int c = 0; c < ch; c++) out[(size_t)i * ch + c] = s;
    }
}

inline float absPeakBlock(const float* x, int n) {
    typedef float Lanes __attribute__((vector_size(16)));
    const Lanes zero = {0.0f, 0.0f, 0.0f, 0.0f};
    Lanes peak = zero;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        Lanes a;
        std::memcpy(&a, x + i, sizeof a);
        a = a < zero ? -a : a;
        peak = a > peak ? a : peak;
    }
    float p = 0.0f;
    for (int k = 0; k < 4; k++) if (peak[k] > p) p = peak[k];
    for (; i < n; i++) { const float a = x[i] < 0.0f ? -x[i] : x[i]; if (a > p) p = a; }
    return p;
}

}

#endif

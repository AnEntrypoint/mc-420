#ifndef ALOOP_SEAM_CORRECTION_H
#define ALOOP_SEAM_CORRECTION_H

#include <cstddef>

namespace aloop {

inline void dropFrameSeam(const float* in, float* out, int frames, int ch) {
    for (int t = 0; t < frames; t++) {
        const float g = (float)(t + 1) / (float)frames;
        const float* a = in + (size_t)t * ch;
        const float* b = a + ch;
        float* o = out + (size_t)t * ch;
        for (int c = 0; c < ch; c++) o[c] = a[c] + g * (b[c] - a[c]);
    }
}

inline void insertFrameSeam(const float* in, float* out, int frames, int ch) {
    for (int c = 0; c < ch; c++) out[c] = in[c];
    for (int t = 1; t < frames; t++) {
        const float d = (float)t / (float)frames;
        const float* a = in + (size_t)t * ch;
        const float* p = a - ch;
        float* o = out + (size_t)t * ch;
        for (int c = 0; c < ch; c++) o[c] = a[c] + d * (p[c] - a[c]);
    }
    for (int c = 0; c < ch; c++) out[(size_t)frames * ch + c] = in[(size_t)(frames - 1) * ch + c];
}

inline void concealMirror(float* out, const float* last, int frames, int ch) {
    for (int i = 0; i < frames; i++) {
        const int src = frames - 1 - i;
        const float g = (float)src / (float)frames;
        for (int c = 0; c < ch; c++) out[(size_t)i * ch + c] = last[(size_t)src * ch + c] * g;
    }
}

inline void fadeInCopy(float* out, const float* src, int frames, int ch) {
    for (int i = 0; i < frames; i++) {
        const float g = (float)(i + 1) / (float)frames;
        for (int c = 0; c < ch; c++) out[(size_t)i * ch + c] = src[(size_t)i * ch + c] * g;
    }
}

}

#endif

#ifndef ALOOP_PCM_FORMAT_BEFORE_H
#define ALOOP_PCM_FORMAT_BEFORE_H

#include <cstdint>
#include <cstring>

namespace aloop_before {

enum class PcmFormat { S32, S24In32, Float32, S24Packed, S16 };

inline int pcmBytes(PcmFormat f) {
    switch (f) {
    case PcmFormat::S24Packed: return 3;
    case PcmFormat::S16: return 2;
    default: return 4;
    }
}

inline const char* pcmName(PcmFormat f) {
    switch (f) {
    case PcmFormat::S32: return "S32_LE";
    case PcmFormat::S24In32: return "S24_LE";
    case PcmFormat::Float32: return "FLOAT_LE";
    case PcmFormat::S24Packed: return "S24_3LE";
    case PcmFormat::S16: return "S16_LE";
    }
    return "?";
}

inline float pcmRead(const uint8_t* p, PcmFormat f) {
    switch (f) {
    case PcmFormat::S32: {
        int32_t v = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
        return (float)v / 2147483648.0f;
    }
    case PcmFormat::S24In32: {
        int32_t v = (int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24)) >> 8;
        return (float)v / 8388608.0f;
    }
    case PcmFormat::Float32: {
        float v;
        memcpy(&v, p, 4);
        return v;
    }
    case PcmFormat::S24Packed: {
        int32_t v = (int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24)) >> 8;
        return (float)v / 8388608.0f;
    }
    case PcmFormat::S16: {
        int16_t v = (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
        return (float)v / 32768.0f;
    }
    }
    return 0.0f;
}

inline int32_t pcmScale(float v, float full, int32_t lo, int32_t hi) {
    float x = v * full;
    if (x >= (float)hi) return hi;
    if (x <= (float)lo) return lo;
    return (int32_t)x;
}

inline void pcmWrite(uint8_t* p, PcmFormat f, float v) {
    switch (f) {
    case PcmFormat::S32: {
        int32_t s;
        float x = v * 2147483648.0f;
        if (x > 2147483647.0f) s = 2147483647;
        else if (x < -2147483648.0f) s = (int32_t)0x80000000u;
        else s = (int32_t)x;
        uint32_t u = (uint32_t)s;
        p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8); p[2] = (uint8_t)(u >> 16); p[3] = (uint8_t)(u >> 24);
        return;
    }
    case PcmFormat::S24In32: {
        uint32_t u = (uint32_t)pcmScale(v, 8388608.0f, -8388608, 8388607);
        p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8); p[2] = (uint8_t)(u >> 16); p[3] = (u & 0x800000u) ? 0xFF : 0x00;
        return;
    }
    case PcmFormat::Float32:
        memcpy(p, &v, 4);
        return;
    case PcmFormat::S24Packed: {
        uint32_t u = (uint32_t)pcmScale(v, 8388608.0f, -8388608, 8388607);
        p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8); p[2] = (uint8_t)(u >> 16);
        return;
    }
    case PcmFormat::S16: {
        uint32_t u = (uint32_t)pcmScale(v, 32768.0f, -32768, 32767);
        p[0] = (uint8_t)u; p[1] = (uint8_t)(u >> 8);
        return;
    }
    }
}

inline void pcmToFloat(const uint8_t* __restrict in, PcmFormat f, float* __restrict out, int n) {
    switch (f) {
    case PcmFormat::S32:
        for (int i = 0; i < n; i++) { int32_t v; memcpy(&v, in + 4 * i, 4); out[i] = (float)v * (1.0f / 2147483648.0f); }
        return;
    case PcmFormat::S16:
        for (int i = 0; i < n; i++) { int16_t v; memcpy(&v, in + 2 * i, 2); out[i] = (float)v * (1.0f / 32768.0f); }
        return;
    case PcmFormat::Float32:
        memcpy(out, in, (size_t)n * 4);
        return;
    default:
        for (int i = 0; i < n; i++) out[i] = pcmRead(in + (size_t)i * pcmBytes(f), f);
        return;
    }
}

inline void floatToPcm(const float* __restrict in, PcmFormat f, uint8_t* __restrict out, int n) {
    switch (f) {
    case PcmFormat::S32:
        for (int i = 0; i < n; i++) {
            float x = in[i] * 2147483648.0f;
            int32_t v = x > 2147483647.0f ? 2147483647 : (x < -2147483648.0f ? (int32_t)0x80000000u : (int32_t)x);
            memcpy(out + 4 * i, &v, 4);
        }
        return;
    case PcmFormat::S16:
        for (int i = 0; i < n; i++) {
            float x = in[i] * 32768.0f;
            int16_t v = (int16_t)(x >= 32767.0f ? 32767 : (x <= -32768.0f ? -32768 : (int32_t)x));
            memcpy(out + 2 * i, &v, 2);
        }
        return;
    case PcmFormat::Float32:
        memcpy(out, in, (size_t)n * 4);
        return;
    default:
        for (int i = 0; i < n; i++) pcmWrite(out + (size_t)i * pcmBytes(f), f, in[i]);
        return;
    }
}

}

#endif

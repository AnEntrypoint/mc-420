#ifndef ALOOP_PCM_FORMAT_H
#define ALOOP_PCM_FORMAT_H

#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace aloop {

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

#if defined(__aarch64__)
namespace pcm_neon {

alignas(16) inline constexpr uint8_t kTop24FromBytes0To11[16] = {255, 0, 1, 2, 255, 3, 4, 5, 255, 6, 7, 8, 255, 9, 10, 11};
alignas(16) inline constexpr uint8_t kTop24FromBytes12To23[16] = {255, 12, 13, 14, 255, 15, 16, 17, 255, 18, 19, 20, 255, 21, 22, 23};
alignas(16) inline constexpr uint8_t kTop24FromBytes24To35[16] = {255, 8, 9, 10, 255, 11, 12, 13, 255, 14, 15, 16, 255, 17, 18, 19};
alignas(16) inline constexpr uint8_t kTop24FromBytes36To47[16] = {255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255, 13, 14, 15};
alignas(16) inline constexpr uint8_t kPackedBytes0To15[16] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 16, 17, 18, 20};
alignas(16) inline constexpr uint8_t kPackedBytes16To31[16] = {5, 6, 8, 9, 10, 12, 13, 14, 16, 17, 18, 20, 21, 22, 24, 25};
alignas(16) inline constexpr uint8_t kPackedBytes32To47[16] = {10, 12, 13, 14, 16, 17, 18, 20, 21, 22, 24, 25, 26, 28, 29, 30};

inline int32x4_t s24FromFloat(float32x4_t x) {
    return vminq_s32(vmaxq_s32(vcvtq_n_s32_f32(x, 23), vdupq_n_s32(-8388608)), vdupq_n_s32(8388607));
}

inline float32x4_t floatFromTopAligned(uint8x16_t top) { return vcvtq_n_f32_s32(vreinterpretq_s32_u8(top), 31); }

inline uint8x16_t loadTwelveBytes(const uint8_t* p) {
    uint32_t last;
    memcpy(&last, p + 8, 4);
    return vcombine_u8(vld1_u8(p), vreinterpret_u8_u32(vdup_n_u32(last)));
}

inline void storeTwelveBytes(uint8_t* p, uint8x16_t bytes) {
    vst1_u8(p, vget_low_u8(bytes));
    const uint32_t last = vgetq_lane_u32(vreinterpretq_u32_u8(bytes), 2);
    memcpy(p + 8, &last, 4);
}

template <typename DecodeFour>
inline int readWords(const uint8_t* in, float* out, int n, DecodeFour decodeFour) {
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const uint8_t* p = in + (size_t)i * 4;
        const float32x4_t a = decodeFour(vld1q_u8(p)), b = decodeFour(vld1q_u8(p + 16));
        const float32x4_t c = decodeFour(vld1q_u8(p + 32)), d = decodeFour(vld1q_u8(p + 48));
        vst1q_f32(out + i, a);
        vst1q_f32(out + i + 4, b);
        vst1q_f32(out + i + 8, c);
        vst1q_f32(out + i + 12, d);
    }
    for (; i + 4 <= n; i += 4) vst1q_f32(out + i, decodeFour(vld1q_u8(in + (size_t)i * 4)));
    return i;
}

inline int readS16(const uint8_t* in, float* out, int n) {
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const int16x8_t lo = vreinterpretq_s16_u8(vld1q_u8(in + (size_t)i * 2));
        const int16x8_t hi = vreinterpretq_s16_u8(vld1q_u8(in + (size_t)i * 2 + 16));
        vst1q_f32(out + i, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(lo)), 15));
        vst1q_f32(out + i + 4, vcvtq_n_f32_s32(vmovl_high_s16(lo), 15));
        vst1q_f32(out + i + 8, vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(hi)), 15));
        vst1q_f32(out + i + 12, vcvtq_n_f32_s32(vmovl_high_s16(hi), 15));
    }
    for (; i + 4 <= n; i += 4) vst1q_f32(out + i, vcvtq_n_f32_s32(vmovl_s16(vreinterpret_s16_u8(vld1_u8(in + (size_t)i * 2))), 15));
    return i;
}

inline int readS24Packed(const uint8_t* in, float* out, int n) {
    const uint8x16_t lanes0 = vld1q_u8(kTop24FromBytes0To11), lanes1 = vld1q_u8(kTop24FromBytes12To23);
    const uint8x16_t lanes2 = vld1q_u8(kTop24FromBytes24To35), lanes3 = vld1q_u8(kTop24FromBytes36To47);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const uint8_t* p = in + (size_t)i * 3;
        const uint8x16_t r0 = vld1q_u8(p), r1 = vld1q_u8(p + 16), r2 = vld1q_u8(p + 32);
        const float32x4_t a = floatFromTopAligned(vqtbl1q_u8(r0, lanes0));
        const float32x4_t b = floatFromTopAligned(vqtbl2q_u8(uint8x16x2_t{{r0, r1}}, lanes1));
        const float32x4_t c = floatFromTopAligned(vqtbl2q_u8(uint8x16x2_t{{r1, r2}}, lanes2));
        const float32x4_t d = floatFromTopAligned(vqtbl1q_u8(r2, lanes3));
        vst1q_f32(out + i, a);
        vst1q_f32(out + i + 4, b);
        vst1q_f32(out + i + 8, c);
        vst1q_f32(out + i + 12, d);
    }
    for (; i + 4 <= n; i += 4) vst1q_f32(out + i, floatFromTopAligned(vqtbl1q_u8(loadTwelveBytes(in + (size_t)i * 3), lanes0)));
    return i;
}

template <typename EncodeFour>
inline int writeWords(const float* in, uint8_t* out, int n, EncodeFour encodeFour) {
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        uint8_t* p = out + (size_t)i * 4;
        const int32x4_t a = encodeFour(vld1q_f32(in + i)), b = encodeFour(vld1q_f32(in + i + 4));
        const int32x4_t c = encodeFour(vld1q_f32(in + i + 8)), d = encodeFour(vld1q_f32(in + i + 12));
        vst1q_u8(p, vreinterpretq_u8_s32(a));
        vst1q_u8(p + 16, vreinterpretq_u8_s32(b));
        vst1q_u8(p + 32, vreinterpretq_u8_s32(c));
        vst1q_u8(p + 48, vreinterpretq_u8_s32(d));
    }
    for (; i + 4 <= n; i += 4) vst1q_u8(out + (size_t)i * 4, vreinterpretq_u8_s32(encodeFour(vld1q_f32(in + i))));
    return i;
}

inline int32x4_t s16Wide(const float* p) { return vcvtq_n_s32_f32(vld1q_f32(p), 15); }

inline int writeS16(const float* in, uint8_t* out, int n) {
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const int16x8_t lo = vqmovn_high_s32(vqmovn_s32(s16Wide(in + i)), s16Wide(in + i + 4));
        const int16x8_t hi = vqmovn_high_s32(vqmovn_s32(s16Wide(in + i + 8)), s16Wide(in + i + 12));
        vst1q_u8(out + (size_t)i * 2, vreinterpretq_u8_s16(lo));
        vst1q_u8(out + (size_t)i * 2 + 16, vreinterpretq_u8_s16(hi));
    }
    for (; i + 4 <= n; i += 4) vst1_u8(out + (size_t)i * 2, vreinterpret_u8_s16(vqmovn_s32(s16Wide(in + i))));
    return i;
}

inline int writeS24Packed(const float* in, uint8_t* out, int n) {
    const uint8x16_t bytes0 = vld1q_u8(kPackedBytes0To15), bytes1 = vld1q_u8(kPackedBytes16To31), bytes2 = vld1q_u8(kPackedBytes32To47);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        uint8_t* p = out + (size_t)i * 3;
        const uint8x16_t a = vreinterpretq_u8_s32(s24FromFloat(vld1q_f32(in + i)));
        const uint8x16_t b = vreinterpretq_u8_s32(s24FromFloat(vld1q_f32(in + i + 4)));
        const uint8x16_t c = vreinterpretq_u8_s32(s24FromFloat(vld1q_f32(in + i + 8)));
        const uint8x16_t d = vreinterpretq_u8_s32(s24FromFloat(vld1q_f32(in + i + 12)));
        vst1q_u8(p, vqtbl2q_u8(uint8x16x2_t{{a, b}}, bytes0));
        vst1q_u8(p + 16, vqtbl2q_u8(uint8x16x2_t{{b, c}}, bytes1));
        vst1q_u8(p + 32, vqtbl2q_u8(uint8x16x2_t{{c, d}}, bytes2));
    }
    for (; i + 4 <= n; i += 4)
        storeTwelveBytes(out + (size_t)i * 3, vqtbl1q_u8(vreinterpretq_u8_s32(s24FromFloat(vld1q_f32(in + i))), bytes0));
    return i;
}

inline int toFloat(const uint8_t* in, PcmFormat f, float* out, int n) {
    switch (f) {
    case PcmFormat::S32: return readWords(in, out, n, [](uint8x16_t w) { return vcvtq_n_f32_s32(vreinterpretq_s32_u8(w), 31); });
    case PcmFormat::S24In32: return readWords(in, out, n, [](uint8x16_t w) { return vcvtq_n_f32_s32(vshlq_n_s32(vreinterpretq_s32_u8(w), 8), 31); });
    case PcmFormat::S24Packed: return readS24Packed(in, out, n);
    case PcmFormat::S16: return readS16(in, out, n);
    case PcmFormat::Float32: return 0;
    }
    return 0;
}

inline int fromFloat(const float* in, PcmFormat f, uint8_t* out, int n) {
    switch (f) {
    case PcmFormat::S32: return writeWords(in, out, n, [](float32x4_t x) { return vcvtq_n_s32_f32(x, 31); });
    case PcmFormat::S24In32: return writeWords(in, out, n, [](float32x4_t x) { return s24FromFloat(x); });
    case PcmFormat::S24Packed: return writeS24Packed(in, out, n);
    case PcmFormat::S16: return writeS16(in, out, n);
    case PcmFormat::Float32: return 0;
    }
    return 0;
}

}
#endif

inline void pcmToFloat(const uint8_t* __restrict in, PcmFormat f, float* __restrict out, int n) {
#if defined(__aarch64__)
    if (f != PcmFormat::Float32) {
        const int vectored = pcm_neon::toFloat(in, f, out, n);
        in += (size_t)vectored * pcmBytes(f);
        out += vectored;
        n -= vectored;
    }
#endif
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
#if defined(__aarch64__)
    if (f != PcmFormat::Float32) {
        const int vectored = pcm_neon::fromFloat(in, f, out, n);
        in += vectored;
        out += (size_t)vectored * pcmBytes(f);
        n -= vectored;
    }
#endif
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

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../../src/dsp/pcm_format.h"

using aloop::PcmFormat;

static int failures = 0;

static void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static int32_t legacyS32(float v) {
    float x = v * 2147483648.0f;
    return (int32_t)(x > 2147483647.0f ? 2147483647 : (x < -2147483648.0f ? -2147483648.0f : x));
}

int main() {
    const PcmFormat formats[] = { PcmFormat::S32, PcmFormat::S24In32, PcmFormat::Float32, PcmFormat::S24Packed, PcmFormat::S16 };
    const float tolerance[] = { 1e-6f, 2e-7f, 0.0f, 2e-7f, 4e-5f };
    for (int fi = 0; fi < 5; fi++) {
        PcmFormat f = formats[fi];
        float worst = 0.0f;
        for (int k = -1000; k <= 1000; k++) {
            float v = 0.999f * (float)k / 1000.0f;
            uint8_t buf[4] = {};
            aloop::pcmWrite(buf, f, v);
            float back = aloop::pcmRead(buf, f);
            worst = fmaxf(worst, fabsf(back - v));
        }
        char what[96];
        snprintf(what, sizeof what, "%s round trip worst error %.3g within one step", aloop::pcmName(f), worst);
        check(worst <= tolerance[fi] + 1.0f / (float)(1 << (aloop::pcmBytes(f) == 2 ? 15 : 23)), what);
        uint8_t hi[4] = {}, lo[4] = {};
        aloop::pcmWrite(hi, f, 4.0f);
        aloop::pcmWrite(lo, f, -4.0f);
        if (f != PcmFormat::Float32) {
            snprintf(what, sizeof what, "%s clips +-4.0 to full scale", aloop::pcmName(f));
            check(aloop::pcmRead(hi, f) > 0.999f && aloop::pcmRead(lo, f) <= -0.999f, what);
        }
    }
    bool same = true;
    for (int k = -2000; k <= 2000; k++) {
        float v = (float)k / 1000.0f;
        uint8_t buf[4];
        aloop::pcmWrite(buf, PcmFormat::S32, v);
        int32_t got = (int32_t)((uint32_t)buf[0] | ((uint32_t)buf[1] << 8) | ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24));
        if (got != legacyS32(v)) same = false;
    }
    check(same, "S32_LE output is bit-identical to the previous int32 conversion");
    uint8_t neg[4] = { 0x00, 0x00, 0x80, 0xFF };
    check(fabsf(aloop::pcmRead(neg, PcmFormat::S24In32) + 1.0f) < 1e-6f, "S24_LE reads 0x800000 as -1.0");
    for (int fi = 0; fi < 5; fi++) {
        PcmFormat f = formats[fi];
        float src[64];
        for (int i = 0; i < 64; i++) src[i] = 1.9f * (float)(i - 32) / 33.0f;
        uint8_t blockOut[64 * 4], sampleOut[64 * 4];
        aloop::floatToPcm(src, f, blockOut, 64);
        for (int i = 0; i < 64; i++) aloop::pcmWrite(sampleOut + i * aloop::pcmBytes(f), f, src[i]);
        float blockBack[64];
        aloop::pcmToFloat(blockOut, f, blockBack, 64);
        bool same = memcmp(blockOut, sampleOut, (size_t)64 * aloop::pcmBytes(f)) == 0;
        for (int i = 0; i < 64; i++) same = same && blockBack[i] == aloop::pcmRead(blockOut + i * aloop::pcmBytes(f), f);
        char what[96];
        snprintf(what, sizeof what, "%s block conversion matches the per-sample conversion", aloop::pcmName(f));
        check(same, what);
    }
    printf(failures ? "pcm-format: FAIL\n" : "pcm-format: PASS\n");
    return failures ? 1 : 0;
}

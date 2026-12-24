#ifndef ALOOP_CAPTURE_ROUTE_H
#define ALOOP_CAPTURE_ROUTE_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aloop {

inline void splitCaptureFrame(const float* frame, int capCh, int inputChannels, const float* inputRecGain,
                              bool ko2Instrument, float& toFin, float& toMix, float& toRec) {
    float recAcc = 0.0f;
    float mixAcc = 0.0f;
    for (int c = 0; c < capCh; c++) {
        const float s = frame[c];
        if (c < inputChannels) {
            recAcc += s * inputRecGain[c];
            mixAcc += s * (1.0f - inputRecGain[c]);
        } else {
            recAcc += s;
        }
    }
    if (ko2Instrument) {
        toFin = 0.0f;
        toMix = 0.0f;
        toRec = recAcc / (float)capCh;
        return;
    }
    toFin = recAcc / (float)capCh;
    toMix = mixAcc / (float)capCh;
    toRec = 0.0f;
}

inline void splitCaptureBlock(const float* frames, int n, int capCh, int inputChannels, const float* inputRecGain,
                              bool ko2Instrument, float* toFin, float* toMix, float* toRec) {
    const float perChannel = 1.0f / (float)capCh;
    if (capCh == 2 && inputChannels >= 2) {
        const float g0 = inputRecGain[0], g1 = inputRecGain[1];
        const float m0 = 1.0f - g0, m1 = 1.0f - g1;
        if (ko2Instrument) {
            for (int i = 0; i < n; i++) {
                toRec[i] = (frames[2 * i] * g0 + frames[2 * i + 1] * g1) * perChannel;
                toFin[i] = 0.0f;
                toMix[i] = 0.0f;
            }
            return;
        }
        for (int i = 0; i < n; i++) {
            const float s0 = frames[2 * i], s1 = frames[2 * i + 1];
            toFin[i] = (s0 * g0 + s1 * g1) * perChannel;
            toMix[i] = (s0 * m0 + s1 * m1) * perChannel;
            toRec[i] = 0.0f;
        }
        return;
    }
    for (int i = 0; i < n; i++) {
        const float* frame = frames + (size_t)i * capCh;
        float recAcc = 0.0f;
        float mixAcc = 0.0f;
        for (int c = 0; c < capCh; c++) {
            const float s = frame[c];
            if (c < inputChannels) {
                recAcc += s * inputRecGain[c];
                mixAcc += s * (1.0f - inputRecGain[c]);
            } else {
                recAcc += s;
            }
        }
        toFin[i] = ko2Instrument ? 0.0f : recAcc * perChannel;
        toMix[i] = ko2Instrument ? 0.0f : mixAcc * perChannel;
        toRec[i] = ko2Instrument ? recAcc * perChannel : 0.0f;
    }
}

inline float captureMeanPeak(const float* frames, int n, int capCh) {
    const float perChannel = 1.0f / (float)capCh;
    float peak = 0.0f;
    if (capCh == 2) {
        for (int i = 0; i < n; i++) peak = std::max(peak, std::fabs((frames[2 * i] + frames[2 * i + 1]) * perChannel));
        return peak;
    }
    for (int i = 0; i < n; i++) {
        const float* frame = frames + (size_t)i * capCh;
        float sum = 0.0f;
        for (int c = 0; c < capCh; c++) sum += frame[c];
        peak = std::max(peak, std::fabs(sum * perChannel));
    }
    return peak;
}

inline void sumRecordTap(const float* chainTap, const float* ko2Rec, int n, float* recordTap) {
    for (int i = 0; i < n; i++) recordTap[i] = chainTap[i] + ko2Rec[i];
}

inline float ko2LoopFeed(float ko2Sample, float shiftGain) {
    return ko2Sample * shiftGain;
}

inline int32_t sampleInt(float x) {
    return (int32_t)std::lrint(x * 32768.0f);
}

inline int recordFeedFrames(const float* chainTap, int chainN, const float* ko2Raw, int ko2N, float* out) {
    for (int i = 0; i < ko2N; i++) out[i] = (i < chainN ? chainTap[i] : 0.0f) + ko2Raw[i];
    return ko2N;
}

}

#endif

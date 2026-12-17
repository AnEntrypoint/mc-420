#ifndef ALOOP_CAPTURE_ROUTE_H
#define ALOOP_CAPTURE_ROUTE_H

#include <cmath>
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

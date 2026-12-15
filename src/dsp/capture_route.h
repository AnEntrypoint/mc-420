#ifndef ALOOP_CAPTURE_ROUTE_H
#define ALOOP_CAPTURE_ROUTE_H

namespace aloop {

inline void splitCaptureFrame(const float* frame, int capCh, int inputChannels, const float* inputRecGain,
                              bool ko2Instrument, float& toFin, float& toMix) {
    if (ko2Instrument) {
        toFin = 0.0f;
        toMix = 0.0f;
        return;
    }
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
    toFin = recAcc / (float)capCh;
    toMix = mixAcc / (float)capCh;
}

}

#endif

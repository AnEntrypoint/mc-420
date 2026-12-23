#ifndef ALOOP_INPUT_LEVEL_H
#define ALOOP_INPUT_LEVEL_H

#include "level_line.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aloop {

constexpr int kLevelledInputs = 2;
constexpr float kInputLevelAtUnity = 0.5f;
constexpr float kInputLevelCatchesUnity = 0.004f;
constexpr const char* kInputLevelParams[kLevelledInputs] = { "input1/level", "input2/level" };

inline float inputGainOf(float dial01) {
    const float v = std::min(1.0f, std::max(0.0f, dial01));
    if (std::fabs(v - kInputLevelAtUnity) <= kInputLevelCatchesUnity) return 1.0f;
    return 4.0f * v * v;
}

template <class Params>
void bindInputLevels(Params& params) {
    for (const char* name : kInputLevelParams) params.bindHeld(name, kInputLevelAtUnity);
}

class InputLevels {
public:
    void aimAt(int input, float dial01) { m_line[input].aimAt(inputGainOf(dial01)); }

    bool restsAtUnity() const {
        for (const LevelLine& line : m_line) if (!line.restsAt(1.0f)) return false;
        return true;
    }

    void apply(float* frames, int n, int channels) {
        if (restsAtUnity()) return;
        const int levelled = std::min(channels, kLevelledInputs);
        for (int i = 0; i < n; i++) {
            float* const frame = frames + (size_t)i * (size_t)channels;
            for (int c = 0; c < levelled; c++) frame[c] *= m_line[c].next();
        }
    }

private:
    LevelLine m_line[kLevelledInputs] = { LevelLine(1.0f), LevelLine(1.0f) };
};

inline void peaksOfInputs(const float* frames, int n, int channels, float* peaks) {
    for (int c = 0; c < kLevelledInputs; c++) {
        float peak = 0.0f;
        if (c < channels)
            for (int i = 0; i < n; i++) peak = std::max(peak, std::fabs(frames[(size_t)i * (size_t)channels + (size_t)c]));
        peaks[c] = peak;
    }
}

}

#endif

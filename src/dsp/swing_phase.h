#ifndef ALOOP_SWING_PHASE_H
#define ALOOP_SWING_PHASE_H

#include <cmath>
#include <cstdint>

#include "remembered_math.h"

namespace aloop {

inline bool isOddCell(double cellIndex) {
    return ((int64_t)cellIndex & 1) != 0;
}

struct SwungPhase {
    double phaseSamples;
    double phaseSlope;
    double beatLenSamples;
    double swingGridBeats;
    double swingDelaySamples;
    double loopLenSamples;
};

template <class Inside>
inline int firstFrameOutside(int first, int n, double framesInside, const Inside& inside) {
    int end = n;
    if (framesInside < (double)(n - first)) end = first + (framesInside < 1.0 ? 1 : (int)framesInside);
    while (end > first + 1 && !inside(end - 1)) end--;
    while (end < n && inside(end)) end++;
    return end;
}

inline void writeFoldedPhase(double* phaseOut, int first, int end, double phaseSamples, double phaseSlope, double offset, double loopLen) {
    const double opening = (phaseSamples + (double)first * phaseSlope) + offset;
    const double closing = (phaseSamples + (double)(end - 1) * phaseSlope) + offset;
    const double lowest = opening < closing ? opening : closing;
    const double highest = opening < closing ? closing : opening;
    if (lowest >= 0.0 && highest < loopLen) {
        for (int i = first; i < end; i++) phaseOut[i] = (phaseSamples + (double)i * phaseSlope) + offset;
    } else if (lowest > -loopLen && highest < 2.0 * loopLen) {
        for (int i = first; i < end; i++) {
            const double p = (phaseSamples + (double)i * phaseSlope) + offset;
            phaseOut[i] = p < 0.0 ? p + loopLen : (p >= loopLen ? p - loopLen : p);
        }
    } else {
        for (int i = first; i < end; i++) phaseOut[i] = foldOnce((phaseSamples + (double)i * phaseSlope) + offset, loopLen);
    }
}

inline double swingCellAt(const SwungPhase& g, int frame) {
    return std::floor((g.phaseSamples + (double)frame * g.phaseSlope) / g.beatLenSamples / g.swingGridBeats);
}

inline void fillSwungPhase(const SwungPhase& g, int n, double* phaseOut) {
    if (!(g.swingDelaySamples > 0.0)) {
        writeFoldedPhase(phaseOut, 0, n, g.phaseSamples, g.phaseSlope, 0.0, g.loopLenSamples);
        return;
    }
    const double cellSamples = g.beatLenSamples * g.swingGridBeats;
    int first = 0;
    while (first < n) {
        const double cell = swingCellAt(g, first);
        const double at = g.phaseSamples + (double)first * g.phaseSlope;
        double framesInside = (double)(n - first);
        if (g.phaseSlope > 0.0) framesInside = std::ceil(((cell + 1.0) * cellSamples - at) / g.phaseSlope);
        else if (g.phaseSlope < 0.0) framesInside = std::floor((at - cell * cellSamples) / -g.phaseSlope) + 1.0;
        const int end = firstFrameOutside(first, n, framesInside, [&](int frame) { return swingCellAt(g, frame) == cell; });
        writeFoldedPhase(phaseOut, first, end, g.phaseSamples, g.phaseSlope, isOddCell(cell) ? -g.swingDelaySamples : 0.0, g.loopLenSamples);
        first = end;
    }
}

}

#endif

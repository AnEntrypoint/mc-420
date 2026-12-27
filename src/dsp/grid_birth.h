#ifndef ALOOP_GRID_BIRTH_H
#define ALOOP_GRID_BIRTH_H

#include <cmath>

namespace aloop {

struct GridBirth {
    double atFirstFrame;
    double beforeTheBlock;
};

inline double phaseWithin(double phase, double length) {
    const double at = std::fmod(phase, length);
    return at < 0.0 ? at + length : at;
}

inline GridBirth gridBirth(double phaseAtFirstFrame, int frames, double advance, double length) {
    const double at = phaseWithin(phaseAtFirstFrame, length);
    return { at, phaseWithin(at - (double)frames * advance, length) };
}

}

#endif

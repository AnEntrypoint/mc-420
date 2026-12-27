#include "../../src/dsp/grid_birth.h"
#include "../../src/dsp/lost_grid.h"
#include "../../src/dsp/swing_phase.h"

#include <array>
#include <cmath>
#include <cstdio>

namespace {

constexpr int kFrames = 64;
int failures = 0;

void judge(const char* what, double atFirstFrame, double due, double advance, double length) {
    const aloop::GridBirth birth = aloop::gridBirth(atFirstFrame, kFrames, advance, length);
    const double phase = aloop::phaseWithin(birth.beforeTheBlock + kFrames * advance, length);
    std::array<double, kFrames> heard{};
    aloop::fillSwungPhase({ phase, advance, length / 4.0, 1.0, 0.0, length }, kFrames, heard.data());
    double worst = 0.0;
    for (int i = 0; i < kFrames; i++) {
        const double gap = aloop::phaseWithin(heard[(size_t)i] - (due + i * advance), length);
        worst = std::fmax(worst, std::fmin(gap, length - gap));
    }
    const double origin = aloop::phaseWithin(birth.atFirstFrame - due, length);
    const bool ok = worst < 1e-6 && std::fmin(origin, length - origin) < 1e-6;
    if (!ok) failures++;
    std::printf("%s %s: the block is off by %.2f samples\n", ok ? "PASS" : "FAIL", what, worst);
}

}

int main() {
    const double length = 96000.0;
    judge("the first take's grid starts on its press", 96000.0 + 37.0, 37.0, 1.0, length);
    judge("a first take under a tempo ratio", 500.0, 500.0, 1.01, length);
    judge("a loaded set starts its phrase where the old one ends", -17.0, length - 17.0, 1.0, length);
    aloop::LostGrid lost;
    lost.keep(length, 1000.0, 480000);
    double resumed = 5.0;
    const bool came = lost.resume(length, 100, 480000 + 6400, 1.0, resumed);
    if (!came) failures++;
    judge("a grid brought back stands where it would be had it stayed", resumed, 7400.0, 1.0, length);
    return failures ? 1 : 0;
}

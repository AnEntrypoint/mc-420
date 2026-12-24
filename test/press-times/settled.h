#ifndef ALOOP_TEST_SETTLED_H
#define ALOOP_TEST_SETTLED_H

#include "apc_grid.h"

#include <algorithm>

namespace aloop {

constexpr int kSettledMs = 100 + (int)std::max({ kLiveTapMs, kStillDrummingMs, kNoSecondThoughtMs, kDrumsComeFirstMs, kPlayDoubleTapMs, kPresetDoubleTapMs, SecondTap::kWithinMs, (unsigned)(kHandRestsMicros / 1000) });
constexpr int kErasesALoopMs = (int)kLoopEraseMs + 100;

}

#endif

#ifndef ALOOP_LOOP_HOLDS_H
#define ALOOP_LOOP_HOLDS_H

#include <cstdint>

namespace aloop {

enum LoopHolds : uint8_t { kHoldsDrums = 1, kHoldsKeys = 2, kHoldsInput = 4 };

}

#endif

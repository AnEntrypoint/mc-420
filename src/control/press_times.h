#ifndef ALOOP_PRESS_TIMES_H
#define ALOOP_PRESS_TIMES_H

#include <cstdint>

#ifndef ALOOP_PRESS_TIMES_PERCENT
#define ALOOP_PRESS_TIMES_PERCENT 100
#endif

namespace aloop {

constexpr int64_t pressTime(int64_t atItsShippedLength) { return atItsShippedLength * ALOOP_PRESS_TIMES_PERCENT / 100; }

}

#endif

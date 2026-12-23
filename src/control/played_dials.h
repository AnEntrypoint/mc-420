#ifndef ALOOP_PLAYED_DIALS_H
#define ALOOP_PLAYED_DIALS_H

#include "dial_names.h"

namespace aloop {

constexpr int kPlayedDials = kDialsNamed;

inline const char* playedDialName(int dial) { return dialName(0, dial, false); }

}

#endif

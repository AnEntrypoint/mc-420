#ifndef ALOOP_DIAL_TURN_H
#define ALOOP_DIAL_TURN_H

#include "controller_profile.h"
#include "played_dials.h"

namespace aloop {

enum class DialSet { None, Page, Played, Station };

struct DialTurn {
    DialSet set = DialSet::None;
    int dial = 0;
    float by = 0.0f;
};

inline DialTurn dialTurnOf(const MidiMsg& m) {
    if (m.type != kControlChange || m.channel != kApcPadChannel) return {};
    struct Range { uint8_t first; DialSet set; float unit; };
    static constexpr Range kRanges[] = {
        { kApcDialTurnFirstCc, DialSet::Page, kCoarseDialTurn },
        { kApcStationDialTurnFirstCc, DialSet::Station, kCoarseDialTurn },
        { kApcPlayedDialTurnFirstCc, DialSet::Played, kCoarseDialTurn },
        { kApcPlayedDialFineFirstCc, DialSet::Played, kFineDialTurn },
        { kApcStationDialFineFirstCc, DialSet::Station, kFineDialTurn },
    };
    for (const Range& r : kRanges)
        if (m.d1 >= r.first && m.d1 < r.first + kPlayedDials) return { r.set, m.d1 - r.first, (float)((int)m.d2 - kDialTurnCentre) * r.unit };
    return {};
}

}

#endif

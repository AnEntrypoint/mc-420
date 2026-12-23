#ifndef ALOOP_DELIBERATE_CLEAR_H
#define ALOOP_DELIBERATE_CLEAR_H

#include "controller_profile.h"

#include <climits>
#include <cstdint>

namespace aloop {

class DeliberateClear {
public:
    static constexpr int64_t kHoldMicros = 1600000;

    bool swallows(int source, const MidiMsg& m, bool shiftHeld, int64_t atMicros) {
        if (!isNoteType(m.type) || m.channel != kApcPadChannel || m.d1 != kApcBtnClearAllNote) return false;
        if (messagePressed(m)) {
            if (shiftHeld) return false;
            source_ = source;
            dueAt_ = atMicros + kHoldMicros;
            return true;
        }
        if (!waits() || source != source_) return false;
        dueAt_ = INT64_MAX;
        return true;
    }

    bool waits() const { return dueAt_ != INT64_MAX; }
    int64_t dueMicros() const { return dueAt_; }
    int source() const { return source_; }
    void forget(int source) { if (source == source_) dueAt_ = INT64_MAX; }

    bool takeDue(int64_t nowMicros) {
        if (nowMicros < dueAt_) return false;
        dueAt_ = INT64_MAX;
        return true;
    }

private:
    int source_ = -1;
    int64_t dueAt_ = INT64_MAX;
};

}

#endif

#ifndef ALOOP_DELIBERATE_CLEAR_H
#define ALOOP_DELIBERATE_CLEAR_H

#include "press_times.h"
#include "apc_grid.h"
#include "controller_profile.h"
#include "dial_turn.h"
#include "keyboard_map.h"

#include <bitset>
#include <climits>
#include <cstdint>

namespace aloop {

class DeliberateClear {
public:
    static constexpr int64_t kHoldMicros = pressTime(1600000);
    static constexpr int64_t kTapMicros = pressTime(350000);

    bool swallows(int source, const MidiMsg& m, bool shiftHeld, int64_t atMicros) {
        const bool isClear = m.d1 == kApcBtnClearAllNote;
        if (!isNoteType(m.type) || m.channel != kApcPadChannel || (!isClear && m.d1 != kApcUndoNote)) return false;
        if (messagePressed(m)) {
            if (shiftHeld && isClear) return false;
            clears_ = isClear;
            source_ = source;
            dueAt_ = atMicros + kHoldMicros;
            down_ = true;
            aimed_ = false;
            tapped_ = false;
            return true;
        }
        if (source != source_) return false;
        const bool wasAimed = down_ && aimed_;
        down_ = false;
        if (wasAimed) return true;
        if (!waits()) return false;
        tapped_ = atMicros - (dueAt_ - kHoldMicros) <= kTapMicros;
        dueAt_ = INT64_MAX;
        return true;
    }

    bool waits() const { return dueAt_ != INT64_MAX; }
    bool clearsWhenDue() const { return waits() && clears_; }
    int64_t dueMicros() const { return dueAt_; }
    int source() const { return source_; }
    void forget(int source) {
        if (source != source_) return;
        dueAt_ = INT64_MAX;
        down_ = false;
        aimed_ = false;
        aimedNotes_.reset();
    }

    bool aimsAt(int source, const MidiMsg& m) {
        if (source != source_ || (m.channel != kApcPadChannel && m.channel != kMapChannel && m.channel != kMapSynthChannel)) return false;
        if (isNoteType(m.type) && !messagePressed(m)) {
            const bool ours = aimedNotes_.test(m.d1 & 127);
            aimedNotes_.reset(m.d1 & 127);
            return ours;
        }
        if (!down_ || (!waits() && !aimed_ && clears_) || !(canBeAimedAt(m) || (!clears_ && isLoopPad(m)))) return false;
        aimed_ = true;
        dueAt_ = INT64_MAX;
        if (isNoteType(m.type)) aimedNotes_.set(m.d1 & 127);
        return true;
    }

    bool takeTap() {
        const bool tapped = tapped_;
        tapped_ = false;
        return tapped;
    }

    bool takeDue(int64_t nowMicros) {
        if (nowMicros < dueAt_) return false;
        dueAt_ = INT64_MAX;
        if (!clears_) return false;
        down_ = false;
        return true;
    }

    static bool isLoopPad(const MidiMsg& m) {
        if (!isNoteType(m.type) || m.channel != kApcPadChannel) return false;
        for (int looper = 0; looper < kLooperCount; looper++) if (kApcLooperNote(looper) == m.d1) return true;
        return false;
    }

private:
    bool clears_ = true;
    static bool canBeAimedAt(const MidiMsg& m) {
        if (m.channel == kMapChannel) return isNoteType(m.type) && m.d1 == kMapEffectsHeldNote;
        if (m.channel == kMapSynthChannel) return m.type == kControlChange && m.d1 < synthpatch::kDials;
        if (dialTurnOf(m).set != DialSet::None) return true;
        return isNoteType(m.type) && (m.d1 == kApcHoldBigMovesNote || m.d1 == kApcBtnDubFx || m.d1 == kApcBtnBuild || m.d1 == kApcBtnCloud || m.d1 == kApcBtnStopAllNote || m.d1 == kApcStopOrPlayNote || m.d1 == kApcTapTempoNote);
    }

    bool down_ = false;
    bool aimed_ = false;
    std::bitset<128> aimedNotes_;
    bool tapped_ = false;
    int source_ = -1;
    int64_t dueAt_ = INT64_MAX;
};

}

#endif

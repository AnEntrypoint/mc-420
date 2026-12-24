#ifndef ALOOP_PRESET_BUTTONS_H
#define ALOOP_PRESET_BUTTONS_H

#include "press_times.h"

#include <climits>
#include <cstdint>

namespace aloop {

constexpr int kPresetButtonSlots = 10;
constexpr unsigned kPresetDoubleTapMs = pressTime(400);
constexpr unsigned kPresetClearHoldMs = pressTime(1000);

enum class PresetLight : uint8_t { Off, Tapped, Stored, SamplerState, SamplerStateAndArrangement };

enum class PresetLedColor : uint8_t { Off, Yellow, Red, Green, GreenBlink };

constexpr PresetLedColor presetLedColor(PresetLight light) {
    return light == PresetLight::Stored                     ? PresetLedColor::Red
         : light == PresetLight::Tapped                     ? PresetLedColor::Yellow
         : light == PresetLight::SamplerState               ? PresetLedColor::Green
         : light == PresetLight::SamplerStateAndArrangement ? PresetLedColor::GreenBlink
                                                            : PresetLedColor::Off;
}

enum class PresetPress : uint8_t { None, StoreState, SwitchState, SwitchStateAndApply, Apply, PlayDrum };
enum class PresetStore : uint8_t { None, Arrangement, Drum };

class PresetButtons {
public:
    struct Slot {
        uint32_t mask = 0;
        uint32_t maskBeforeTaps = 0;
        uint32_t owedMask = 0;
        unsigned pressMs = 0;
        unsigned lastTapMs = 0;
        int drum = -1;
        int pendingDrum = -1;
        int drumHeldAtSecondTap = -1;
        int owedDrum = -1;
        int taps = 0;
        bool hasState = false;
        bool hasArrangement = false;
        bool tapped = false;
        bool held = false;
        bool spent = false;
        bool switched = false;
        bool holdCancelled = false;
        bool storeOwed = false;
    };

    struct DueStore {
        int slot = -1;
        PresetStore kind = PresetStore::None;
        uint32_t mask = 0;
        Slot before;
    };

    PresetPress press(int p, unsigned now_ms, bool sustainHeld = false, bool samplerHasSound = false,
                      uint32_t playingMask = 0, int heldDrum = -1) {
        if (!valid(p)) return PresetPress::None;
        Slot& s = m_slot[p];
        s.held = true;
        s.spent = sustainHeld;
        s.switched = false;
        s.holdCancelled = false;
        s.pressMs = now_ms;
        if (sustainHeld) {
            s.taps = 0;
            if (!samplerHasSound) return PresetPress::None;
            s.hasState = true;
            s.tapped = false;
            s.drum = -1;
            s.pendingDrum = -1;
            m_activeState = p;
            return PresetPress::StoreState;
        }
        if (s.drum >= 0) {
            s.taps = 0;
            return PresetPress::PlayDrum;
        }
        countTap(s, now_ms, playingMask, heldDrum);
        if (s.hasState) {
            s.switched = m_activeState != p;
            m_activeState = p;
            return s.hasArrangement ? PresetPress::SwitchStateAndApply : PresetPress::SwitchState;
        }
        if (s.hasArrangement) return PresetPress::Apply;
        s.tapped = true;
        return PresetPress::None;
    }

    void release(int p) {
        if (valid(p)) m_slot[p].held = false;
    }

    DueStore takeDueStore(unsigned now_ms) {
        for (int p = 0; p < kPresetButtonSlots; p++) {
            Slot& s = m_slot[p];
            if (s.storeOwed) {
                s.storeOwed = false;
                DueStore due = commitStore(p, s.owedMask, s.owedDrum);
                if (due.slot >= 0) return due;
            }
            if (s.taps == 2 && now_ms - s.lastTapMs > kPresetDoubleTapMs) {
                s.taps = 0;
                DueStore due = commitStore(p, s.maskBeforeTaps, s.drumHeldAtSecondTap);
                if (due.slot >= 0) return due;
            }
        }
        return DueStore{};
    }

    unsigned msUntilDueStore(unsigned now_ms) const {
        unsigned soonest = UINT_MAX;
        for (const Slot& s : m_slot) {
            if (s.storeOwed) return 0;
            if (s.taps != 2) continue;
            const unsigned since = now_ms - s.lastTapMs;
            const unsigned left = since <= kPresetDoubleTapMs ? kPresetDoubleTapMs + 1 - since : 0;
            if (left < soonest) soonest = left;
        }
        return soonest;
    }

    void commitDrumStore(int p) {
        if (!valid(p) || m_slot[p].pendingDrum < 0) return;
        Slot& s = m_slot[p];
        s.drum = s.pendingDrum;
        s.pendingDrum = -1;
        s.tapped = false;
        dropArrangement(s);
    }

    void abandonDrumStore(int p) {
        if (valid(p)) m_slot[p].pendingDrum = -1;
    }

    uint32_t pollHold(unsigned now_ms) {
        uint32_t cleared = 0;
        for (int p = 0; p < kPresetButtonSlots; p++) {
            Slot& s = m_slot[p];
            if (!holdClears(s)) continue;
            if (now_ms - s.pressMs < kPresetClearHoldMs) continue;
            m_cleared[p] = s;
            s = Slot{};
            s.held = true;
            s.spent = true;
            if (m_activeState == p) m_activeState = -1;
            cleared |= 1u << p;
        }
        return cleared;
    }

    unsigned msUntilHoldClear(unsigned now_ms) const {
        unsigned soonest = UINT_MAX;
        for (const Slot& s : m_slot) {
            if (!holdClears(s)) continue;
            const unsigned held = now_ms - s.pressMs;
            const unsigned left = held < kPresetClearHoldMs ? kPresetClearHoldMs - held : 0;
            if (left < soonest) soonest = left;
        }
        return soonest;
    }

    void markActed(int p) {
        if (valid(p)) m_slot[p].switched = true;
    }

    void interruptHolds(int exceptSlot) {
        for (int p = 0; p < kPresetButtonSlots; p++)
            if (p != exceptSlot && m_slot[p].held) m_slot[p].holdCancelled = true;
    }

    void abandonPresses() {
        for (Slot& s : m_slot) {
            s.held = false;
            s.holdCancelled = true;
            s.taps = 0;
            s.storeOwed = false;
        }
    }

    void restore(int p, bool hasArrangement, uint32_t mask, bool hasState, int drum) {
        if (!valid(p)) return;
        Slot s;
        s.held = m_slot[p].held;
        s.spent = true;
        s.holdCancelled = true;
        s.hasArrangement = hasArrangement && mask != 0;
        s.mask = s.hasArrangement ? mask : 0;
        s.hasState = hasState;
        s.drum = hasState ? -1 : drum;
        m_slot[p] = s;
    }

    void forgetActiveState() { m_activeState = -1; }

    void forgetLooper(int looper) {
        const uint32_t bit = 1u << looper;
        for (Slot& s : m_slot) {
            if (!s.hasArrangement || !(s.mask & bit)) continue;
            s.mask &= ~bit;
            if (s.mask == 0) dropArrangement(s);
        }
    }

    uint32_t slotsHolding(int looper) const {
        uint32_t slots = 0;
        for (int p = 0; p < kPresetButtonSlots; p++)
            if (m_slot[p].hasArrangement && (m_slot[p].mask >> looper & 1u)) slots |= 1u << p;
        return slots;
    }

    void restoreLooper(int looper, uint32_t slots) {
        for (int p = 0; p < kPresetButtonSlots; p++) {
            Slot& s = m_slot[p];
            if (!(slots >> p & 1u) || s.drum >= 0 || s.pendingDrum >= 0) continue;
            s.mask |= 1u << looper;
            s.hasArrangement = true;
            s.tapped = false;
        }
    }

    void adoptArrangements(const PresetButtons& from) {
        for (int p = 0; p < kPresetButtonSlots; p++) {
            const Slot& was = from.m_slot[p];
            Slot& s = m_slot[p];
            if (!was.hasArrangement || s.drum >= 0 || s.pendingDrum >= 0) continue;
            s.hasArrangement = true;
            s.mask = was.mask;
            s.tapped = false;
        }
    }

    void clearArrangements() {
        for (Slot& s : m_slot) {
            dropArrangement(s);
            s.tapped = false;
            s.taps = 0;
            s.storeOwed = false;
            s.spent = true;
            s.holdCancelled = true;
        }
    }

    const Slot& slot(int p) const { return m_slot[valid(p) ? p : 0]; }
    const Slot& clearedSlot(int p) const { return m_cleared[valid(p) ? p : 0]; }

    void putBack(int p, const Slot& before) {
        if (!valid(p)) return;
        Slot& s = m_slot[p];
        const bool held = s.held;
        s = before;
        s.held = held;
        s.spent = true;
        s.holdCancelled = true;
        s.taps = 0;
        s.storeOwed = false;
        s.pendingDrum = -1;
    }

    bool slotEmpty(int p) const {
        if (!valid(p)) return false;
        const Slot& s = m_slot[p];
        return !s.hasState && !s.hasArrangement && s.drum < 0 && s.pendingDrum < 0;
    }

    PresetLight light(int p) const {
        if (!valid(p)) return PresetLight::Off;
        const Slot& s = m_slot[p];
        if (s.hasState) return s.hasArrangement ? PresetLight::SamplerStateAndArrangement : PresetLight::SamplerState;
        if (s.hasArrangement || s.drum >= 0) return PresetLight::Stored;
        return s.tapped ? PresetLight::Tapped : PresetLight::Off;
    }
    bool hasArrangement(int p) const { return valid(p) && m_slot[p].hasArrangement; }
    bool hasState(int p) const { return valid(p) && m_slot[p].hasState; }
    uint32_t mask(int p) const { return valid(p) ? m_slot[p].mask : 0u; }
    int drum(int p) const { return valid(p) ? m_slot[p].drum : -1; }
    int pendingDrum(int p) const { return valid(p) ? m_slot[p].pendingDrum : -1; }
    int activeState() const { return m_activeState; }

private:
    static bool holdClears(const Slot& s) { return s.held && !s.spent && !s.switched && !s.holdCancelled; }

    static void countTap(Slot& s, unsigned now_ms, uint32_t playingMask, int heldDrum) {
        const bool withinWindow = s.taps > 0 && now_ms - s.lastTapMs <= kPresetDoubleTapMs;
        if (!withinWindow && s.taps == 2) {
            s.storeOwed = true;
            s.owedMask = s.maskBeforeTaps;
            s.owedDrum = s.drumHeldAtSecondTap;
        }
        if (withinWindow) {
            s.taps++;
            if (s.taps == 2) s.drumHeldAtSecondTap = heldDrum;
        } else {
            s.taps = 1;
            s.maskBeforeTaps = playingMask;
            s.drumHeldAtSecondTap = -1;
        }
        s.lastTapMs = now_ms;
    }

    DueStore commitStore(int p, uint32_t mask, int drum) {
        Slot& s = m_slot[p];
        DueStore due;
        due.before = s;
        if (s.drum >= 0) return DueStore{};
        if (drum >= 0) {
            if (s.hasState) return DueStore{};
            s.pendingDrum = drum;
            due.slot = p;
            due.kind = PresetStore::Drum;
            return due;
        }
        s.mask = mask;
        s.hasArrangement = true;
        s.tapped = false;
        due.slot = p;
        due.kind = PresetStore::Arrangement;
        due.mask = mask;
        return due;
    }

    static void dropArrangement(Slot& s) {
        s.hasArrangement = false;
        s.mask = 0;
    }

    static bool valid(int p) { return p >= 0 && p < kPresetButtonSlots; }

    Slot m_slot[kPresetButtonSlots];
    Slot m_cleared[kPresetButtonSlots];
    int m_activeState = -1;
};

}

#endif

#ifndef ALOOP_PRESET_BUTTONS_H
#define ALOOP_PRESET_BUTTONS_H

#include <climits>
#include <cstdint>

namespace aloop {

constexpr int kPresetButtonSlots = 10;
constexpr unsigned kPresetDoubleTapMs = 400;
constexpr unsigned kPresetClearHoldMs = 1000;

enum class PresetLight : uint8_t { Off, Tapped, Stored, SamplerState, SamplerStateAndArrangement };

enum class PresetLedColor : uint8_t { Off, Yellow, Red, Green, GreenBlink };

constexpr PresetLedColor presetLedColor(PresetLight light) {
    return light == PresetLight::Stored                     ? PresetLedColor::Red
         : light == PresetLight::Tapped                     ? PresetLedColor::Yellow
         : light == PresetLight::SamplerState               ? PresetLedColor::Green
         : light == PresetLight::SamplerStateAndArrangement ? PresetLedColor::GreenBlink
                                                            : PresetLedColor::Off;
}

enum class PresetPress : uint8_t { None, StoreState, SwitchState };
enum class PresetRelease : uint8_t { None, Apply, StoreDrum, PlayDrum };

class PresetButtons {
public:
    PresetPress press(int p, unsigned now_ms, bool sustainHeld = false, bool samplerHasSound = false) {
        if (!valid(p)) return PresetPress::None;
        Slot& s = m_slot[p];
        s.held = true;
        s.spent = sustainHeld;
        s.pressMs = now_ms;
        if (!sustainHeld) return s.hasState ? PresetPress::SwitchState : PresetPress::None;
        s.hasLastTap = false;
        if (!samplerHasSound) return PresetPress::None;
        s.hasState = true;
        s.tapped = false;
        s.drum = -1;
        s.pendingDrum = -1;
        return PresetPress::StoreState;
    }

    PresetRelease release(int p, uint32_t playingMask, int heldDrum = -1) {
        if (!valid(p)) return PresetRelease::None;
        Slot& s = m_slot[p];
        if (!s.held) return PresetRelease::None;
        s.held = false;
        if (s.spent) return PresetRelease::None;
        if (s.hasLastTap && s.pressMs - s.lastTapPressMs <= kPresetDoubleTapMs) {
            s.hasLastTap = false;
            if (heldDrum >= 0) {
                if (s.hasState) return PresetRelease::None;
                s.pendingDrum = heldDrum;
                return PresetRelease::StoreDrum;
            }
            s.mask = playingMask;
            s.hasArrangement = true;
            s.tapped = false;
            s.drum = -1;
            return PresetRelease::None;
        }
        s.hasLastTap = true;
        s.lastTapPressMs = s.pressMs;
        if (s.drum >= 0) return PresetRelease::PlayDrum;
        if (s.hasArrangement) return PresetRelease::Apply;
        s.tapped = !s.hasState;
        return PresetRelease::None;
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
            if (!s.held || s.spent) continue;
            if (now_ms - s.pressMs < kPresetClearHoldMs) continue;
            s = Slot{};
            s.held = true;
            s.spent = true;
            cleared |= 1u << p;
        }
        return cleared;
    }

    unsigned msUntilHoldClear(unsigned now_ms) const {
        unsigned soonest = UINT_MAX;
        for (const Slot& s : m_slot) {
            if (!s.held || s.spent) continue;
            const unsigned held = now_ms - s.pressMs;
            const unsigned left = held < kPresetClearHoldMs ? kPresetClearHoldMs - held : 0;
            if (left < soonest) soonest = left;
        }
        return soonest;
    }

    void restore(int p, bool hasArrangement, uint32_t mask, bool hasState, int drum) {
        if (!valid(p)) return;
        Slot s;
        s.held = m_slot[p].held;
        s.spent = true;
        s.hasArrangement = hasArrangement && mask != 0;
        s.mask = s.hasArrangement ? mask : 0;
        s.hasState = hasState;
        s.drum = hasState ? -1 : drum;
        m_slot[p] = s;
    }

    void forgetLooper(int looper) {
        const uint32_t bit = 1u << looper;
        for (Slot& s : m_slot) {
            if (!s.hasArrangement || !(s.mask & bit)) continue;
            s.mask &= ~bit;
            if (s.mask == 0) dropArrangement(s);
        }
    }

    void clearArrangements() {
        for (Slot& s : m_slot) {
            dropArrangement(s);
            s.tapped = false;
            s.hasLastTap = false;
            s.spent = true;
        }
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

private:
    struct Slot {
        uint32_t mask = 0;
        unsigned pressMs = 0;
        unsigned lastTapPressMs = 0;
        int drum = -1;
        int pendingDrum = -1;
        bool hasState = false;
        bool hasArrangement = false;
        bool tapped = false;
        bool held = false;
        bool spent = false;
        bool hasLastTap = false;
    };

    static void dropArrangement(Slot& s) {
        s.hasArrangement = false;
        s.mask = 0;
    }

    static bool valid(int p) { return p >= 0 && p < kPresetButtonSlots; }

    Slot m_slot[kPresetButtonSlots];
};

}

#endif

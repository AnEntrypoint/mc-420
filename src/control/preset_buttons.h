#ifndef ALOOP_PRESET_BUTTONS_H
#define ALOOP_PRESET_BUTTONS_H

#include <climits>
#include <cstdint>

namespace aloop {

constexpr int kPresetButtonSlots = 10;
constexpr unsigned kPresetDoubleTapMs = 400;
constexpr unsigned kPresetClearHoldMs = 1000;

enum class PresetLight : uint8_t { Off, Yellow, Green };

enum class PresetLedColor : uint8_t { Off, Yellow, Red };

constexpr PresetLedColor presetLedColor(PresetLight light) {
    return light == PresetLight::Green    ? PresetLedColor::Red
         : light == PresetLight::Yellow   ? PresetLedColor::Yellow
                                          : PresetLedColor::Off;
}

enum class PresetRelease : uint8_t { None, Apply, StoreDrum, PlayDrum };

class PresetButtons {
public:
    void press(int p, unsigned now_ms) {
        if (!valid(p)) return;
        Slot& s = m_slot[p];
        s.held = true;
        s.cleared = false;
        s.pressMs = now_ms;
    }

    PresetRelease release(int p, uint32_t playingMask, int heldDrum = -1) {
        if (!valid(p)) return PresetRelease::None;
        Slot& s = m_slot[p];
        if (!s.held) return PresetRelease::None;
        s.held = false;
        if (s.cleared) return PresetRelease::None;
        if (s.hasLastTap && s.pressMs - s.lastTapPressMs <= kPresetDoubleTapMs) {
            s.hasLastTap = false;
            if (heldDrum >= 0) {
                s.pendingDrum = heldDrum;
                return PresetRelease::StoreDrum;
            }
            s.mask = playingMask;
            s.drum = -1;
            s.light = PresetLight::Green;
            return PresetRelease::None;
        }
        s.hasLastTap = true;
        s.lastTapPressMs = s.pressMs;
        if (s.light == PresetLight::Off) {
            s.light = PresetLight::Yellow;
            return PresetRelease::None;
        }
        if (s.light == PresetLight::Green) return s.drum >= 0 ? PresetRelease::PlayDrum : PresetRelease::Apply;
        return PresetRelease::None;
    }

    void commitDrumStore(int p) {
        if (!valid(p) || m_slot[p].pendingDrum < 0) return;
        Slot& s = m_slot[p];
        s.drum = s.pendingDrum;
        s.pendingDrum = -1;
        s.mask = 0;
        s.light = PresetLight::Green;
    }

    void abandonDrumStore(int p) {
        if (valid(p)) m_slot[p].pendingDrum = -1;
    }

    uint32_t pollHold(unsigned now_ms) {
        uint32_t cleared = 0;
        for (int p = 0; p < kPresetButtonSlots; p++) {
            Slot& s = m_slot[p];
            if (!s.held || s.cleared) continue;
            if (now_ms - s.pressMs < kPresetClearHoldMs) continue;
            s.cleared = true;
            s.light = PresetLight::Off;
            s.mask = 0;
            s.drum = -1;
            s.pendingDrum = -1;
            s.hasLastTap = false;
            cleared |= 1u << p;
        }
        return cleared;
    }

    unsigned msUntilHoldClear(unsigned now_ms) const {
        unsigned soonest = UINT_MAX;
        for (const Slot& s : m_slot) {
            if (!s.held || s.cleared) continue;
            const unsigned held = now_ms - s.pressMs;
            const unsigned left = held < kPresetClearHoldMs ? kPresetClearHoldMs - held : 0;
            if (left < soonest) soonest = left;
        }
        return soonest;
    }

    void forgetLooper(int looper) {
        const uint32_t bit = 1u << looper;
        for (Slot& s : m_slot) {
            if (s.light != PresetLight::Green || !(s.mask & bit)) continue;
            s.mask &= ~bit;
            if (s.mask == 0) s.light = PresetLight::Off;
        }
    }

    void reset() {
        for (Slot& s : m_slot) s = Slot{};
    }

    PresetLight light(int p) const { return valid(p) ? m_slot[p].light : PresetLight::Off; }
    uint32_t mask(int p) const { return valid(p) ? m_slot[p].mask : 0u; }
    int drum(int p) const { return valid(p) ? m_slot[p].drum : -1; }
    int pendingDrum(int p) const { return valid(p) ? m_slot[p].pendingDrum : -1; }

private:
    struct Slot {
        PresetLight light = PresetLight::Off;
        uint32_t mask = 0;
        unsigned pressMs = 0;
        unsigned lastTapPressMs = 0;
        int drum = -1;
        int pendingDrum = -1;
        bool held = false;
        bool cleared = false;
        bool hasLastTap = false;
    };

    static bool valid(int p) { return p >= 0 && p < kPresetButtonSlots; }

    Slot m_slot[kPresetButtonSlots];
};

}

#endif

#ifndef ALOOP_PRESET_BUTTONS_H
#define ALOOP_PRESET_BUTTONS_H

#include <cstdint>

namespace aloop {

constexpr int kPresetButtonSlots = 10;
constexpr unsigned kPresetDoubleTapMs = 400;
constexpr unsigned kPresetClearHoldMs = 1000;

enum class PresetLight : uint8_t { Off, Yellow, Green };

enum class PresetRelease : uint8_t { None, Apply };

class PresetButtons {
public:
    void press(int p, unsigned now_ms) {
        if (!valid(p)) return;
        Slot& s = m_slot[p];
        s.held = true;
        s.cleared = false;
        s.pressMs = now_ms;
    }

    PresetRelease release(int p, uint32_t playingMask) {
        if (!valid(p)) return PresetRelease::None;
        Slot& s = m_slot[p];
        if (!s.held) return PresetRelease::None;
        s.held = false;
        if (s.cleared) return PresetRelease::None;
        if (s.hasLastTap && s.pressMs - s.lastTapPressMs <= kPresetDoubleTapMs) {
            s.hasLastTap = false;
            s.mask = playingMask;
            s.light = PresetLight::Green;
            return PresetRelease::None;
        }
        s.hasLastTap = true;
        s.lastTapPressMs = s.pressMs;
        if (s.light == PresetLight::Off) {
            s.light = PresetLight::Yellow;
            return PresetRelease::None;
        }
        if (s.light == PresetLight::Green) return PresetRelease::Apply;
        return PresetRelease::None;
    }

    void pollHold(unsigned now_ms) {
        for (Slot& s : m_slot) {
            if (!s.held || s.cleared) continue;
            if (now_ms - s.pressMs < kPresetClearHoldMs) continue;
            s.cleared = true;
            s.light = PresetLight::Off;
            s.mask = 0;
            s.hasLastTap = false;
        }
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

private:
    struct Slot {
        PresetLight light = PresetLight::Off;
        uint32_t mask = 0;
        unsigned pressMs = 0;
        unsigned lastTapPressMs = 0;
        bool held = false;
        bool cleared = false;
        bool hasLastTap = false;
    };

    static bool valid(int p) { return p >= 0 && p < kPresetButtonSlots; }

    Slot m_slot[kPresetButtonSlots];
};

}

#endif

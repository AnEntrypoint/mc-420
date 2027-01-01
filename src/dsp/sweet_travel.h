#pragma once

#include <algorithm>
#include <cstdint>

namespace aloop {

struct SweetRange {
    float low = 0.0f;
    float high = 1.0f;
    constexpr bool all() const { return low <= 0.0f && high >= 1.0f; }
};

constexpr float kTravelOutsideTheSweetRange = 0.15f;

struct SweetTravel {
    float from, to, low, high;

    constexpr explicit SweetTravel(SweetRange r)
        : from(r.low > 0.0f ? kTravelOutsideTheSweetRange : 0.0f), to(r.high < 1.0f ? 1.0f - kTravelOutsideTheSweetRange : 1.0f), low(std::max(0.0f, r.low)), high(std::min(1.0f, r.high)) {}

    constexpr float valueAt(float knob) const {
        const float k = std::clamp(knob, 0.0f, 1.0f);
        if (k < from) return low * k / from;
        if (k > to) return high + (1.0f - high) * (k - to) / (1.0f - to);
        return low + (high - low) * (k - from) / (to - from);
    }
    constexpr float knobAt(float value) const {
        const float v = std::clamp(value, 0.0f, 1.0f);
        if (v < low) return from * v / low;
        if (v > high) return to + (1.0f - to) * (v - high) / (1.0f - high);
        return from + (to - from) * (v - low) / (high - low);
    }
};

}

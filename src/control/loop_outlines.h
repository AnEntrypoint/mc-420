#ifndef ALOOP_LOOP_OUTLINES_H
#define ALOOP_LOOP_OUTLINES_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace aloop {

constexpr int kOutlineParts = 32;
constexpr int kOutlineGroups = 4;
constexpr float kOutlineStepDb = 5.0f;
constexpr int kOutlineLoudest = 7;

inline uint8_t outlineStep(float levelDb, float volume) {
    const float beforeTheVolume = levelDb - 20.0f * std::log10(volume);
    return (uint8_t)std::clamp((int)std::lround(beforeTheVolume / kOutlineStepDb) + kOutlineLoudest, 0, kOutlineLoudest);
}

struct LoopOutline {
    int groups = 1;
    uint8_t known = 0;
    std::array<uint16_t, kOutlineGroups> versions{};
    std::array<uint8_t, kOutlineGroups * kOutlineParts> parts{};
    bool knows(int group) const { return known >> group & 1u; }
    void isNow(int group) {
        known |= (uint8_t)(1u << group);
        versions[(size_t)group] = (uint16_t)(versions[(size_t)group] % 0xFFFF + 1);
    }
};

template <int Loops>
class LoopOutlines {
public:
    static constexpr float kQuietestVolume = 0.05f;
    static constexpr double kBeatsOfAGroup = 8.0;

    const LoopOutline& of(int loop) const { return follow_[(size_t)loop].outline; }

    void forget(int loop) {
        Follow& f = follow_[(size_t)loop];
        f.outline.known = 0;
        f.lengthBeats = 0.0;
        f.stopsHearing();
    }
    void pauses(int loop) { follow_[(size_t)loop].stopsHearing(); }

    void hears(int loop, double lengthBeats, double positionBeats, float levelDb, float volume) {
        Follow& f = follow_[(size_t)loop];
        if (lengthBeats <= 0.0 || volume < kQuietestVolume) return f.stopsHearing();
        if (!f.outline.known && f.lengthBeats != lengthBeats) f.outline.groups = lengthBeats <= kBeatsOfAGroup ? 1 : lengthBeats <= 2 * kBeatsOfAGroup ? 2 : kOutlineGroups;
        if (f.lengthBeats != lengthBeats) f.stopsHearing();
        f.lengthBeats = lengthBeats;
        const int parts = f.outline.groups * kOutlineParts;
        const int at = std::clamp((int)(positionBeats / lengthBeats * parts), 0, parts - 1);
        const int group = at / kOutlineParts, part = at % kOutlineParts;
        if (group != f.group || part < f.lastPart) {
            const bool wasWhole = f.group >= 0 && f.sinceItsStart && f.lastPart >= kOutlineParts - 1 - kPartsAPollMaySkip;
            if (wasWhole) f.hasHeard();
            f.sinceItsStart = part <= kPartsAPollMaySkip;
            f.group = group;
            f.heard.fill(0);
            f.touched = 0;
        }
        f.lastPart = part;
        f.heard[(size_t)part] = std::max(f.heard[(size_t)part], outlineStep(levelDb, volume));
        f.touched |= 1u << part;
    }

private:
    static constexpr int kPartsAPollMaySkip = 7;
    static constexpr int kSameLoopWithinSteps = 48;

    struct Follow {
        LoopOutline outline;
        double lengthBeats = 0.0;
        std::array<uint8_t, kOutlineParts> heard{};
        uint32_t touched = 0;
        int group = -1;
        int lastPart = -1;
        bool sinceItsStart = false;

        void stopsHearing() {
            group = lastPart = -1;
            sinceItsStart = false;
            touched = 0;
        }

        void hasHeard() {
            fillGaps();
            const auto told = outline.parts.begin() + group * kOutlineParts;
            int apart = 0;
            for (int n = 0; n < kOutlineParts; n++) apart += std::abs(told[n] - heard[(size_t)n]);
            if (outline.knows(group) && apart < kSameLoopWithinSteps) return;
            std::copy(heard.begin(), heard.end(), told);
            outline.isNow(group);
        }

        void fillGaps() {
            uint8_t last = 0;
            for (int n = kOutlineParts - 1; n >= 0; n--) if (touched >> n & 1u) last = heard[(size_t)n];
            for (int n = 0; n < kOutlineParts; n++) {
                if (touched >> n & 1u) last = heard[(size_t)n];
                else heard[(size_t)n] = last;
            }
        }
    };

    std::array<Follow, Loops> follow_{};
};

}

#endif

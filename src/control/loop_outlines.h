#ifndef ALOOP_LOOP_OUTLINES_H
#define ALOOP_LOOP_OUTLINES_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace aloop {

constexpr int kOutlineParts = 32;

struct LoopOutline {
    bool whole = false;
    std::array<uint8_t, kOutlineParts> parts{};
};

template <int Loops>
class LoopOutlines {
public:
    static constexpr double kRoundsUntilGapsAreFilled = 4.0;

    const LoopOutline& of(int loop) const { return follow_[(size_t)loop].outline; }

    void forget(int loop) { follow_[(size_t)loop] = Follow{}; }

    void hears(int loop, double lengthBeats, double positionBeats, uint8_t loudness) {
        Follow& f = follow_[(size_t)loop];
        if (f.lengthBeats != lengthBeats) {
            f = Follow{};
            f.lengthBeats = lengthBeats;
        }
        if (f.outline.whole || lengthBeats <= 0.0) return;
        const double part = std::clamp(positionBeats / lengthBeats * kOutlineParts, 0.0, kOutlineParts - 0.001);
        if (f.lastPart >= 0.0) {
            const double moved = part >= f.lastPart ? part - f.lastPart : part + kOutlineParts - f.lastPart;
            f.heardRounds += moved / kOutlineParts;
        }
        f.lastPart = part;
        const auto here = (size_t)part;
        f.outline.parts[here] = std::max(f.outline.parts[here], loudness);
        f.known |= 1u << here;
        if (f.heardRounds < 1.0 || (~f.known != 0 && f.heardRounds < kRoundsUntilGapsAreFilled)) return;
        fillGaps(f);
        f.outline.whole = true;
    }

private:
    struct Follow {
        LoopOutline outline;
        double lengthBeats = 0.0;
        double lastPart = -1.0;
        double heardRounds = 0.0;
        uint32_t known = 0;
    };

    static void fillGaps(Follow& f) {
        uint8_t last = 0;
        for (int turn = 0; turn < 2 * kOutlineParts; turn++) {
            const int part = turn % kOutlineParts;
            if (f.known >> part & 1u) last = f.outline.parts[(size_t)part];
            else f.outline.parts[(size_t)part] = last;
        }
    }

    std::array<Follow, Loops> follow_{};
};

}

#endif

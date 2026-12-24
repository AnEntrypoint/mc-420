#pragma once
#include "../sample_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

struct StrokeLevel {
    int strength = 0;
    float db = 0.0f;
};

struct Strokes {
    static constexpr int kStrengths = 3;
    static constexpr int kHits = 3;
    static constexpr int kHitsOfTwoKinds = 4;
    static constexpr int kMostRecordings = kStrengths * kHitsOfTwoKinds;
    static constexpr int kBorderSpread = 6;
    static constexpr int kMostLevels = 12;
    static constexpr int kHighest = 127;

    ClipTrack track;
    int from[kMostRecordings] = {};
    int len[kMostRecordings] = {};
    int hits = kHits;
    int strength[kStrengths] = {};
    StrokeLevel level[kMostLevels];
    int levels = 0;
    float gain[kStrengths][kHighest + 1] = {};

    bool twoKinds() const { return hits == kHitsOfTwoKinds; }
    int recordings() const { return kStrengths * hits; }
    int theClipItself() const { return (kStrengths - 1) * hits; }

    int recordedFrames() const
    {
        int end = 0;
        for (int r = 0; r < recordings(); r++) end = std::max(end, from[r] + len[r]);
        return end;
    }

    float levelAt(int asked) const
    {
        int above = 1;
        while (above < levels - 1 && level[above].strength < asked) above++;
        const StrokeLevel &a = level[above - 1], &b = level[above];
        return a.db + (b.db - a.db) * (float)(asked - a.strength) / (float)(b.strength - a.strength);
    }

    bool settle()
    {
        if (levels < 2 || strength[0] < 1) return false;
        for (int i = 1; i < levels; i++) if (level[i].strength <= level[i - 1].strength) return false;
        for (int s = 0; s < kStrengths; s++) {
            if (s > 0 && strength[s] <= strength[s - 1]) return false;
            const float recorded = levelAt(strength[s]);
            for (int v = 0; v <= kHighest; v++) gain[s][v] = std::pow(10.0f, (levelAt(v) - recorded) / 20.0f);
        }
        for (int r = 0; r < recordings(); r++) if (r != theClipItself() && len[r] < 1) return false;
        return true;
    }

    int layerFor(int aimed) const
    {
        int s = 0;
        while (s < kStrengths - 1 && 2 * aimed >= strength[s] + strength[s + 1]) s++;
        return s;
    }
};

class StrokeTurns {
public:
    int layer(const Strokes &strokes, int velocity)
    {
        return strokes.layerFor(velocity + (int)(next() % (2u * Strokes::kBorderSpread + 1u)) - Strokes::kBorderSpread);
    }

    int hit(int key, bool twoKinds)
    {
        const uint32_t steps = twoKinds ? 1u + 2u * (next() & 1u) : 1u + next() % (Strokes::kHits - 1u);
        const uint32_t hits = twoKinds ? Strokes::kHitsOfTwoKinds : Strokes::kHits;
        m_next[key] = (uint8_t)((m_next[key] + steps) % hits);
        return (int)((m_next[key] + hits - 1u) % hits);
    }

private:
    static constexpr int kKeys = 25;

    uint32_t next()
    {
        m_chance ^= m_chance << 13;
        m_chance ^= m_chance >> 17;
        m_chance ^= m_chance << 5;
        return m_chance >> 8;
    }

    uint32_t m_chance = 0x9E3779B9u;
    uint8_t m_next[kKeys] = {};
};

}

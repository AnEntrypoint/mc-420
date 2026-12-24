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
    static constexpr int kFewestStrengths = 3;
    static constexpr int kMostStrengths = 8;
    static constexpr int kFewestHits = 2;
    static constexpr int kHitsOfTwoKinds = 4;
    static constexpr int kMostRecordings = 24;
    static constexpr int kBorderSpread = 6;
    static constexpr int kMostLevels = 12;
    static constexpr int kHighest = 127;

    ClipTrack track;
    int from[kMostRecordings] = {};
    int len[kMostRecordings] = {};
    int strengths = 0;
    int hits = 0;
    int borderSpread = kBorderSpread;
    int strength[kMostStrengths] = {};
    StrokeLevel level[kMostLevels];
    int levels = 0;
    float gain[kMostStrengths][kHighest + 1] = {};

    bool twoKinds() const { return hits == kHitsOfTwoKinds; }
    int recordings() const { return strengths * hits; }
    int theClipItself() const { return (strengths - 1) * hits; }

    bool shapeFits() const
    {
        return strengths >= kFewestStrengths && strengths <= kMostStrengths && hits >= kFewestHits && hits <= kHitsOfTwoKinds && recordings() <= kMostRecordings;
    }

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
        if (!shapeFits() || levels < 2 || strength[0] < 1) return false;
        for (int i = 1; i < levels; i++) if (level[i].strength <= level[i - 1].strength) return false;
        borderSpread = kBorderSpread;
        for (int s = 0; s < strengths; s++) {
            if (s > 0 && strength[s] <= strength[s - 1]) return false;
            if (s > 0) borderSpread = std::min(borderSpread, (strength[s] - strength[s - 1] - 1) / 2);
            const float recorded = levelAt(strength[s]);
            for (int v = 0; v <= kHighest; v++) gain[s][v] = std::pow(10.0f, (levelAt(v) - recorded) / 20.0f);
        }
        for (int r = 0; r < recordings(); r++) if (r != theClipItself() && len[r] < 1) return false;
        return true;
    }

    int layerFor(int aimed) const
    {
        int s = 0;
        while (s < strengths - 1 && 2 * aimed >= strength[s] + strength[s + 1]) s++;
        return s;
    }
};

class StrokeTurns {
public:
    int layer(const Strokes &strokes, int velocity)
    {
        return strokes.layerFor(velocity + (int)(next() % (2u * (uint32_t)strokes.borderSpread + 1u)) - strokes.borderSpread);
    }

    int hit(int key, const Strokes &strokes)
    {
        const uint32_t hits = (uint32_t)strokes.hits;
        const uint32_t steps = strokes.twoKinds() ? 1u + 2u * (next() & 1u) : 1u + next() % (hits - 1u);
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

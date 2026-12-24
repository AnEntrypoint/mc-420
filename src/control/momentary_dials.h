#ifndef ALOOP_MOMENTARY_DIALS_H
#define ALOOP_MOMENTARY_DIALS_H

#include "hold_table.h"
#include "loop_strip.h"
#include "midi.h"
#include "volume_effects.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstring>

namespace aloop {

class MomentaryDials {
public:
    static constexpr unsigned kGlideMs = 120;
    static constexpr unsigned kGlideStepMs = 5;

    void press(Hold held) {
        forget(held);
        m_order[(size_t)m_count++] = held;
        m_lastTurned = -1;
    }

    void letGo(Hold held, unsigned nowMs) {
        if (!forget(held)) return;
        m_lastTurned = -1;
        for (Away& a : m_away[(size_t)held]) if (a.is && !a.leaves) a = { true, true, a.place, a.place, nowMs };
    }

    const HoldRow* newest() const { return m_count > 0 ? &holdRow(m_order[(size_t)m_count - 1]) : nullptr; }
    int lastTurned() const { return m_lastTurned; }

    static bool there(const HoldRow& row, int dial, const ParamStore& ps) {
        const HoldDialRow& d = row.dials[dial];
        if (row.held == Hold::Automation) return volumeEffects().areHeard();
        if (row.held == Hold::Loop) return loopStrip().isHeard((LoopValue)dial);
        if (row.held == Hold::Metronome) return dial == 0;
        return d.picture != Picture::Dark && ps.getSlot(d.first.parameter) >= 0;
    }

    template <typename Turned>
    bool turn(int dial, const Turned& turned, ParamStore& ps) {
        const HoldRow* const row = newest();
        if (!row || dial < 0 || dial >= kDialsOfAHold || !there(*row, dial, ps)) return false;
        const float place = std::clamp((float)turned(placeOf(*row, dial, ps)), 0.0f, 1.0f);
        takeOver(*row, dial, ps);
        awayOf(*row, dial) = { true, false, place, place, 0 };
        m_lastTurned = dial;
        lay(*row, dial, place, ps);
        return true;
    }

    float placeOf(const HoldRow& row, int dial, const ParamStore& ps) const {
        if (!there(row, dial, ps)) return 0.0f;
        const Away& a = m_away[(size_t)row.held][(size_t)dial];
        if (a.is) return a.place;
        for (const HoldRow& other : kHoldTable)
            for (int d = 0; d < kDialsOfAHold; d++)
                if (m_away[(size_t)other.held][(size_t)d].is && other.dials[d].travel == row.dials[dial].travel && reaches(other.dials[d], row.dials[dial].first.parameter)) return m_away[(size_t)other.held][(size_t)d].place;
        return restOf(row, dial, ps);
    }

    static float restOf(const HoldRow& row, int dial, const ParamStore& ps) {
        const HoldDialRow& d = row.dials[dial];
        if (!d.first.parameter || !there(row, dial, ps)) return 0.0f;
        if (d.travel == Travel::BothWaysFromTheMiddle) return 0.5f;
        return std::clamp((keptOf(d.first, ps) - d.first.back) / (d.first.forward - d.first.back), 0.0f, 1.0f);
    }

    void follow(unsigned nowMs, ParamStore& ps) {
        for (const HoldRow& row : kHoldTable)
            for (int dial = 0; dial < kDialsOfAHold; dial++) {
                Away& a = awayOf(row, dial);
                if (!a.is || !a.leaves) continue;
                const float gone = std::min(1.0f, (float)(nowMs - a.leftAtMs) / (float)kGlideMs);
                if (gone >= 1.0f) {
                    a = {};
                    for (const Reach& reach : { row.dials[dial].first, row.dials[dial].second }) if (reach.parameter) ps.liftOff(ps.getSlot(reach.parameter));
                    continue;
                }
                a.place = a.from + (restOf(row, dial, ps) - a.from) * gone;
                lay(row, dial, a.place, ps);
            }
    }

    unsigned msUntilNextStep() const {
        for (const auto& row : m_away) for (const Away& a : row) if (a.leaves) return kGlideStepMs;
        return UINT_MAX;
    }

    bool isAway(Hold held) const {
        const auto& row = m_away[(size_t)held];
        return std::any_of(row.begin(), row.end(), [](const Away& a) { return a.is; });
    }

private:
    struct Away {
        bool is = false;
        bool leaves = false;
        float place = 0.0f;
        float from = 0.0f;
        unsigned leftAtMs = 0;
    };

    bool forget(Hold held) {
        const auto end = m_order.begin() + m_count;
        const auto kept = std::remove(m_order.begin(), end, held);
        const bool was = kept != end;
        m_count = (int)(kept - m_order.begin());
        return was;
    }

    static bool reaches(const HoldDialRow& d, const char* parameter) {
        for (const char* own : { d.first.parameter, d.second.parameter }) if (own && parameter && std::strcmp(own, parameter) == 0) return true;
        return false;
    }

    void takeOver(const HoldRow& row, int dial, ParamStore& ps) {
        const HoldDialRow& wanted = row.dials[dial];
        for (const HoldRow& other : kHoldTable) {
            if (other.held == row.held) continue;
            for (int d = 0; d < kDialsOfAHold; d++) {
                Away& a = awayOf(other, d);
                if (!a.is || !(reaches(other.dials[d], wanted.first.parameter) || reaches(other.dials[d], wanted.second.parameter))) continue;
                a = {};
                for (const char* own : { other.dials[d].first.parameter, other.dials[d].second.parameter }) if (own && !reaches(wanted, own)) ps.liftOff(ps.getSlot(own));
            }
        }
    }

    Away& awayOf(const HoldRow& row, int dial) { return m_away[(size_t)row.held][(size_t)dial]; }
    static float keptOf(const Reach& reach, const ParamStore& ps) { return ps.getBySlot(ps.getSlot(reach.parameter)); }

    static void lay(const HoldRow& row, int dial, float place, ParamStore& ps) {
        const HoldDialRow& d = row.dials[dial];
        const float moved = place - restOf(row, dial, ps);
        const auto put = [&](const Reach& reach, float v) {
            const float heard = std::clamp(v, std::min(reach.back, reach.forward), std::max(reach.back, reach.forward));
            ps.layOver(ps.getSlot(reach.parameter), d.travel == Travel::WholeSteps ? std::round(heard) : heard);
        };
        if (d.travel == Travel::BothWaysFromTheMiddle) {
            const float closes = keptOf(d.first, ps), opens = keptOf(d.second, ps);
            put(d.first, closes + (d.first.back - closes) * std::max(0.0f, -2.0f * moved));
            put(d.second, opens + (d.second.forward - opens) * std::max(0.0f, 2.0f * moved));
            return;
        }
        for (const Reach& reach : { d.first, d.second }) if (reach.parameter) put(reach, keptOf(reach, ps) + moved * (reach.forward - reach.back));
    }

    std::array<Hold, kHolds> m_order{};
    int m_count = 0;
    int m_lastTurned = -1;
    std::array<std::array<Away, kDialsOfAHold>, kHolds> m_away{};
};

}

#endif

#ifndef ALOOP_REPEAT_TURNS_H
#define ALOOP_REPEAT_TURNS_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

struct RepeatDials {
    float climb = 0.0f;
    float decay = 0.0f;
    float chance = 0.0f;
    bool resting() const { return climb <= 0.0f && decay <= 0.0f && chance <= 0.0f; }
};

class RepeatTurns {
public:
    void set(const RepeatDials& dials) { m_dials = dials; }
    bool plain() const { return m_speed == 1.0f && m_gain == 1.0f; }

    void capture() {
        m_semitones = m_decibels = 0.0f;
        m_speed = m_gain = 1.0f;
    }

    [[gnu::noinline, gnu::cold]] bool beginRepeat() {
        const bool wasPlain = plain();
        if (m_dials.resting()) {
            capture();
            return !wasPlain;
        }
        m_semitones = std::min(kHighestClimb, m_semitones + kSemitonesARepeat * m_dials.climb);
        m_decibels = std::min(kSilence, m_decibels + kDecibelsARepeat * m_dials.decay * m_dials.decay);
        m_draw = m_draw * 1664525u + 1013904223u;
        const bool missing = (float)(m_draw >> 16) < 65536.0f * kMostMissing * m_dials.chance;
        m_speed = m_dials.climb > 0.0f ? std::exp2(m_semitones / 12.0f) : 1.0f;
        m_gain = missing || m_decibels >= kSilence ? 0.0f : std::pow(10.0f, -m_decibels / 20.0f);
        return !(wasPlain && plain());
    }

    int turnAt(int at, int length) const { return (int)((float)at * m_speed) / length; }

    float read(const float* taken, int at, int length) const {
        const float place = (float)at * m_speed;
        const int whole = (int)place, here = whole % length, next = here + 1 < length ? here + 1 : here;
        return m_gain * (taken[here] + (place - (float)whole) * (taken[next] - taken[here]));
    }

private:
    static constexpr float kSemitonesARepeat = 2.0f, kHighestClimb = 24.0f;
    static constexpr float kDecibelsARepeat = 6.0f, kSilence = 60.0f;
    static constexpr float kMostMissing = 0.75f;

    RepeatDials m_dials;
    float m_semitones = 0.0f;
    float m_decibels = 0.0f;
    float m_speed = 1.0f;
    float m_gain = 1.0f;
    uint32_t m_draw = 0x2A6D365Bu;
};

}

#endif

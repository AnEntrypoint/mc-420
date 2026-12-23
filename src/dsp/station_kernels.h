#ifndef ALOOP_STATION_KERNELS_H
#define ALOOP_STATION_KERNELS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx_kernels.h"

namespace aloop {

constexpr int kStationSpan = 64;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

class StationNoise {
public:
    float bipolar() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 17;
        m_state ^= m_state << 5;
        return (float)(int32_t)m_state * (1.0f / 2147483648.0f);
    }
    float unipolar() { return 0.5f + 0.5f * bipolar(); }

private:
    uint32_t m_state = 2463534242u;
};

class OneKnobFilter {
public:
    static constexpr float kOpen = 0.5f;
    static constexpr float kOpenHalfWidth = 0.02f;

    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        m_pole = blockRampPole(sampleRate, blockSize, kSmoothingSeconds);
    }

    bool open() const { return m_mix.silent(); }

    void process(float dial, float resonance, float* x, int n) {
        m_dial.follow(clamp01(dial), m_pole);
        m_resonance.follow(clamp01(resonance), m_pole);
        const float away = m_dial.to() - kOpen;
        const float distance = std::fabs(away) - kOpenHalfWidth;
        m_mix.follow(clamp01(distance / kFullyInWithin), 0.0f);
        if (m_mix.silent()) {
            m_running = false;
            return;
        }
        const bool high = away > 0.0f;
        const Coefficients target = coefficientsAt(high, clamp01(distance / (0.5f - kOpenHalfWidth)), m_resonance.to());
        if (!m_running || high != m_high) {
            m_first = m_second = Section{};
            m_now = target;
            m_running = true;
            m_high = high;
        }
        const float per = 1.0f / (float)n;
        const Coefficients step = target.minus(m_now).times(per);
        Coefficients c = m_now;
        float mix = m_mix.from();
        const float mixStep = m_mix.stepPer(n);
        Section a = m_first, b = m_second;
        for (int i = 0; i < n; i++) {
            const float dry = x[i];
            const float once = a.run(dry * c.level, c.g, c.wideDamping, c.wideScale, high);
            const float twice = b.run(once, c.g, c.narrowDamping, c.narrowScale, high);
            x[i] = dry + mix * (twice - dry);
            mix += mixStep;
            c = c.plus(step);
        }
        m_first = a.flushed();
        m_second = b.flushed();
        m_now = target;
    }

private:
    static constexpr float kSmoothingSeconds = 0.008f;
    static constexpr float kFullyInWithin = 0.03f;
    static constexpr float kPi = 3.14159265358979323846f;
    static constexpr float kLowestLowPassHz = 70.0f;
    static constexpr float kHighestLowPassHz = 17000.0f;
    static constexpr float kLowestHighPassHz = 25.0f;
    static constexpr float kHighestHighPassHz = 7000.0f;
    static constexpr float kGentleDamping = 1.0f;
    static constexpr float kSharpestDamping = 0.22f;
    static constexpr float kLevelGivenToResonance = 0.42f;
    static constexpr float kLiftForThinSound = 0.9f;

    struct Coefficients {
        float g = 0.0f, wideDamping = 0.0f, wideScale = 0.0f, narrowDamping = 0.0f, narrowScale = 0.0f, level = 1.0f;
        Coefficients minus(const Coefficients& o) const {
            return { g - o.g, wideDamping - o.wideDamping, wideScale - o.wideScale, narrowDamping - o.narrowDamping, narrowScale - o.narrowScale, level - o.level };
        }
        Coefficients plus(const Coefficients& o) const {
            return { g + o.g, wideDamping + o.wideDamping, wideScale + o.wideScale, narrowDamping + o.narrowDamping, narrowScale + o.narrowScale, level + o.level };
        }
        Coefficients times(float k) const { return { g * k, wideDamping * k, wideScale * k, narrowDamping * k, narrowScale * k, level * k }; }
    };

    struct Section {
        float s1 = 0.0f, s2 = 0.0f;
        float run(float in, float g, float damping, float scale, bool high) {
            const float hp = (in - (g + damping) * s1 - s2) * scale;
            const float bp = g * hp + s1;
            const float lp = g * bp + s2;
            s1 = g * hp + bp;
            s2 = g * bp + lp;
            return high ? hp : lp;
        }
        Section flushed() const { return { std::fabs(s1) < 1.0e-15f ? 0.0f : s1, std::fabs(s2) < 1.0e-15f ? 0.0f : s2 }; }
    };

    Coefficients coefficientsAt(bool high, float travel, float resonance) const {
        const float hz = high ? kLowestHighPassHz * std::pow(kHighestHighPassHz / kLowestHighPassHz, travel)
                              : kHighestLowPassHz * std::pow(kLowestLowPassHz / kHighestLowPassHz, travel);
        Coefficients c;
        c.g = std::tan(kPi * hz / m_sampleRate);
        c.wideDamping = kWideDamping;
        c.narrowDamping = kGentleDamping + (kSharpestDamping - kGentleDamping) * resonance;
        c.wideScale = 1.0f / (1.0f + c.g * (c.g + c.wideDamping));
        c.narrowScale = 1.0f / (1.0f + c.g * (c.g + c.narrowDamping));
        c.level = (1.0f - kLevelGivenToResonance * resonance) * (high ? 1.0f + kLiftForThinSound * travel : 1.0f);
        return c;
    }
    static constexpr float kWideDamping = 1.6f;

    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    BlockRamp m_dial;
    BlockRamp m_resonance;
    BlockRamp m_mix;
    Coefficients m_now;
    Section m_first;
    Section m_second;
    bool m_running = false;
    bool m_high = false;
};

struct StationControl {
    const char* name;
    float base;
};

template <int Count>
class StationCells {
public:
    explicit StationCells(const StationControl (&controls)[Count]) : m_controls(controls) {
        for (int k = 0; k < Count; k++) m_value[k] = controls[k].base;
    }
    float* cell(const char* name) {
        for (int k = 0; k < Count; k++)
            if (!std::strcmp(m_controls[k].name, name)) return &m_value[k];
        return nullptr;
    }
    float operator[](int k) const { return m_value[k]; }

private:
    const StationControl (&m_controls)[Count];
    float m_value[Count];
};

}

#endif

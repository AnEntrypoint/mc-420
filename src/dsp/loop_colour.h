#ifndef ALOOP_LOOP_COLOUR_H
#define ALOOP_LOOP_COLOUR_H

#include "four_lanes.h"
#include "mix_punch.h"
#include "station_kernels.h"

#include <algorithm>
#include <cmath>

namespace aloop {

class LoopFilter {
public:
    bool resting() const { return m_mix == 0.0f && m_dial == WholeMixFilter::kOpen; }

    void process(float dial, float* x, int n) {
        const float aim = WholeMixFilter::open(dial) ? WholeMixFilter::kOpen : clamp01(dial);
        const float moved = aim + (m_dial - aim) * std::exp(-(float)n * kDialPerFrame);
        m_dial = std::fabs(moved - aim) < 1.0e-4f ? aim : moved;
        const float away = m_dial - WholeMixFilter::kOpen, distance = std::fabs(away) - WholeMixFilter::kOpenHalfWidth;
        const bool high = away > 0.0f, leaving = distance <= 0.0f || (m_mix > 0.0f && high != m_high);
        const float most = kMixPerFrame * (float)n, wanted = leaving ? 0.0f : clamp01(distance / kWholeWithin);
        const float mixTo = std::clamp(wanted, m_mix - most, m_mix + most);
        if (m_mix == 0.0f && mixTo == 0.0f) return;
        Weights to = m_weights;
        if (!leaving && (m_dial != m_dialOfWeights || high != m_high || m_mix == 0.0f)) {
            to = weightsAt(WholeMixFilter::cutoffOf(high, clamp01(distance / (0.5f - WholeMixFilter::kOpenHalfWidth))));
            m_dialOfWeights = m_dial;
            if (m_mix == 0.0f) {
                m_state[0] = m_state[1] = {};
                m_weights = to;
                m_high = high;
            }
        }
        const float per = 1.0f / (float)n;
        const Weights step{ (to.a1 - m_weights.a1) * per, (to.a2 - m_weights.a2) * per, (to.a3 - m_weights.a3) * per };
        run(x, n, step, (mixTo - m_mix) * per);
        m_weights = to;
        m_mix = mixTo;
    }

private:
    static constexpr float kDialPerFrame = 1.0f / 384.0f;
    static constexpr float kMixPerFrame = 0.2f / 64.0f;
    static constexpr float kWholeWithin = 0.03f;
    static constexpr float kDamping = 1.0f;
    static_assert(kDamping == 1.0f);
    static constexpr float kRate = 48000.0f;

    struct Weights { float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f; };
    struct State { float first = 0.0f, second = 0.0f; };

    static Weights weightsAt(float hz) {
        const float g = FourPole::gainAt(hz, kRate), a1 = 1.0f / (1.0f + g * (g + kDamping));
        return { a1, g * a1, g * g * a1 };
    }

    void run(float* x, int n, const Weights& step, float mixStep) {
        const bool stands = step.a1 == 0.0f && step.a2 == 0.0f && step.a3 == 0.0f && mixStep == 0.0f && m_mix == 1.0f;
        if (stands) m_high ? play<true, false>(x, n, step, mixStep) : play<false, false>(x, n, step, mixStep);
        else m_high ? play<true, true>(x, n, step, mixStep) : play<false, true>(x, n, step, mixStep);
    }

    template <bool High, bool Moves>
    [[gnu::noinline]] void play(float* x, int n, const Weights& step, float mixStep) {
        Weights w = m_weights;
        State one = m_state[0], two = m_state[1];
        float mix = m_mix;
        for (int i = 0; i < n; i++) {
            if (Moves) {
                w.a1 += step.a1;
                w.a2 += step.a2;
                w.a3 += step.a3;
                mix += mixStep;
            }
            const float y = section<High>(section<High>(x[i], w, one), w, two);
            x[i] = Moves ? x[i] + mix * (y - x[i]) : y;
        }
        m_state[0] = one;
        m_state[1] = two;
    }

    template <bool High>
    static float section(float x, const Weights& w, State& s) {
        const float rest = x - s.second;
        const float band = w.a1 * s.first + w.a2 * rest, rise = w.a2 * s.first + w.a3 * rest;
        const float low = s.second + rise;
        s.first = band + band - s.first;
        s.second = low + rise;
        return High ? x - band - low : low;
    }

    float m_dial = WholeMixFilter::kOpen;
    float m_dialOfWeights = -1.0f;
    float m_mix = 0.0f;
    bool m_high = false;
    Weights m_weights;
    State m_state[2];
};

class LoopDecay {
public:
    bool resting() const { return m_dial == 1.0f && m_gain == 1.0f; }
    void strike() {
        m_age = 0.0f;
        m_steepestRise = kRiseWithoutAHit;
    }

    void process(float dial, float* x, int n) {
        const float moved = dial + (m_dial - dial) * std::exp(-(float)n / 384.0f);
        m_dial = std::fabs(moved - dial) < 1.0e-4f ? dial : moved;
        const float fallPerFrame = (1.0f - m_dial) / (kRate * (kShortest * (1.0f - m_dial) + kMiddle * m_dial));
        for (int from = 0; from < n; from += kStep) {
            const int count = std::min(kStep, n - from);
            const float loudest = std::sqrt(powerSum(x + from, count) * (2.0f / (float)count));
            m_age += (float)count;
            const bool hit = loudest > kLouderThanBefore * m_before + kFloor && m_age > kBetweenHits;
            if (hit) {
                m_age = 0.0f;
                m_steepestRise = kRiseOfAHit;
            }
            const float share = loudest > m_before ? kRises : kFalls;
            m_before += (loudest - m_before) * share;
            const float aim = std::exp(-m_age * fallPerFrame), to = std::clamp(aim, m_gain - kSteepestFall * (float)count, m_gain + m_steepestRise * (float)count);
            const float step = (to - m_gain) / (float)count;
            for (int i = 0; i < count; i++) x[from + i] *= m_gain + step * (float)(i + 1);
            m_gain = to;
        }
    }

private:
    static constexpr int kStep = 16;
    static constexpr float kRate = 48000.0f;
    static constexpr float kShortest = 0.02f, kMiddle = 0.25f;
    static constexpr float kLouderThanBefore = 1.8f, kFloor = 1.0e-3f, kBetweenHits = 0.04f * kRate;
    static constexpr float kRises = 0.12f, kFalls = 0.012f;
    static constexpr float kSteepestFall = 1.0f / 240.0f;
    static constexpr float kRiseOfAHit = 1.0f / 16.0f, kRiseWithoutAHit = 1.0f / 144.0f;

    float m_dial = 1.0f;
    float m_gain = 1.0f;
    float m_age = 0.0f;
    float m_steepestRise = kRiseWithoutAHit;
    float m_before = 0.0f;
};

class LoopDrive {
public:
    bool resting() const { return m_dial == 0.0f && m_mix == 0.0f; }

    void process(float dial, float level, float* x, int n) {
        const float moved = dial + (m_dial - dial) * std::exp(-(float)n / 384.0f);
        m_dial = std::fabs(moved - dial) < 1.0e-4f ? dial : moved;
        const float push = kGentlest * std::pow(kHardest / kGentlest, m_dial), mixTo = clamp01(m_dial / kWholeWithin);
        if (m_mix == 0.0f) {
            m_push = push;
            m_powerIn = m_powerOut = 0.0f;
            m_makeUp = 1.0f / push;
        }
        const float per = 1.0f / (float)n, into = 1.0f / std::max(level, kQuietestLevel);
        const float pushStep = (push - m_push) * per, mixStep = (mixTo - m_mix) * per;
        float driven[kMost];
        for (int i = 0; i < n; i++) driven[i] = bent(x[i] * into * (m_push + pushStep * (float)(i + 1)));
        const float powerIn = powerSum(x, n) * into * into, powerOut = powerSum(driven, n);
        const float harder = push / m_push;
        if (harder > 1.0f) m_powerOut *= harder * harder;
        const float share = 1.0f - std::exp(-(float)n / kLoudnessFrames);
        m_powerIn += share * (powerIn * per - m_powerIn);
        m_powerOut += share * (powerOut * per - m_powerOut);
        const float makeUp = m_powerOut > kSilence ? std::sqrt(m_powerIn / m_powerOut) : 1.0f / push;
        const float makeUpStep = (makeUp - m_makeUp) * per, back = std::max(level, kQuietestLevel);
        for (int i = 0; i < n; i++) {
            const float along = (float)(i + 1);
            const float wet = driven[i] * (m_makeUp + makeUpStep * along) * back;
            x[i] += (m_mix + mixStep * along) * (wet - x[i]);
        }
        m_push = push;
        m_mix = mixTo;
        m_makeUp = makeUp;
    }

private:
    static constexpr int kMost = 4096;
    static constexpr float kGentlest = 0.3f, kHardest = 14.0f, kWholeWithin = 0.03f;
    static constexpr float kLoudnessFrames = 5760.0f, kSilence = 1.0e-10f, kQuietestLevel = 1.0e-3f;

    static float bent(float u) {
        const float below = u < 3.0f ? u : 3.0f, held = below > -3.0f ? below : -3.0f, square = held * held;
        return held * (27.0f + square) / (27.0f + 9.0f * square);
    }

    float m_dial = 0.0f;
    float m_mix = 0.0f;
    float m_push = kGentlest;
    float m_makeUp = 1.0f;
    float m_powerIn = 0.0f;
    float m_powerOut = 0.0f;
};

}

#endif

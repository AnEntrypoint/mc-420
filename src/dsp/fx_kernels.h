#ifndef ALOOP_FX_KERNELS_H
#define ALOOP_FX_KERNELS_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aloop {

inline float tanhRational(float x) {
    const float saturatesToUnityBeyond = 7.90531110763549805f;
    const float clamped = std::max(-saturatesToUnityBeyond, std::min(saturatesToUnityBeyond, x));
    const float sq = clamped * clamped;
    const float numerator = 4.89352455891786e-03f + sq * (6.37261928875436e-04f + sq * (1.48572235717979e-05f + sq * (5.12229709037114e-08f + sq * (-8.60467152213735e-11f + sq * (2.00018790482477e-13f + sq * (-2.76076847742355e-16f))))));
    const float denominator = 4.89352518554385e-03f + sq * (2.26843463243900e-03f + sq * (1.18534705686654e-04f + sq * 1.19825839466702e-06f));
    return clamped * numerator / denominator;
}

inline float fractionalPart(float x) { return x - std::floor(x); }

inline float sineOfTurns(float turn) {
    const float centered = turn - 0.5f;
    const float folded = centered > 0.25f ? 0.5f - centered : (centered < -0.25f ? -0.5f - centered : centered);
    const float theta = 6.28318530717958647692f * folded;
    const float t2 = theta * theta;
    return 0.0f - theta * (1.0f - t2 / 6.0f * (1.0f - t2 / 20.0f * (1.0f - t2 / 42.0f * (1.0f - t2 / 72.0f * (1.0f - t2 / 110.0f)))));
}

inline float advancedTurn(float turn, float turnsPerSample, int samples) {
    const double advanced = (double)turn + (double)turnsPerSample * (double)samples;
    return (float)(advanced - std::floor(advanced));
}

class BlockRamp {
public:
    static constexpr float kSettledWithin = 1.0e-4f;

    void follow(float target, float polePerBlock) {
        if (!m_primed) {
            m_from = m_to = target;
            m_primed = true;
            return;
        }
        m_from = m_to;
        const float moved = target + (m_to - target) * polePerBlock;
        m_to = std::fabs(moved - target) <= kSettledWithin ? target : moved;
    }
    float from() const { return m_from; }
    float to() const { return m_to; }
    float stepPer(int samples) const { return (m_to - m_from) / (float)samples; }
    bool silent() const { return m_from == 0.0f && m_to == 0.0f; }
    bool steady() const { return m_from == m_to; }

private:
    float m_from = 0.0f;
    float m_to = 0.0f;
    bool m_primed = false;
};

inline float blockRampPole(int sampleRate, int blockSize, float seconds) {
    return (float)std::exp(-(double)blockSize / ((double)sampleRate * (double)seconds));
}

class GateSweep {
public:
    static constexpr int kPatterns = 4;
    static constexpr double kLargestSweptAdvance = 0.05;

    static int patternOf(float slider) {
        return (int)std::min(3.0f, std::max(0.0f, slider * 4.0f));
    }

    static double shapeAt(int pattern, double phase01) {
        const double angle = kTurn * cyclesPerGateTurn(pattern) * phase01;
        return shapeOf(pattern, std::cos(angle), std::sin(angle));
    }

    GateSweep(int pattern, double phase01, double advancePerSample) : m_pattern(pattern) {
        const double cycles = cyclesPerGateTurn(pattern);
        const double angle = kTurn * cycles * phase01;
        m_cos = std::cos(angle);
        m_sin = std::sin(angle);
        const double step = kTurn * cycles * advancePerSample;
        m_stepCos = std::cos(step);
        m_stepSin = std::sin(step);
    }

    double next() {
        const double shape = shapeOf(m_pattern, m_cos, m_sin);
        const double rotatedCos = m_cos * m_stepCos - m_sin * m_stepSin;
        m_sin = m_sin * m_stepCos + m_cos * m_stepSin;
        m_cos = rotatedCos;
        return shape;
    }

private:
    static constexpr double kTurn = 6.283185307179586476925;
    static constexpr double kCosThreeEighthsTurn = -0.70710678118654752440;
    static constexpr double kSinThreeEighthsTurn = 0.70710678118654752440;

    static double cyclesPerGateTurn(int pattern) {
        if (pattern == 2) return 16.0;
        if (pattern == 3) return 1.0;
        return 4.0;
    }
    static double raised(double c) {
        const double r = 0.5 + 0.5 * c;
        return r > 0.0 ? r : 0.0;
    }
    static double fourth(double r) { const double sq = r * r; return sq * sq; }
    static double sixth(double r) { const double sq = r * r; return sq * sq * sq; }
    static double eighth(double r) { return fourth(r) * fourth(r); }

    static double shapeOf(int pattern, double c, double s) {
        switch (pattern) {
        case 0: return fourth(raised(c));
        case 1: return fourth(raised(-c));
        case 2: return sixth(raised(c));
        default: {
            const double bumps = eighth(raised(c)) + eighth(raised(c * kCosThreeEighthsTurn + s * kSinThreeEighthsTurn)) + eighth(raised(-s));
            return bumps < 1.0 ? bumps : 1.0;
        }
        }
    }

    int m_pattern;
    double m_cos;
    double m_sin;
    double m_stepCos;
    double m_stepSin;
};

struct GateSpan {
    double start = 0.0;
    double nextStart = 0.0;

    double advance() const {
        const double d = nextStart - start;
        return d - std::floor(d);
    }
};

inline void applyBeatGate(int pattern, const GateSpan& span, const BlockRamp& amount, float* x, int n) {
    const float amountStep = amount.stepPer(n);
    const double advance = span.advance();
    if (advance < GateSweep::kLargestSweptAdvance) {
        GateSweep sweep(pattern, span.start, advance / (double)n);
        for (int i = 0; i < n; i++) {
            const float amt = amount.from() + amountStep * (float)i;
            const float shape = (float)sweep.next();
            x[i] *= 1.0f - amt * (1.0f - shape);
        }
        return;
    }
    const double first = GateSweep::shapeAt(pattern, span.start);
    const double shapeStep = (GateSweep::shapeAt(pattern, span.nextStart) - first) / (double)n;
    for (int i = 0; i < n; i++) {
        const float amt = amount.from() + amountStep * (float)i;
        const float shape = (float)(first + shapeStep * (double)i);
        x[i] *= 1.0f - amt * (1.0f - shape);
    }
}

}

#endif

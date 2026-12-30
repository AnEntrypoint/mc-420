#ifndef ALOOP_OUTPUT_MIX_H
#define ALOOP_OUTPUT_MIX_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aloop {

inline void rampGainBlock(float& now, float target, float step, float* gain, int n) {
    if (now == target) {
        std::fill(gain, gain + n, target);
        return;
    }
    for (int i = 0; i < n; i++) {
        if (now < target) { now += step; if (now > target) now = target; }
        else if (now > target) { now -= step; if (now < target) now = target; }
        gain[i] = now;
    }
}

inline void mixMasterBlock(const float* loopSum, float loopGate, const float* fx, const float* mixOnly,
                           const float* gain, float* master, int n) {
    for (int i = 0; i < n; i++) master[i] = (loopSum[i] * loopGate + fx[i] + mixOnly[i]) * gain[i];
}

inline void sumBlock(const float* a, const float* b, float* out, int n) {
    for (int i = 0; i < n; i++) out[i] = a[i] + b[i];
}

inline void interleaveOutput(const float* first, const float* second, const float* rest, float* out, int n, int ch) {
    if (ch == 2) {
        for (int i = 0; i < n; i++) { out[2 * i] = first[i]; out[2 * i + 1] = second[i]; }
        return;
    }
    for (int i = 0; i < n; i++) {
        float* frame = out + (size_t)i * ch;
        frame[0] = first[i];
        if (ch > 1) frame[1] = second[i];
        for (int c = 2; c < ch; c++) frame[c] = rest[i];
    }
}

inline int16_t clampToInt16(float x) {
    const float v = x * 32768.0f;
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

inline void mirrorToInt16(const float* x, int16_t* out, int n, int ch) {
    if (ch == 2) {
        for (int i = 0; i < n; i++) { const int16_t s = clampToInt16(x[i]); out[2 * i] = s; out[2 * i + 1] = s; }
        return;
    }
    for (int i = 0; i < n; i++) {
        const int16_t s = clampToInt16(x[i]);
        for (int c = 0; c < ch; c++) out[(size_t)i * ch + c] = s;
    }
}

constexpr float kSoftKneeLevel = 0.70794578f;
constexpr float kSoftKneeSpan = 1.0f - kSoftKneeLevel;
constexpr float kPerSoftKneeSpan = 1.0f / kSoftKneeSpan;

inline float tanhRationalOf(float x) {
    constexpr float kSaturatesToUnityBeyond = 7.90531110763549805f;
    const float c = x > kSaturatesToUnityBeyond ? kSaturatesToUnityBeyond : (x < -kSaturatesToUnityBeyond ? -kSaturatesToUnityBeyond : x);
    const float sq = c * c;
    const float numerator = 4.89352455891786e-03f + sq * (6.37261928875436e-04f + sq * (1.48572235717979e-05f + sq * (5.12229709037114e-08f
                          + sq * (-8.60467152213735e-11f + sq * (2.00018790482477e-13f + sq * (-2.76076847742355e-16f))))));
    const float denominator = 4.89352518554385e-03f + sq * (2.26843463243900e-03f + sq * (1.18534705686654e-04f + sq * 1.19825839466702e-06f));
    return c * numerator / denominator;
}

inline float softKneeOf(float x) {
    const float a = std::fabs(x);
    if (a <= kSoftKneeLevel) return x;
    const float shaped = kSoftKneeLevel + kSoftKneeSpan * tanhRationalOf((a - kSoftKneeLevel) * kPerSoftKneeSpan);
    return x < 0.0f ? -shaped : shaped;
}

struct SoftKneeCounts {
    uint64_t playedSamples = 0;
    uint64_t aboveKneeSamples = 0;
    uint64_t wouldClipSamples = 0;
};

inline void softKneeBlock(float* x, int n, float blockPeak, SoftKneeCounts& counts) {
    counts.playedSamples += (uint64_t)n;
    if (blockPeak <= kSoftKneeLevel) return;
    for (int i = 0; i < n; i++) {
        const float a = std::fabs(x[i]);
        if (a <= kSoftKneeLevel) continue;
        counts.aboveKneeSamples++;
        if (a >= 1.0f) counts.wouldClipSamples++;
        x[i] = softKneeOf(x[i]);
    }
}

class MirrorWriteBackoff {
public:
    static constexpr int kRefusalsBeforeBackoff = 8;
    static constexpr int kBlocksBetweenTries = 64;

    bool shouldWrite() {
        if (m_refusals < kRefusalsBeforeBackoff) return true;
        return ++m_blocksSinceTry % kBlocksBetweenTries == 0;
    }
    void wrote() { m_refusals = 0; m_blocksSinceTry = 0; }
    void refused() { if (m_refusals < kRefusalsBeforeBackoff) m_refusals++; }
    bool backingOff() const { return m_refusals >= kRefusalsBeforeBackoff; }

private:
    int m_refusals = 0;
    uint32_t m_blocksSinceTry = 0;
};

class MirrorPace {
public:
    static constexpr int kBlocksBetweenCorrections = 64;
    static constexpr float kSmoothing = 1.0f / 256.0f;

    explicit MirrorPace(long bufferFrames) : m_ring((float)bufferFrames), m_target((float)bufferFrames * 0.5f), m_queued((float)bufferFrames * 0.5f) {}

    bool draining() const { return m_draining; }
    bool justOverflowed() const { return m_justOverflowed; }

    int framesFor(int n, long queued) {
        m_justOverflowed = !m_draining && (float)queued + (float)n > m_ring;
        if (m_justOverflowed) m_draining = true;
        if (m_draining) {
            if ((float)queued > m_target) return 0;
            m_draining = false;
            m_queued = m_target;
            m_since = 0;
            return n;
        }
        m_queued += ((float)queued - m_queued) * kSmoothing;
        if (++m_since < kBlocksBetweenCorrections) return n;
        const int step = m_queued > m_target + (float)n ? -1 : m_queued < m_target - (float)n ? 1 : 0;
        if (step != 0) m_since = 0;
        return n + step;
    }

private:
    float m_ring, m_target, m_queued;
    int m_since = 0;
    bool m_draining = false, m_justOverflowed = false;
};

inline void stretchBlock(const float* x, float before, int n, float* out, int frames) {
    const float step = (float)n / (float)frames;
    for (int i = 0; i < frames; i++) {
        const float at = i + 1 == frames ? (float)(n - 1) : (float)(i + 1) * step - 1.0f;
        const int k = (int)std::floor(at);
        const float a = k < 0 ? before : x[k], b = x[k + 1 < n ? k + 1 : n - 1];
        out[i] = a + (b - a) * (at - (float)k);
    }
}

inline float absPeakBlock(const float* x, int n) {
    typedef float Lanes __attribute__((vector_size(16)));
    const Lanes zero = {0.0f, 0.0f, 0.0f, 0.0f};
    Lanes peak = zero;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        Lanes a;
        std::memcpy(&a, x + i, sizeof a);
        a = a < zero ? -a : a;
        peak = a > peak ? a : peak;
    }
    float p = 0.0f;
    for (int k = 0; k < 4; k++) if (peak[k] > p) p = peak[k];
    for (; i < n; i++) { const float a = x[i] < 0.0f ? -x[i] : x[i]; if (a > p) p = a; }
    return p;
}

}

#endif

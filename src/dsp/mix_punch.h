#ifndef ALOOP_MIX_PUNCH_H
#define ALOOP_MIX_PUNCH_H

#include <memory>

#include "jump_smoother.h"
#include "station_kernels.h"

namespace aloop {

class FourPole {
public:
    enum class Side { Low, High };

    void reset() { *this = FourPole(); }

    float run(float x, float g, float damping, Side side) {
        for (Section& s : m_section) x = s.run(x, g, damping, side);
        return x;
    }

    static float gainAt(float hz, float sampleRate) { return std::tan(3.14159265358979323846f * std::min(hz, 0.45f * sampleRate) / sampleRate); }

private:
    struct Section {
        float first = 0.0f, second = 0.0f;
        float run(float x, float g, float damping, Side side) {
            const float high = (x - (damping + g) * first - second) / (1.0f + g * (g + damping));
            const float band = g * high + first;
            const float low = g * band + second;
            first = g * high + band;
            second = g * band + low;
            return side == Side::High ? high : low;
        }
    };
    Section m_section[2];
};

class WholeMixFilter {
public:
    static constexpr float kOpen = 0.5f;
    static constexpr float kOpenHalfWidth = 0.015f;

    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        m_pole = blockRampPole(sampleRate, blockSize, 0.008f);
        m_dial.follow(kOpen, m_pole);
    }

    static float cutoffOf(bool high, float travel) { return high ? 20.0f * std::pow(2500.0f / 20.0f, travel) : 18000.0f * std::pow(150.0f / 18000.0f, travel); }
    static bool open(float dial) { return std::fabs(dial - kOpen) <= kOpenHalfWidth; }
    bool resting() const { return m_mix == 0.0f && m_dial.to() == kOpen; }

    void process(float dial, float* x, int n) {
        m_dial.follow(open(dial) ? kOpen : clamp01(dial), m_pole);
        const float away = m_dial.to() - kOpen;
        const float distance = std::fabs(away) - kOpenHalfWidth;
        const FourPole::Side side = away > 0.0f ? FourPole::Side::High : FourPole::Side::Low;
        const bool leaving = distance <= 0.0f || (m_mix > 0.0f && side != m_side);
        const float wanted = leaving ? 0.0f : clamp01(distance / kWholeWithin);
        const float mixTo = std::max(m_mix - kMostPerSpan, std::min(m_mix + kMostPerSpan, wanted));
        if (m_mix == 0.0f && mixTo == 0.0f) return;
        float gTo = m_g;
        if (!leaving) {
            gTo = FourPole::gainAt(cutoff(side, clamp01(distance / (0.5f - kOpenHalfWidth))), m_sampleRate);
            if (m_mix == 0.0f) {
                m_filter.reset();
                m_side = side;
                m_g = gTo;
            }
        }
        const float gStep = (gTo - m_g) / (float)n, mixStep = (mixTo - m_mix) / (float)n;
        float mix = m_mix, g = m_g;
        for (int i = 0; i < n; i++) {
            g += gStep;
            mix += mixStep;
            x[i] += mix * (m_filter.run(x[i], g, kMildDamping, m_side) - x[i]);
        }
        m_g = gTo;
        m_mix = mixTo;
    }

private:
    static constexpr float kMostPerSpan = 0.2f;
    static constexpr float kWholeWithin = 0.03f;
    static constexpr float kMildDamping = 1.0f;

    static float cutoff(FourPole::Side side, float travel) { return cutoffOf(side == FourPole::Side::High, travel); }

    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    float m_g = 0.0f;
    float m_mix = 0.0f;
    BlockRamp m_dial;
    FourPole m_filter;
    FourPole::Side m_side = FourPole::Side::Low;
};

class HeldHighPass {
public:
    void init(int sampleRate) { m_sampleRate = (float)sampleRate; }
    bool resting() const { return !m_running && m_seam.resting(); }

    void process(bool lowCut, bool sweep, double samplesPerBar, float* x, int n) {
        if (!m_running && (lowCut || sweep)) {
            m_running = true;
            m_filter.reset();
            m_hz = m_sweptHz = kUnheardHz;
        }
        if (!m_running) {
            if (!m_seam.resting()) m_seam.process(x, x, n);
            return;
        }
        for (int done = 0; done < n && m_running; done += kStep) {
            const int span = std::min(kStep, n - done);
            const float gFrom = FourPole::gainAt(m_hz, m_sampleRate);
            move(lowCut, sweep, samplesPerBar, span);
            const float gTo = FourPole::gainAt(m_hz, m_sampleRate);
            const float gStep = (gTo - gFrom) / (float)span;
            for (int i = 0; i < span; i++) x[done + i] = m_seam.pass(m_filter.run(x[done + i], gFrom + gStep * (float)(i + 1), kFlat, FourPole::Side::High));
            if (!lowCut && !sweep && m_hz <= kUnheardHz) {
                m_running = false;
                m_seam.jump();
                m_seam.process(x + done + span, x + done + span, n - done - span);
            }
        }
    }

private:
    static constexpr int kStep = 16;
    static constexpr float kUnheardHz = 16.0f;
    static constexpr float kLowCutHz = 200.0f;
    static constexpr float kSweepStartHz = 60.0f;
    static constexpr float kSweepEndHz = 6000.0f;
    static constexpr float kFlat = 1.41421356f;
    static constexpr double kPressSeconds = 0.025;
    static constexpr double kReleaseSeconds = 0.08;

    void move(bool lowCut, bool sweep, double samplesPerBar, int span) {
        const double octavesOfTheSweep = std::log2((double)kSweepEndHz / kSweepStartHz);
        if (sweep) m_sweptHz = std::min(kSweepEndHz, std::max(kSweepStartHz, m_sweptHz) * (float)std::exp2(octavesOfTheSweep * (double)span / samplesPerBar));
        else m_sweptHz = kUnheardHz;
        const float wanted = std::max(lowCut ? kLowCutHz : kUnheardHz, m_sweptHz);
        const double whole = std::log2((double)kSweepEndHz / kUnheardHz);
        const float up = (float)std::exp2(whole * (double)span / (kPressSeconds * (double)m_sampleRate));
        const float down = (float)std::exp2(-whole * (double)span / (kReleaseSeconds * (double)m_sampleRate));
        m_hz = wanted > m_hz ? std::min(wanted, m_hz * up) : std::max(wanted, m_hz * down);
    }

    float m_sampleRate = 48000.0f;
    float m_hz = kUnheardHz;
    float m_sweptHz = kUnheardHz;
    bool m_running = false;
    FourPole m_filter;
    JumpSmoother m_seam;
};

class TapeStop {
public:
    static constexpr int kMostSamples = 1 << 17;

    TapeStop() : m_tape(new float[(size_t)kMostSamples + 1]()) {}
    bool resting() const { return !m_held && m_seam.resting(); }

    void process(bool held, double samplesPerBeat, float* x, int n) {
        if (held && !m_held) {
            m_written = 0;
            m_at = 0.0;
            m_speed = 1.0;
            m_slowing = 1.0 / std::min((double)(kMostSamples - n), std::max(1.0, samplesPerBeat));
        }
        if (!held && m_held) m_seam.jump();
        m_held = held;
        if (!held) {
            if (!m_seam.resting()) m_seam.process(x, x, n);
            return;
        }
        for (int i = 0; i < n; i++) {
            if (m_speed <= 0.0 || m_written >= kMostSamples) {
                x[i] = m_seam.pass(0.0f);
                continue;
            }
            m_tape[(size_t)m_written++] = x[i];
            const int whole = (int)m_at;
            const float a = m_tape[(size_t)whole];
            const float b = whole + 1 < m_written ? m_tape[(size_t)whole + 1] : a;
            const float loud = std::min(1.0f, kFadesBelowSpeed * (float)m_speed);
            x[i] = m_seam.pass(loud * (a + (float)(m_at - (double)whole) * (b - a)));
            m_at += m_speed;
            m_speed -= m_slowing;
        }
    }

private:
    static constexpr float kFadesBelowSpeed = 6.0f;

    std::unique_ptr<float[]> m_tape;
    int m_written = 0;
    double m_at = 0.0;
    double m_speed = 0.0;
    double m_slowing = 0.0;
    bool m_held = false;
    JumpSmoother m_seam;
};

struct MixPunchDials {
    float filter = WholeMixFilter::kOpen;
    float lowCut = 0.0f;
    float sweep = 0.0f;
    float tapeStop = 0.0f;
};

class MixPunch {
public:
    void init(int sampleRate, int blockSize) {
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_filter.init(sampleRate, block);
        m_highPass.init(sampleRate);
    }

    bool active(const MixPunchDials& d) const {
        return !WholeMixFilter::open(d.filter) || held(d.lowCut) || held(d.sweep) || held(d.tapeStop)
            || !m_filter.resting() || !m_highPass.resting() || !m_tapeStop.resting();
    }

    void process(float* x, int n, const MixPunchDials& d, double samplesPerBeat) {
        if (!active(d)) return;
        for (int done = 0; done < n; done += kStationSpan) {
            const int span = std::min(kStationSpan, n - done);
            m_filter.process(d.filter, x + done, span);
            m_highPass.process(held(d.lowCut), held(d.sweep), 4.0 * samplesPerBeat, x + done, span);
            m_tapeStop.process(held(d.tapeStop), samplesPerBeat, x + done, span);
        }
    }

private:
    static bool held(float v) { return v > 0.5f; }

    WholeMixFilter m_filter;
    HeldHighPass m_highPass;
    TapeStop m_tapeStop;
};

}

#endif

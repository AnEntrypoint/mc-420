#ifndef ALOOP_BUILD_RIDE_H
#define ALOOP_BUILD_RIDE_H

#include <algorithm>
#include <atomic>
#include <cmath>

#include "jump_smoother.h"
#include "mix_punch.h"
#include "station_kernels.h"

namespace aloop {

constexpr int kRideParts = 16;
constexpr int kRideRoom = 2048;
constexpr int kRideOrders = 4096;

inline float rideOrder(int order, double beatsLeft) {
    return (float)(order % kRideOrders * kRideRoom + std::clamp((int)std::lround(beatsLeft * kRideParts), 0, kRideRoom - 1));
}
inline double beatsOfRideOrder(float cell) { return (double)((int)cell % kRideRoom) / kRideParts; }

struct RideShape {
    float highPassHz = 0.0f;
    float reverb = 0.0f;
    float noise = 0.0f;
    float roll = 0.0f;
    float sliceBeats = 1.0f;
    float rise = 0.0f;
    float level = 1.0f;
    float gapBars = 0.0f;
};

inline float rideGapBars(float total) { return total >= 7.0f ? 0.5f : total >= 3.0f ? 0.25f : 0.125f; }

inline RideShape rideShapeAt(float left, float total) {
    constexpr float kLowestHz = 24.0f, kHighestHz = 420.0f, kBassIsOutHz = 190.0f;
    constexpr float kMostReverb = 0.42f, kEarlyReverb = 0.16f, kMostNoise = 0.8f, kMostRise = 0.58f, kLevelBeforeTheDrop = 0.75f;
    RideShape shape;
    shape.gapBars = rideGapBars(total);
    const float climb = std::min(total, 8.0f);
    const float w = clamp01(1.0f - (left - shape.gapBars) / (climb - shape.gapBars));
    const float bassOut = total >= 7.0f ? 2.0f : total >= 3.0f ? 1.0f : 0.5f;
    shape.highPassHz = kLowestHz * std::pow(kHighestHz / kLowestHz, std::pow(w, 1.5f));
    if (left <= bassOut) shape.highPassHz = std::max(shape.highPassHz, kBassIsOutHz);
    shape.reverb = std::max(kMostReverb * w * w, kEarlyReverb * clamp01(1.0f - left / total));
    const float peak = total >= 7.0f ? 1.0f : 0.5f;
    shape.noise = left >= peak ? kMostNoise * std::pow(clamp01(1.0f - (left - peak) / std::max(0.25f, climb - peak)), 1.3f)
                               : kMostNoise * clamp01((left - shape.gapBars) / std::max(0.05f, peak - shape.gapBars));
    const float rolls = total >= 12.0f ? 4.0f : total >= 6.0f ? 2.0f : 1.0f;
    if (left <= rolls) {
        const float into = 1.0f - left / rolls;
        shape.roll = 1.0f;
        shape.sliceBeats = into < 0.5f ? 1.0f : into < 0.75f ? 0.5f : into < 0.875f ? 0.25f : 0.125f;
        if (left <= 1.0f) shape.rise = kMostRise;
    }
    shape.level = 1.0f - (1.0f - kLevelBeforeTheDrop) * w;
    return shape;
}

class RideHighPass {
public:
    void init(int sampleRate) { m_sampleRate = (float)sampleRate; }
    bool resting() const { return !m_running && m_seam.resting(); }

    void process(float hz, float* x, int n) {
        if (hz <= 0.0f) {
            if (m_running) {
                m_running = false;
                m_seam.jump();
            }
            if (!m_seam.resting()) m_seam.process(x, x, n);
            return;
        }
        if (!m_running) {
            m_running = true;
            m_filter.reset();
            m_hz = hz;
            m_seam.jump();
        }
        const float from = FourPole::gainAt(m_hz, m_sampleRate);
        const float most = m_hz * kMostPerSpan;
        m_hz = std::min(hz, most);
        const float step = (FourPole::gainAt(m_hz, m_sampleRate) - from) / (float)n;
        for (int i = 0; i < n; i++) x[i] = m_seam.next(m_filter.run(x[i], from + step * (float)(i + 1), kFlat, FourPole::Side::High));
    }

private:
    static constexpr float kFlat = 1.41421356f;
    static constexpr float kMostPerSpan = 1.12f;

    float m_sampleRate = 48000.0f;
    float m_hz = 24.0f;
    bool m_running = false;
    FourPole m_filter;
    JumpSmoother m_seam;
};

class BuildRide {
public:
    void init(int sampleRate) {
        m_highPass.init(sampleRate);
        m_afterDropSeconds = 0.0f;
        m_sampleRate = (float)sampleRate;
    }

    bool running() const { return m_running; }
    bool settled() const { return !running() && m_highPass.resting() && m_dry == 1.0f && m_afterDropSeconds <= 0.0f; }
    bool wants(float cell) const { return cell != m_order; }
    bool tailIsShort() const { return m_afterDropSeconds > 0.0f; }
    float barsLeftNow() const { return m_shownLeft.load(std::memory_order_relaxed); }

    void follow(float cell, double bar01, double barStep01, int n) {
        const double beat = bar01 * 4.0, intoTheBeat = beat - std::floor(beat);
        const auto onTheGrid = [intoTheBeat](double beats) { return std::floor(beats + intoTheBeat + 0.5) - intoTheBeat; };
        if (cell != m_order) {
            m_order = cell;
            const double asked = beatsOfRideOrder(cell);
            if (asked <= 0.0) {
                end();
            } else {
                const float gone = running() ? std::max(m_total - m_left, 0.0f) : 0.0f;
                m_beatsLeft = onTheGrid(asked);
                m_total = gone + (float)(m_beatsLeft / 4.0);
            }
        } else if (running()) {
            m_beatsLeft = onTheGrid(m_beatsLeft - m_lastStep);
        }
        m_lastStep = barStep01 * 4.0 * (double)n;
        if (m_afterDropSeconds > 0.0f) m_afterDropSeconds -= (float)n / m_sampleRate;
        if (m_beatsLeft <= 0.0) {
            if (running()) end();
            return;
        }
        m_running = true;
        m_left = (float)(m_beatsLeft / 4.0);
        m_shape = rideShapeAt(m_left, m_total);
        m_shownLeft.store(m_left, std::memory_order_relaxed);
    }

    bool inTheGap() const { return running() && m_left <= m_shape.gapBars; }
    RideShape shape() const { return running() && !inTheGap() ? m_shape : RideShape{}; }
    float reverb() const { return running() ? m_shape.reverb : 0.0f; }

    void dry(double barStep01, float* x, int n) {
        if (!running() && m_dry == 1.0f && m_level == 1.0f) return;
        const float level = running() && !inTheGap() ? m_shape.level : 1.0f;
        const float levelStep = (level - m_level) / (float)n;
        double left = (double)m_left;
        for (int i = 0; i < n; i++, left -= barStep01) {
            const bool silent = running() && left <= (double)m_shape.gapBars && left > kOpensBefore * barStep01;
            m_dry = silent ? std::max(0.0f, m_dry - kOpenPerSample) : std::min(1.0f, m_dry + kOpenPerSample);
            x[i] *= m_dry * (m_level + levelStep * (float)(i + 1));
        }
        m_level = level;
    }

    void highPass(float* x, int n) { m_highPass.process(running() && !inTheGap() ? m_shape.highPassHz : 0.0f, x, n); }

private:
    static constexpr double kOpensBefore = 144.0;
    static constexpr float kOpenPerSample = 1.0f / 144.0f;
    static constexpr float kShortTailSeconds = 2.0f;

    void end() {
        if (running()) m_afterDropSeconds = kShortTailSeconds;
        m_running = false;
        m_beatsLeft = 0.0;
        m_left = 0.0f;
        m_shownLeft.store(0.0f, std::memory_order_relaxed);
    }

    float m_sampleRate = 48000.0f;
    float m_order = 0.0f;
    bool m_running = false;
    double m_beatsLeft = 0.0;
    double m_lastStep = 0.0;
    float m_left = 0.0f;
    float m_total = 0.0f;
    float m_dry = 1.0f;
    float m_level = 1.0f;
    float m_afterDropSeconds = 0.0f;
    RideShape m_shape;
    RideHighPass m_highPass;
    std::atomic<float> m_shownLeft{ 0.0f };
};

}

#endif

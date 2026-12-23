#ifndef ALOOP_CLOUD_STATION_H
#define ALOOP_CLOUD_STATION_H

#include <memory>

#include "station_kernels.h"

namespace aloop {

enum CloudControl : int {
    kCloudBlend = 0, kCloudTime, kCloudFilter, kCloudResonance, kCloudScatter, kCloudPitch, kCloudShimmer,
    kCloudFeed, kCloudDensity, kCloudReverse, kCloudSpray, kCloudScale, kCloudControls
};

constexpr StationControl kCloudControlTable[kCloudControls] = {
    { "cloud/blend", 0.0f }, { "cloud/time", 0.65f }, { "cloud/filter", 0.5f }, { "cloud/resonance", 0.2f },
    { "cloud/scatter", 0.3f }, { "cloud/pitch", 0.5f }, { "cloud/shimmer", 0.0f },
    { "cloud/feed", 0.0f }, { "cloud/density", 0.5f }, { "cloud/reverse", 0.0f }, { "cloud/spray", 0.1f }, { "cloud/scale", 0.0f },
};

struct CloudScale {
    int count;
    float semis[6];
};
constexpr CloudScale kCloudScales[] = {
    { 1, { 12.0f } },
    { 2, { 12.0f, 24.0f } },
    { 2, { 7.0f, 12.0f } },
    { 3, { 3.0f, 7.0f, 12.0f } },
    { 5, { 3.0f, 5.0f, 7.0f, 10.0f, 12.0f } },
};
constexpr int kCloudScaleCount = 5;

class CloudStation {
public:
    static constexpr int kHeard = 1 << 17;
    static constexpr int kGrains = 20;

    CloudStation() : m_heard(new float[(size_t)kHeard + 1]()) {}

    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_pole = blockRampPole(sampleRate, block, 0.006f);
        m_listenPole = blockRampPole(sampleRate, block, 0.004f);
        m_filter.init(sampleRate, block);
        m_bassPole = 1.0f - std::exp(-kTurn * kBassHz / (float)sampleRate);
    }

    float* controlCell(const char* name) { return m_cells.cell(name); }

    bool active() const { return m_cells[kCloudBlend] > 0.0f || !m_blend.silent(); }
    bool holding() const { return m_holding; }

    void process(float* live, float* loops, int n) {
        for (int done = 0; done < n; done += kStationSpan) processSpan(live + done, loops + done, std::min(kStationSpan, n - done));
    }

    void duckLoops(float* loops, int n) const {
        if (m_dryFrom == 1.0f && m_dryTo == 1.0f) return;
        const float step = (m_dryTo - m_dryFrom) / (float)n;
        for (int i = 0; i < n; i++) loops[i] *= m_dryFrom + step * (float)i;
    }

private:
    struct Grain {
        bool on = false;
        double at = 0.0;
        double speed = 1.0;
        int left = 0;
        float cosNow = 1.0f, sinNow = 0.0f, cosStep = 1.0f, sinStep = 0.0f;
        float level = 0.0f;
    };

    void processSpan(float* live, const float* loops, int n) {
        const bool wanted = m_cells[kCloudBlend] > 0.0f;
        if (wanted && !m_holding) {
            m_holding = true;
            m_anchor = (m_write - liveliestAgo()) & (kHeard - 1);
            m_untilNext = 0.0f;
            m_cloudPower = m_heardPower = heardPower();
            m_makeup = 1.0f;
        }
        m_blend.follow(wanted ? m_cells[kCloudBlend] : 0.0f, m_pole);
        if (!wanted && m_blend.silent() && m_holding) {
            m_holding = false;
            for (Grain& g : m_grains) g.on = false;
        }
        listen(live, loops, n);
        m_dryFrom = m_dryTo;
        m_dryTo = m_blend.to() >= 1.0f ? 0.0f : std::cos(kQuarterTurn * m_blend.to());
        if (m_blend.silent()) {
            m_dryFrom = m_dryTo = 1.0f;
            return;
        }
        float cloud[kStationSpan] = {};
        renderGrains(cloud, n);
        keepLoudness(cloud, n);
        m_filter.process(m_cells[kCloudFilter], m_cells[kCloudResonance], cloud, n);
        const float wetTo = std::sin(kQuarterTurn * m_blend.to());
        const float per = 1.0f / (float)n;
        for (int i = 0; i < n; i++) {
            const float t = (float)i * per;
            live[i] = live[i] * (m_dryFrom + (m_dryTo - m_dryFrom) * t) + cloud[i] * (m_wet + (wetTo - m_wet) * t);
        }
        m_wet = wetTo;
    }

    void listen(const float* live, const float* loops, int n) {
        const float feed = m_cells[kCloudFeed];
        m_listen.follow(m_holding ? kMostFeed * feed * feed : 1.0f, m_listenPole);
        if (m_listen.silent()) return;
        float power = 0.0f, bass = m_heardBass;
        if (m_listen.steady() && m_listen.to() == 1.0f) {
            for (int i = 0; i < n; i++) {
                const float in = live[i] + loops[i];
                m_heard[(size_t)((m_write + i) & (kHeard - 1))] = in;
                bass += m_bassPole * (in - bass);
                power += (in - bass) * (in - bass);
            }
        } else {
            const float from = m_listen.from(), step = m_listen.stepPer(n);
            for (int i = 0; i < n; i++) {
                float& kept = m_heard[(size_t)((m_write + i) & (kHeard - 1))];
                kept += (from + step * (float)i) * (live[i] + loops[i] - kept);
                bass += m_bassPole * (kept - bass);
                power += (kept - bass) * (kept - bass);
            }
        }
        m_heardBass = std::fabs(bass) < 1.0e-15f ? 0.0f : bass;
        m_heard[(size_t)kHeard] = m_heard[0];
        m_power[(size_t)(m_write / kStationSpan) % kPowers] = power;
        m_write = (m_write + n) & (kHeard - 1);
    }

    float heardPower() const {
        float sum = 0.0f;
        for (float p : m_power) sum += p;
        return sum / (float)kHeard;
    }

    void keepLoudness(float* cloud, int n) {
        if (!m_listen.silent() && m_write % (kHeard / 32) < n) m_heardPower = heardPower();
        float power = 0.0f;
        float once = m_cloudBass, twice = m_cloudBassAgain;
        for (int i = 0; i < n; i++) {
            once += m_bassPole * (cloud[i] - once);
            const float lighter = cloud[i] - once;
            twice += m_bassPole * (lighter - twice);
            power += lighter * lighter;
            cloud[i] = lighter - twice;
        }
        m_cloudBass = std::fabs(once) < 1.0e-15f ? 0.0f : once;
        m_cloudBassAgain = std::fabs(twice) < 1.0e-15f ? 0.0f : twice;
        m_cloudPower += (power / (float)n - m_cloudPower) * kLoudnessPerSpan;
        const float wanted = std::min(kMostMakeup, std::max(1.0f / kMostMakeup, kLoudnessWithoutBass * std::sqrt((m_heardPower + 1.0e-8f) / (m_cloudPower + 1.0e-8f))));
        const float makeup = m_makeup + (wanted - m_makeup) * kLoudnessPerSpan * 4.0f;
        const float step = (makeup - m_makeup) / (float)n;
        for (int i = 0; i < n; i++) cloud[i] *= m_makeup + step * (float)i;
        m_makeup = makeup;
    }

    int liveliestAgo() const {
        const int grain = (int)(0.12f * m_sampleRate) / kStationSpan;
        const int newest = m_write / kStationSpan - 1;
        const int reach = std::min(kPowers - 1, (int)(1.0f * m_sampleRate) / kStationSpan);
        float window = 0.0f, best = -1.0f;
        int bestAgo = grain;
        for (int ago = 0; ago < reach; ago++) {
            window += m_power[(size_t)((newest - ago) & (kPowers - 1))];
            if (ago < grain) continue;
            window -= m_power[(size_t)((newest - ago + grain) & (kPowers - 1))];
            if (window > best * 1.05f) {
                best = window;
                bestAgo = ago;
            }
        }
        return bestAgo * kStationSpan;
    }

    void renderGrains(float* out, int n) {
        const float grainSamples = m_sampleRate * kShortestGrainSeconds * std::pow(kLongestGrainSeconds / kShortestGrainSeconds, clamp01(m_cells[kCloudTime]));
        const float overlap = 3.0f + 13.0f * clamp01(m_cells[kCloudDensity]);
        const float period = grainSamples / overlap;
        const float level = kGrainLevel / std::sqrt(overlap);
        int from = 0;
        while (from < n) {
            if (m_untilNext <= 0.0f) {
                startGrain(grainSamples, level);
                m_untilNext += period * (1.0f + 0.35f * m_random.bipolar());
            }
            const int to = std::min(n, from + std::max(1, (int)std::ceil(m_untilNext)));
            for (Grain& g : m_grains) if (g.on) renderGrain(g, out + from, to - from);
            m_untilNext -= (float)(to - from);
            from = to;
        }
    }

    void startGrain(float grainSamples, float level) {
        Grain* free = nullptr;
        for (Grain& g : m_grains) if (!g.on) { free = &g; break; }
        if (!free) return;
        const float scatter = clamp01(m_cells[kCloudScatter]);
        float semis = std::round((clamp01(m_cells[kCloudPitch]) - 0.5f) * 24.0f);
        float share = 1.0f;
        if (m_random.unipolar() < 0.8f * m_cells[kCloudShimmer]) {
            const CloudScale& scale = kCloudScales[std::min(kCloudScaleCount - 1, std::max(0, (int)(m_cells[kCloudScale] * (float)kCloudScaleCount)))];
            semis += scale.semis[std::min(scale.count - 1, (int)(m_random.unipolar() * (float)scale.count))];
            share = 0.75f;
        }
        const float spray = clamp01(m_cells[kCloudSpray]);
        semis += spray * spray * m_random.bipolar();
        double speed = std::exp2((double)semis / 12.0);
        if (m_random.unipolar() < m_cells[kCloudReverse]) speed = -speed;
        const double life = std::min((double)grainSamples * (1.0 + 0.2 * (double)m_random.bipolar()), 0.4 * (double)kHeard / std::fabs(speed));
        const double reach = life * std::fabs(speed);
        const double wander = (double)m_random.bipolar() * (kLeastWanderSeconds * (double)m_sampleRate + 0.5 * (double)scatter * (double)scatter * (double)kHeard);
        const bool following = !m_listen.silent();
        const double centre = following ? 0.5 * reach + 0.1 * (double)kHeard : (double)((m_write - m_anchor) & (kHeard - 1)) - 0.5 * reach;
        double behind = std::fabs(centre + wander) + (speed < 0.0 ? -reach : 0.0);
        const double nearest = std::max(0.0, speed) * life + 256.0;
        const double farthest = (double)kHeard - life * std::max(0.0, 1.0 - speed) - 256.0;
        behind = std::min(farthest, std::max(nearest, behind));
        free->at = (double)m_write - behind;
        free->at -= std::floor(free->at / (double)kHeard) * (double)kHeard;
        free->speed = speed;
        free->left = std::max(16, (int)life);
        const float turn = kTurn / (float)free->left;
        free->cosNow = 1.0f;
        free->sinNow = 0.0f;
        free->cosStep = std::cos(turn);
        free->sinStep = std::sin(turn);
        free->level = level * share;
        free->on = true;
    }

    void renderGrain(Grain& g, float* out, int n) const {
        const int count = std::min(n, g.left);
        const float* heard = m_heard.get();
        double at = g.at;
        float c = g.cosNow, s = g.sinNow;
        const float half = 0.5f * g.level;
        for (int i = 0; i < count; i++) {
            const int whole = (int)at;
            const float a = heard[whole];
            const float value = a + (float)(at - (double)whole) * (heard[whole + 1] - a);
            out[i] += value * half * (1.0f - c);
            const float turned = c * g.cosStep - s * g.sinStep;
            s = s * g.cosStep + c * g.sinStep;
            c = turned;
            at += g.speed;
            if (at >= (double)kHeard) at -= (double)kHeard;
            else if (at < 0.0) at += (double)kHeard;
        }
        g.at = at;
        g.cosNow = c;
        g.sinNow = s;
        g.left -= count;
        g.on = g.left > 0;
    }

    static constexpr int kPowers = kHeard / kStationSpan;
    static constexpr float kTurn = 6.28318530717958647692f;
    static constexpr float kQuarterTurn = 1.57079632679489661923f;
    static constexpr float kShortestGrainSeconds = 0.035f;
    static constexpr float kLongestGrainSeconds = 0.9f;
    static constexpr double kLeastWanderSeconds = 0.012;
    static constexpr float kMostFeed = 0.6f;
    static constexpr float kGrainLevel = 1.63f;
    static constexpr float kLoudnessPerSpan = 0.003f;
    static constexpr float kMostMakeup = 3.0f;
    static constexpr float kLoudnessWithoutBass = 1.5f;
    static constexpr float kBassHz = 110.0f;

    StationCells<kCloudControls> m_cells{ kCloudControlTable };
    std::unique_ptr<float[]> m_heard;
    float m_power[(size_t)kPowers] = {};
    Grain m_grains[kGrains];
    StationNoise m_random;
    OneKnobFilter m_filter;
    BlockRamp m_blend;
    BlockRamp m_listen;
    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    float m_listenPole = 0.0f;
    float m_untilNext = 0.0f;
    float m_dryFrom = 1.0f;
    float m_dryTo = 1.0f;
    float m_wet = 0.0f;
    float m_heardPower = 0.0f;
    float m_cloudPower = 0.0f;
    float m_makeup = 1.0f;
    float m_bassPole = 0.0f;
    float m_heardBass = 0.0f;
    float m_cloudBass = 0.0f;
    float m_cloudBassAgain = 0.0f;
    int m_write = 0;
    int m_anchor = 0;
    bool m_holding = false;
};

}

#endif

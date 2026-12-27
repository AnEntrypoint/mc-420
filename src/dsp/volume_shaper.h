#ifndef ALOOP_VOLUME_SHAPER_H
#define ALOOP_VOLUME_SHAPER_H

#include "../control/volume_effects.h"
#include "volume_shapes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aloop {

struct EffectSpan {
    double from = 0.0;
    double to = 0.0;
    float edgeBeats = 0.01f;
};

struct SongBeat {
    double masterLenSamples;
    double beatLenSamples;

    EffectSpan spanEndingAt(double phase, double advance) const {
        const double laps = masterLenSamples > 0.0 ? std::floor(phase / masterLenSamples) * masterLenSamples : 0.0;
        const double to = phase - laps;
        const float edge = (float)(kEdgeSamples / beatLenSamples);
        return { (to - advance) / beatLenSamples, to / beatLenSamples, edge < volume_shapes::kLongestEdgeBeats ? edge : volume_shapes::kLongestEdgeBeats };
    }

    static double advanceBetween(double before, double now, double lap, double steady, int n) {
        double moved = now - before;
        if (moved > 0.5 * lap) moved -= lap;
        else if (moved < -0.5 * lap) moved += lap;
        return std::fabs(moved) > kFastestPlace * (double)n ? steady : moved;
    }

    static constexpr double kEdgeSamples = 144.0;
    static constexpr double kFastestPlace = 16.0;
};

class VolumeShaper {
public:
    bool resting() const { return m_resting; }

    void startWithTheNextSound() {
        m_fresh = true;
        m_resting = true;
    }

    void take(const VolumeEffects& effects, int host, bool wanted) {
        const uint32_t used = wanted ? effects.inUse(host) : 0u;
        for (int s = 0; s < kVolumeEffects; s++) m_aim[s] = used >> s & 1u ? volume_shapes::within01(effects.amount(host, s)) : 0.0f;
        if (used) m_resting = false;
    }

    [[gnu::noinline]] void levels(const EffectSpan& span, float* gain, int n) {
        if (m_fresh) std::memcpy(m_amount, m_aim, sizeof m_amount);
        const bool moves = !m_fresh && std::memcmp(m_amount, m_aim, sizeof m_amount) != 0;
        m_elsewhere = false;
        const bool jumps = moves || !carriesOn(span);
        draw(span, moves, !m_fresh && !jumps, gain, n);
        m_standsAt = span.to;
        if (!m_fresh && m_elsewhere && jumps && std::fabs(gain[0] - m_last) > kSmallestJump) {
            m_leaves = m_last;
            m_left = kJumpFrames;
        }
        m_curve = gain[n - 1];
        for (int i = 0; i < n && m_left > 0; i++, m_left--) gain[i] += (m_leaves - gain[i]) * volume_shapes::eased((float)m_left / (float)kJumpFrames);
        m_last = gain[n - 1];
        m_fresh = false;
        m_resting = m_left == 0 && m_last == 1.0f && nothingLeft();
    }

private:
    static constexpr double kNowhere = -1.0e18;
    static constexpr double kSamePlaceBars = 1.0e-5;
    static constexpr int kPointsPerEdge = 9;
    static constexpr float kSteepestPerEdge = 2.0f;
    static constexpr float kGapOfAFrame = 1.2f;
    static constexpr int kMostPoints = 8;
    static constexpr int kJumpFrames = 144;
    static constexpr float kSmallestJump = 1.0f / 512.0f;
    static constexpr float kFollowPerFrame = 1.0f / 288.0f;
    static constexpr float kArrived = 0.0005f;

    bool carriesOn(const EffectSpan& span) const {
        const double bars = (span.from - m_standsAt) / (double)volume_shapes::kBeatsPerBar;
        return std::fabs(bars - std::round(bars)) < kSamePlaceBars;
    }

    float levelAt(double point, const EffectSpan& span) const { return volume_shapes::levelOfAll(m_amount, (float)(point * m_spacing), span.edgeBeats); }

    void standAt(double index, const EffectSpan& span, float framesPerPoint) {
        if (index == m_index) return;
        if (framesPerPoint > 0.0f) follow(framesPerPoint);
        if (index == m_index - 1.0) {
            m_next = m_here;
            m_here = levelAt(index, span);
        } else {
            m_elsewhere = m_elsewhere || index != m_index + 1.0;
            m_here = index == m_index + 1.0 ? m_next : levelAt(index, span);
            const float steepest = steepestBetweenPoints(span);
            m_next = std::clamp(levelAt(index + 1.0, span), m_here - steepest, m_here + steepest);
        }
        m_index = index;
    }

    float steepestBetweenPoints(const EffectSpan& span) const { return kSteepestPerEdge * (float)(m_spacing / (double)span.edgeBeats); }

    void goOnFrom(float last, float gone, float pointsPerFrame, const EffectSpan& span) {
        const float steepest = steepestBetweenPoints(span), ahead = std::max(1.0f - gone, pointsPerFrame);
        if (std::fabs(m_here + (m_next - m_here) * gone - last) <= kGapOfAFrame * steepest * pointsPerFrame) return;
        m_next = std::clamp(m_next, last - steepest * ahead, last + steepest * ahead);
        m_here = m_next - (m_next - last) / ahead;
    }

    void draw(const EffectSpan& span, bool amountsMove, bool goesOn, float* gain, int n) {
        const double moved = span.to - span.from;
        const double spacing = std::fmax((double)span.edgeBeats / kPointsPerEdge, std::fabs(moved) / kMostPoints);
        const bool hardlyMoves = std::fabs(moved) < spacing;
        if (m_fresh || spacing != m_spacing || (amountsMove && hardlyMoves)) m_index = kNowhere;
        const float framesPerPoint = !amountsMove ? 0.0f : (hardlyMoves ? (float)n : (float)(spacing * (double)n / std::fabs(moved)));
        m_spacing = spacing;
        const double pointsPerFrame = moved / (spacing * (double)n), first = span.from / spacing + pointsPerFrame;
        for (int i = 0; i < n;) {
            const double at = first + pointsPerFrame * (double)i;
            standAt(std::floor(at), span, framesPerPoint);
            if (i == 0 && goesOn && m_elsewhere) goOnFrom(m_curve, (float)(at - m_index), (float)std::fabs(pointsPerFrame), span);
            double frames = (double)(n - i);
            if (pointsPerFrame > 0.0) frames = std::ceil((m_index + 1.0 - at) / pointsPerFrame);
            else if (pointsPerFrame < 0.0) frames = std::floor((m_index - at) / pointsPerFrame) + 1.0;
            const int end = i + (int)std::fmax(1.0, std::fmin(frames, (double)(n - i)));
            const float slope = m_next - m_here, start = m_here + slope * (float)(at - m_index), step = slope * (float)pointsPerFrame;
            for (int k = i; k < end; k++) gain[k] = start + step * (float)(k - i);
            i = end;
        }
    }

    void follow(float frames) {
        const float share = volume_shapes::within01(frames * kFollowPerFrame);
        for (int s = 0; s < kVolumeEffects; s++) {
            if (m_amount[s] == m_aim[s]) continue;
            m_amount[s] += (m_aim[s] - m_amount[s]) * share;
            if (std::fabs(m_aim[s] - m_amount[s]) < kArrived) m_amount[s] = m_aim[s];
        }
    }

    bool nothingLeft() const {
        for (int s = 0; s < kVolumeEffects; s++) if (m_amount[s] != 0.0f || m_aim[s] != 0.0f) return false;
        return true;
    }

    float m_aim[kVolumeEffects] = {};
    float m_amount[kVolumeEffects] = {};
    double m_spacing = 0.0;
    double m_index = kNowhere;
    double m_standsAt = 0.0;
    float m_here = 1.0f;
    float m_next = 1.0f;
    float m_last = 1.0f;
    float m_curve = 1.0f;
    float m_leaves = 1.0f;
    int m_left = 0;
    bool m_elsewhere = false;
    bool m_fresh = false;
    bool m_resting = true;
};

}

#endif

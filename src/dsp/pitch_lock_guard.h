#ifndef ALOOP_PITCH_LOCK_GUARD_H
#define ALOOP_PITCH_LOCK_GUARD_H

#include <math.h>

namespace aloop {

class PitchLockGuard {
public:
    struct Params {
        float jumpMaxRatio = 1.6817928f;
        int octaveConfirmBlocks = 16;
        int octaveHardConfirmBlocks = 32;
        float octaveToleranceRatio = 1.05f;
        int silenceResetBlocks = 40;
        int freshOnsetConfirmBlocks = 3;
        float freshOnsetOctaveHalfRatio = 0.70710678f;
        float knownPitchRatio = 1.05f;
        float trackerFloorHz = 60.0f;
        float trackerFloorMarginHz = 0.5f;
        float anchorSmoothCoeff = 0.5f;
        float confirmedJumpSmoothCoeff = 0.15f;
    };

    static constexpr int kKnownPitchSlots = 8;
    static constexpr float kReferenceUpdateSeconds = 64.0f / 48000.0f;

    PitchLockGuard() { refreshThresholds(); }
    explicit PitchLockGuard(const Params& p) : m_p(p) { refreshThresholds(); }

    float anchor() const { return m_anchor; }

    int warmUpdates() const { return m_t.silenceReset > m_t.octaveHardConfirm ? m_t.silenceReset : m_t.octaveHardConfirm; }

    void forgetAnchor() {
        m_anchor = 0.0f;
        m_candidate = 0.0f;
        m_streak = 0;
        m_silence = 0;
    }

    void setUpdateInterval(float seconds) {
        m_updateScale = seconds > 0.0f ? seconds / kReferenceUpdateSeconds : 1.0f;
        refreshThresholds();
    }

    float update(float rawFreq) {
        const Params& p = m_p;
        bool rawAtTrackerFloor = rawFreq > 0.0f && rawFreq < p.trackerFloorHz + p.trackerFloorMarginHz;
        if (rawAtTrackerFloor) {
            m_candidate = 0.0f;
            m_streak = 0;
        } else if (rawFreq <= 0.0f) {
            m_candidate = 0.0f;
            m_streak = 0;
            m_silence++;
            if (m_silence >= m_t.silenceReset) {
                m_anchor = 0.0f;
                m_candidate = 0.0f;
                m_streak = 0;
            }
        } else {
            m_silence = 0;
            bool freshOnset = m_anchor <= 0.0f;
            if (freshOnset) {
                bool candidatePlausible = m_candidate > 0.0f &&
                    rawFreq < m_candidate * p.jumpMaxRatio && rawFreq > m_candidate / p.jumpMaxRatio;
                if (candidatePlausible) {
                    m_streak++;
                } else {
                    m_candidate = rawFreq;
                    m_streak = 1;
                }
                int requiredStreak = m_t.freshOnsetConfirm;
                if (m_prevAnchor > 0.0f) {
                    float prevAnchorRatio = rawFreq / m_prevAnchor;
                    bool octaveJumpVsPrevAnchor =
                        prevAnchorRatio < p.freshOnsetOctaveHalfRatio ||
                        prevAnchorRatio > 1.0f / p.freshOnsetOctaveHalfRatio;
                    if (octaveJumpVsPrevAnchor && !knownPitch(rawFreq)) requiredStreak = m_t.octaveHardConfirm;
                }
                if (m_streak >= requiredStreak) {
                    m_anchor = rawFreq;
                    m_candidate = 0.0f;
                    m_streak = 0;
                    remember(rawFreq);
                }
            } else {
                bool plausibleVsAnchor = rawFreq < m_anchor * p.jumpMaxRatio && rawFreq > m_anchor / p.jumpMaxRatio;
                if (plausibleVsAnchor) {
                    const float c = m_t.anchorSmooth;
                    m_anchor = m_anchor * (1.0f - c) + rawFreq * c;
                    m_candidate = 0.0f;
                    m_streak = 0;
                    remember(rawFreq);
                } else {
                    bool candidatePlausible = m_candidate > 0.0f &&
                        rawFreq < m_candidate * p.jumpMaxRatio && rawFreq > m_candidate / p.jumpMaxRatio;
                    if (candidatePlausible) {
                        m_streak++;
                    } else {
                        m_candidate = rawFreq;
                        m_streak = 1;
                    }
                    float octaveRatioUp = rawFreq / (m_anchor * 2.0f);
                    float octaveRatioDown = rawFreq / (m_anchor * 0.5f);
                    bool octaveSuspicious =
                        (octaveRatioUp < p.octaveToleranceRatio && octaveRatioUp > 1.0f / p.octaveToleranceRatio) ||
                        (octaveRatioDown < p.octaveToleranceRatio && octaveRatioDown > 1.0f / p.octaveToleranceRatio);
                    int requiredStreak = octaveSuspicious ? m_t.octaveHardConfirm : m_t.octaveConfirm;
                    if (m_streak >= requiredStreak) {
                        const float c = m_t.confirmedJumpSmooth;
                        m_anchor = m_anchor * (1.0f - c) + rawFreq * c;
                        m_candidate = rawFreq;
                        m_streak = requiredStreak - 1;
                    }
                }
            }
        }
        if (m_anchor > 0.0f) m_prevAnchor = m_anchor;
        return m_anchor;
    }

private:
    struct ScaledThresholds {
        int silenceReset;
        int freshOnsetConfirm;
        int octaveHardConfirm;
        int octaveConfirm;
        float anchorSmooth;
        float confirmedJumpSmooth;
    };

    Params m_p;
    float m_updateScale = 1.0f;
    ScaledThresholds m_t{};

    void refreshThresholds() {
        m_t.silenceReset = updates(m_p.silenceResetBlocks);
        m_t.freshOnsetConfirm = updates(m_p.freshOnsetConfirmBlocks);
        m_t.octaveHardConfirm = updates(m_p.octaveHardConfirmBlocks);
        m_t.octaveConfirm = updates(m_p.octaveConfirmBlocks);
        m_t.anchorSmooth = coefficient(m_p.anchorSmoothCoeff);
        m_t.confirmedJumpSmooth = coefficient(m_p.confirmedJumpSmoothCoeff);
    }

    int updates(int referenceBlocks) const {
        if (m_updateScale == 1.0f) return referenceBlocks;
        int n = (int)ceilf((float)referenceBlocks / m_updateScale - 1e-4f);
        return n < 1 ? 1 : n;
    }

    float coefficient(float perReferenceBlock) const {
        if (m_updateScale == 1.0f) return perReferenceBlock;
        return 1.0f - powf(1.0f - perReferenceBlock, m_updateScale);
    }
    float m_anchor = 0.0f;
    float m_prevAnchor = 0.0f;
    float m_known[kKnownPitchSlots] = {};
    int m_knownNext = 0;
    float m_candidate = 0.0f;
    int m_streak = 0;
    int m_silence = 0;

    bool knownPitch(float hz) const {
        for (int slot = 0; slot < kKnownPitchSlots; slot++) {
            float k = m_known[slot];
            if (k <= 0.0f) continue;
            float r = hz / k;
            if (r < m_p.knownPitchRatio && r > 1.0f / m_p.knownPitchRatio) return true;
        }
        return false;
    }

    void remember(float hz) {
        if (hz <= 0.0f || knownPitch(hz)) return;
        m_known[m_knownNext] = hz;
        m_knownNext = (m_knownNext + 1) % kKnownPitchSlots;
    }
};

class OctaveRestore {
public:
    static constexpr float kSamePitchRatio = 1.05f;

    void reset() {
        m_factor = 1.0f;
        m_factorFor = 0.0f;
        m_shown = 0.0f;
    }

    float apply(float anchor, float rawFreq, int octavesLow) {
        const float lift = (float)(1 << octavesLow);
        if (anchor <= 0.0f) {
            reset();
            return anchor;
        }
        if (rawFreq > 0.0f && same(rawFreq, anchor)) {
            m_factor = lift;
            m_factorFor = anchor;
        } else if (!same(anchor, m_factorFor)) {
            m_factor = 1.0f;
            m_factorFor = anchor;
        }
        const float restored = anchor * m_factor;
        if (m_shown > 0.0f && rawFreq > 0.0f && !same(restored, m_shown) && same(lift * rawFreq, m_shown))
            return m_shown;
        m_shown = restored;
        return restored;
    }

private:
    static bool same(float a, float b) { return a < b * kSamePitchRatio && a > b / kSamePitchRatio; }

    float m_factor = 1.0f;
    float m_factorFor = 0.0f;
    float m_shown = 0.0f;
};

}

#endif

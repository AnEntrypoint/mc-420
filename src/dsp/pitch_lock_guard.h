#ifndef ALOOP_PITCH_LOCK_GUARD_H
#define ALOOP_PITCH_LOCK_GUARD_H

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

    PitchLockGuard() {}
    explicit PitchLockGuard(const Params& p) : m_p(p) {}

    float anchor() const { return m_anchor; }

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
            if (m_silence >= p.silenceResetBlocks) {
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
                int requiredStreak = p.freshOnsetConfirmBlocks;
                if (m_prevAnchor > 0.0f) {
                    float prevAnchorRatio = rawFreq / m_prevAnchor;
                    bool octaveJumpVsPrevAnchor =
                        prevAnchorRatio < p.freshOnsetOctaveHalfRatio ||
                        prevAnchorRatio > 1.0f / p.freshOnsetOctaveHalfRatio;
                    if (octaveJumpVsPrevAnchor && !knownPitch(rawFreq)) requiredStreak = p.octaveHardConfirmBlocks;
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
                    m_anchor = m_anchor * (1.0f - p.anchorSmoothCoeff) + rawFreq * p.anchorSmoothCoeff;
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
                    int requiredStreak = octaveSuspicious ? p.octaveHardConfirmBlocks : p.octaveConfirmBlocks;
                    if (m_streak >= requiredStreak) {
                        m_anchor = m_anchor * (1.0f - p.confirmedJumpSmoothCoeff) + rawFreq * p.confirmedJumpSmoothCoeff;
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
    Params m_p;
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

}

#endif

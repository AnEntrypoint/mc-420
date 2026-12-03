#ifndef VOWEL_FORMANT_H
#define VOWEL_FORMANT_H
#include <math.h>

struct LpcFormantShifter {
    static const int kOrder = 44;
    static const int kFrame = 1024;
    static const int kFrameMask = kFrame - 1;
    static const int kAnalysisHop = 2048;
    static const int kSpectrumBins = 128;
    static const int kOrderMin = 8;
    static const int kOrderPitchUnknown = 24;
    static constexpr float kOrderPeriodDivisor = 4.0f;
    static constexpr float kFundamentalProtectSpan = 2.0f;
    static constexpr float kFundamentalProtectGainDb = 1.5f;
    static constexpr float kWarpFullBelowHz = 450.0f;
    static constexpr float kWarpZeroAboveHz = 900.0f;
    static constexpr float kOctavesMax = 3.0f;
    static constexpr float kUpwardWarpKnee = 0.8f;
    static constexpr float kReflectionMagnitudeCeil = 0.985f;
    static constexpr float kPoleContraction = 0.995f;
    static constexpr float kLagWindowBandwidthHz = 120.0f;
    static constexpr float kWhiteNoiseCorrection = 1.0003f;
    static constexpr float kFrameEnergyFloor = 1.0e-9f;
    static constexpr float kResidualEnergyFloorRatio = 1.0e-7f;
    static constexpr float kSpectrumFloor = 1.0e-30f;
    static constexpr float kGainMin = 0.5f;
    static constexpr float kGainMax = 2.0f;
    static constexpr float kGainGlidePerSample = 1.0f / 240.0f;
    static constexpr float kReflectionGlidePerBlock = 0.2f;
    static const int kCoeffUpdateHopSamples = 64;
    static constexpr float kOutputMagnitudeCeil = 4.0f;
    static constexpr float kOutputSaturationKnee = 1.5f;

    struct BinTables {
        float cosLag[kSpectrumBins][kOrder + 1];
        float sinLag[kSpectrumBins][kOrder + 1];
        float trapezoid[kSpectrumBins];
        BinTables() {
            for (int i = 0; i < kSpectrumBins; i++) {
                float w = (float)M_PI * (float)i / (float)(kSpectrumBins - 1);
                for (int k = 0; k <= kOrder; k++) {
                    cosLag[i][k] = cosf(w * (float)k);
                    sinLag[i][k] = sinf(w * (float)k);
                }
                trapezoid[i] = 1.0f;
            }
            trapezoid[0] = 0.5f;
            trapezoid[kSpectrumBins - 1] = 0.5f;
        }
    };
    static const BinTables& binTables() { static BinTables t; return t; }

    LpcFormantShifter(float sampleRate = 48000.0f) {
        binTables();
        for (int n = 0; n < kFrame; n++)
            m_analysisWindow[n] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)n / (float)kFrame);
        m_sampleRate = sampleRate;
        for (int k = 0; k <= kOrder; k++) {
            float w = 2.0f * (float)M_PI * kLagWindowBandwidthHz * (float)k / sampleRate;
            m_lagWindow[k] = expf(-0.5f * w * w);
        }
        float g = kPoleContraction;
        for (int i = 0; i < kOrder; i++) { m_contraction[i] = g; g *= kPoleContraction; }
        reset();
    }

    void reset() {
        for (int i = 0; i < kFrame; i++) m_history[i] = 0.0f;
        m_historyWrite = 0;
        m_sinceAnalysis = kAnalysisHop;
        m_analysisPhaseApplied = false;
        m_samplesSinceCoeffUpdate = 0;
        m_haveEnvelope = false;
        for (int i = 0; i < kOrder; i++) {
            m_reflSourceTarget[i] = 0.0f; m_reflShiftedTarget[i] = 0.0f;
            m_reflSourceNow[i] = 0.0f;    m_reflShiftedNow[i] = 0.0f;
            m_whitenCoeff[i] = 0.0f;      m_recolorCoeff[i] = 0.0f;
        }
        resetFilterState();
        m_gainTarget = 1.0f;
        m_gainNow = 1.0f;
        m_octaves = 0.0f;
        m_outputPeriodSamples = -1.0f;
        m_analysisOrder = kOrderPitchUnknown;
    }

    int orderForOutputPeriod() const {
        int order = kOrderPitchUnknown;
        if (m_outputPeriodSamples > 0.0f) {
            order = (int)(m_outputPeriodSamples / kOrderPeriodDivisor);
            if (order > kOrder) order = kOrder;
        }
        if (order < kOrderMin) order = kOrderMin;
        return order;
    }

    void resetFilterState() {
        for (int i = 0; i < 2 * kOrder; i++) { m_whitenState[i] = 0.0f; m_recolorState[i] = 0.0f; }
        m_statePos = 0;
    }

    void setAnalysisPhase(int voiceIndex, int voiceCount) {
        if (voiceCount < 1) voiceCount = 1;
        m_analysisPhase = (voiceIndex * kAnalysisHop) / voiceCount;
    }

    void setOutputPeriodSamples(float samples) { m_outputPeriodSamples = samples; }

    void setFormantOctaves(float octaves) {
        if (octaves > kOctavesMax) octaves = kOctavesMax;
        else if (octaves < -kOctavesMax) octaves = -kOctavesMax;
        m_octaves = octaves;
    }

    void beginBlock(int blockSamples = kCoeffUpdateHopSamples) {
        if (m_sinceAnalysis >= kAnalysisHop) {
            m_sinceAnalysis = m_analysisPhaseApplied ? 0 : m_analysisPhase;
            m_analysisPhaseApplied = true;
            estimateEnvelopes();
        }
        m_samplesSinceCoeffUpdate += blockSamples;
        if (m_samplesSinceCoeffUpdate < kCoeffUpdateHopSamples) return;
        int steps = m_samplesSinceCoeffUpdate / kCoeffUpdateHopSamples;
        m_samplesSinceCoeffUpdate -= steps * kCoeffUpdateHopSamples;
        float glide = 1.0f - powf(1.0f - kReflectionGlidePerBlock, (float)steps);
        for (int i = 0; i < kOrder; i++) {
            m_reflSourceNow[i]  += (m_reflSourceTarget[i]  - m_reflSourceNow[i])  * glide;
            m_reflShiftedNow[i] += (m_reflShiftedTarget[i] - m_reflShiftedNow[i]) * glide;
        }
        reflectionToDirect(m_reflSourceNow, m_contraction, m_whitenCoeff);
        reflectionToDirect(m_reflShiftedNow, m_contraction, m_recolorCoeff);
        m_whitenTaps = activeTaps(m_whitenCoeff);
        m_recolorTaps = activeTaps(m_recolorCoeff);
    }

    inline void observe(float x) {
        m_history[m_historyWrite] = x;
        m_historyWrite = (m_historyWrite + 1) & kFrameMask;
        if (m_sinceAnalysis < kAnalysisHop) m_sinceAnalysis++;
    }

    inline float process(float x) {
        observe(x);
        if (!m_haveEnvelope) return x;

        const float* whiten = m_whitenState + m_statePos;
        const float* recolor = m_recolorState + m_statePos;
        float residual = x;
        for (int j = 0; j < m_whitenTaps; j++) residual -= m_whitenCoeff[j] * whiten[j];
        m_statePos = m_statePos == 0 ? kOrder - 1 : m_statePos - 1;
        m_whitenState[m_statePos] = x;
        m_whitenState[m_statePos + kOrder] = x;

        m_gainNow += (m_gainTarget - m_gainNow) * kGainGlidePerSample;
        float y = residual * m_gainNow;
        for (int j = 0; j < m_recolorTaps; j++) y += m_recolorCoeff[j] * recolor[j];

        if (y != y) { resetFilterState(); return x; }
        if (y > kOutputSaturationKnee || y < -kOutputSaturationKnee) {
            const float span = kOutputMagnitudeCeil - kOutputSaturationKnee;
            const float sign = (y > 0.0f) ? 1.0f : -1.0f;
            const float over = fabsf(y) - kOutputSaturationKnee;
            y = sign * (kOutputSaturationKnee + span * tanhf(over / span));
        }
        m_recolorState[m_statePos] = y;
        m_recolorState[m_statePos + kOrder] = y;
        return y;
    }

    bool envelopeReady() const { return m_haveEnvelope; }
    float gainNow() const { return m_gainNow; }
    int analysisOrderNow() const { return m_analysisOrder; }
    float warpTaperNow() const { return m_warpTaper; }
    float reflectionPeak() const {
        float p = 0.0f;
        for (int i = 0; i < kOrder; i++) {
            float a = fabsf(m_reflSourceNow[i]);  if (a > p) p = a;
            float b = fabsf(m_reflShiftedNow[i]); if (b > p) p = b;
        }
        return p;
    }

private:
    static bool levinson(const float* r, int order, float* reflection, float* direct, float& residualEnergy) {
        float a[kOrder];
        for (int i = 0; i < kOrder; i++) a[i] = 0.0f;
        for (int i = 0; i < kOrder; i++) reflection[i] = 0.0f;
        float energy = r[0];
        if (!(energy > 0.0f)) return false;
        const float energyFloor = r[0] * kResidualEnergyFloorRatio;
        for (int i = 0; i < order; i++) {
            float acc = r[i + 1];
            for (int j = 0; j < i; j++) acc -= a[j] * r[i - j];
            float k = acc / energy;
            if (k != k) return false;
            if (k > kReflectionMagnitudeCeil) k = kReflectionMagnitudeCeil;
            else if (k < -kReflectionMagnitudeCeil) k = -kReflectionMagnitudeCeil;
            float previous[kOrder];
            for (int j = 0; j < i; j++) previous[j] = a[j];
            for (int j = 0; j < i; j++) a[j] = previous[j] - k * previous[i - 1 - j];
            a[i] = k;
            reflection[i] = k;
            energy *= (1.0f - k * k);
            if (energy < energyFloor) energy = energyFloor;
        }
        if (direct) for (int i = 0; i < kOrder; i++) direct[i] = a[i];
        residualEnergy = energy;
        return true;
    }

    static int activeTaps(const float* direct) {
        int n = kOrder;
        while (n > 0 && direct[n - 1] == 0.0f) n--;
        return n;
    }

    static void reflectionToDirect(const float* reflection, const float* contraction, float* direct) {
        float scratch[kOrder];
        for (int i = 0; i < kOrder; i++) direct[i] = 0.0f;
        int used = activeTaps(reflection);
        for (int i = 0; i < used; i++) {
            float k = reflection[i];
            for (int j = 0; j < i; j++) scratch[j] = direct[j] - k * direct[i - 1 - j];
            for (int j = 0; j < i; j++) direct[j] = scratch[j];
            direct[i] = k;
        }
        for (int i = 0; i < kOrder; i++) direct[i] *= contraction[i];
    }

    float warpTaperForOutputPitch() const {
        if (!(m_outputPeriodSamples > 0.0f)) return 1.0f;
        float outputHz = m_sampleRate / m_outputPeriodSamples;
        if (outputHz <= kWarpFullBelowHz) return 1.0f;
        if (outputHz >= kWarpZeroAboveHz) return 0.0f;
        return (kWarpZeroAboveHz - outputHz) / (kWarpZeroAboveHz - kWarpFullBelowHz);
    }

    void holdFundamentalLevel(const float* sourcePower, float* shiftedPower) const {
        if (!(m_outputPeriodSamples > 0.0f)) return;
        float fundamentalBin = (float)(kSpectrumBins - 1) * 2.0f / m_outputPeriodSamples;
        int protect = (int)(fundamentalBin * kFundamentalProtectSpan) + 1;
        if (protect > kSpectrumBins) protect = kSpectrumBins;
        const float ceilRatio = powf(10.0f, kFundamentalProtectGainDb / 10.0f);
        const float floorRatio = 1.0f / ceilRatio;
        for (int i = 0; i < protect; i++) {
            float lo = sourcePower[i] * floorRatio;
            float hi = sourcePower[i] * ceilRatio;
            if (shiftedPower[i] < lo) shiftedPower[i] = lo;
            else if (shiftedPower[i] > hi) shiftedPower[i] = hi;
        }
    }

    void estimateEnvelopes() {
        float frame[kFrame];
        int oldest = m_historyWrite;
        for (int n = 0; n < kFrame; n++)
            frame[n] = m_history[(oldest + n) & kFrameMask] * m_analysisWindow[n];

        m_analysisOrder = orderForOutputPeriod();
        const int order = m_analysisOrder;

        float r[kOrder + 1];
        for (int k = 0; k <= order; k++) {
            float acc = 0.0f;
            for (int n = k; n < kFrame; n++) acc += frame[n] * frame[n - k];
            r[k] = acc;
        }
        if (!(r[0] > kFrameEnergyFloor)) return;
        for (int k = 1; k <= order; k++) r[k] *= m_lagWindow[k];
        r[0] *= kWhiteNoiseCorrection;

        float reflSource[kOrder];
        float directSource[kOrder];
        float energySource;
        if (!levinson(r, order, reflSource, directSource, energySource)) return;

        const BinTables& tb = binTables();
        float modelPower[kSpectrumBins];
        for (int i = 0; i < kSpectrumBins; i++) {
            float re = 1.0f, im = 0.0f;
            for (int k = 0; k < kOrder; k++) {
                re -= directSource[k] * tb.cosLag[i][k + 1];
                im += directSource[k] * tb.sinLag[i][k + 1];
            }
            modelPower[i] = energySource / (re * re + im * im + kSpectrumFloor);
        }

        m_warpTaper = warpTaperForOutputPitch();
        float warpOct = m_octaves * m_warpTaper;
        if (warpOct > 0.0f) warpOct = kUpwardWarpKnee * tanhf(warpOct / kUpwardWarpKnee);
        float alpha = powf(2.0f, warpOct);
        float shiftedPower[kSpectrumBins];
        for (int i = 0; i < kSpectrumBins; i++) {
            float src = (float)i / alpha;
            if (src >= (float)(kSpectrumBins - 1)) { shiftedPower[i] = modelPower[kSpectrumBins - 1]; continue; }
            int lo = (int)src;
            float frac = src - (float)lo;
            shiftedPower[i] = modelPower[lo] * (1.0f - frac) + modelPower[lo + 1] * frac;
        }

        holdFundamentalLevel(modelPower, shiftedPower);

        float shiftedAuto[kOrder + 1];
        const float binScale = 1.0f / (float)(kSpectrumBins - 1);
        for (int k = 0; k <= order; k++) {
            float acc = 0.0f;
            for (int i = 0; i < kSpectrumBins; i++)
                acc += shiftedPower[i] * tb.trapezoid[i] * tb.cosLag[i][k];
            shiftedAuto[k] = acc * binScale;
        }
        if (!(shiftedAuto[0] > 0.0f)) return;
        for (int k = 1; k <= order; k++) shiftedAuto[k] *= m_lagWindow[k];
        shiftedAuto[0] *= kWhiteNoiseCorrection;

        float reflShifted[kOrder];
        float energyShifted;
        if (!levinson(shiftedAuto, order, reflShifted, nullptr, energyShifted)) return;

        float gain = sqrtf(energyShifted / energySource);
        if (!(gain > kGainMin)) gain = kGainMin;
        else if (gain > kGainMax) gain = kGainMax;

        for (int i = 0; i < kOrder; i++) {
            m_reflSourceTarget[i] = reflSource[i];
            m_reflShiftedTarget[i] = reflShifted[i];
        }
        m_gainTarget = gain;
        m_haveEnvelope = true;
    }

    float m_analysisWindow[kFrame];
    float m_lagWindow[kOrder + 1];
    float m_contraction[kOrder];
    float m_history[kFrame];
    int   m_historyWrite;
    int   m_sinceAnalysis;
    int   m_samplesSinceCoeffUpdate;
    int   m_analysisPhase = 0;
    bool  m_analysisPhaseApplied;
    bool  m_haveEnvelope;
    float m_reflSourceTarget[kOrder], m_reflShiftedTarget[kOrder];
    float m_reflSourceNow[kOrder], m_reflShiftedNow[kOrder];
    float m_whitenCoeff[kOrder], m_recolorCoeff[kOrder];
    float m_whitenState[2 * kOrder], m_recolorState[2 * kOrder];
    int   m_statePos = 0;
    int   m_whitenTaps = kOrder, m_recolorTaps = kOrder;
    float m_gainTarget, m_gainNow;
    float m_octaves;
    float m_outputPeriodSamples;
    float m_sampleRate = 48000.0f;
    float m_warpTaper = 1.0f;
    int   m_analysisOrder;
};

struct SibilanceDetector {
    float hpState = 0.0f;
    float xPrev = 0.0f;
    float envBroad = 0.0f;
    float envHf = 0.0f;
    float unpitchedGate = 0.0f;
    static constexpr float kHpPole = 0.5925f;
    static constexpr float kHpGain = (1.0f + kHpPole) * 0.5f;
    static constexpr float kBroadTc = 1.0f / 400.0f;
    static constexpr float kHfTc = 1.0f / 120.0f;
    static constexpr float kRatioFloor = 0.45f;
    static constexpr float kRatioSpan = 0.35f;
    static constexpr float kUnpitchedGateTc = 1.0f / 240.0f;

    inline float update(float x, bool pitchTrackerLocked) {
        float hp = kHpPole * hpState + kHpGain * (x - xPrev);
        hpState = hp;
        xPrev = x;
        float ax = fabsf(x);
        float ahp = fabsf(hp);
        envBroad += (ax - envBroad) * kBroadTc;
        envHf += (ahp - envHf) * kHfTc;
        float unpitchedTarget = pitchTrackerLocked ? 0.0f : 1.0f;
        unpitchedGate += (unpitchedTarget - unpitchedGate) * kUnpitchedGateTc;
        if (envBroad < 1e-6f) return 0.0f;
        float ratio = envHf / envBroad;
        float amt = (ratio - kRatioFloor) / kRatioSpan;
        if (amt < 0.0f) amt = 0.0f;
        if (amt > 1.0f) amt = 1.0f;
        return amt * unpitchedGate;
    }
};

#endif

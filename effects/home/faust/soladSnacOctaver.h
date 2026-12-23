#pragma once

#include <math.h>
#include <stdint.h>
#include <vector>
#include "grainFormant.h"
#include "snacPeriodTracker.h"

#ifndef SOLAD_M_PI
#define SOLAD_M_PI 3.14159265358979323846f
#endif

static const int kSoladRingSamples = 32768;
static const uint32_t kSoladRingMask = (uint32_t)kSoladRingSamples - 1u;

struct SoladOwnRing {
    static const bool kShared = false;
    float samples[kSoladRingSamples];
    uint32_t slot(uint32_t engineIndex) const { return engineIndex & kSoladRingMask; }
    void put(uint32_t engineIndex, float x) { samples[engineIndex & kSoladRingMask] = x; }
    void clear() { for (int i = 0; i < kSoladRingSamples; i++) samples[i] = 0.0f; }
    void follow(uint32_t, int) {}
};

struct SoladSharedRing {
    static const bool kShared = true;
    const float* samples = nullptr;
    const uint32_t* cursor = nullptr;
    uint32_t offset = 0;
    uint32_t slot(uint32_t engineIndex) const { return (engineIndex + offset) & kSoladRingMask; }
    void put(uint32_t, float) {}
    void clear() {}
    void follow(uint32_t engineIndex, int) { offset = *cursor - engineIndex; }
};

struct SoladSincTable {
    static const int kPhases = 256;
    static const int kTaps = 16;
    static float table[kPhases][kTaps];
    static bool ready;
    static void init() {
        if (ready) return;
        for (int p = 0; p < kPhases; p++) {
            double frac = (double)p / (double)kPhases;
            double sum = 0.0;
            double tmp[kTaps];
            for (int k = 0; k < kTaps; k++) {
                double x = (double)(k - kTaps / 2 + 1) - frac;
                double s = (x < 1e-9 && x > -1e-9) ? 1.0
                         : sin(SOLAD_M_PI * x) / (SOLAD_M_PI * x);
                double w = 0.5 - 0.5 * cos(2.0 * SOLAD_M_PI * ((double)k + frac)
                                           / (double)(kTaps - 1));
                tmp[k] = s * w;
                sum += tmp[k];
            }
            double inv = (fabs(sum) > 1e-9) ? 1.0 / sum : 1.0;
            for (int k = 0; k < kTaps; k++)
                table[p][k] = (float)(tmp[k] * inv);
        }
        ready = true;
    }
};

inline float SoladSincTable::table[SoladSincTable::kPhases][SoladSincTable::kTaps] = {};
inline bool  SoladSincTable::ready = false;

template <class Ring>
class SoladSnacEngine {
public:
    SoladSnacEngine() { reset(); }

    void reset() {
        SoladSincTable::init();
        m_ring.clear();
        m_formantDepth = 0.0f;
        m_wr = (uint32_t)m_initialReadOffset;
        m_rdA = 0.0;
        m_rdB = 0.0;
        m_useA = true;
        m_xfadeRemain = 0;
        m_xfadeLen = 0;
        m_scale = 1.0f;
        m_targetScale = 1.0f;
        if (!m_snacShared) m_ownSnac.reset();
        m_lastGoodPeriodF = 256.0f;
        m_haveGoodPeriod = false;
        m_spliceCooldown = 0;
        m_clampCount = 0;
        m_gapMin = 1 << 30;
        m_gapMax = -1;
        m_warmup = SNAC_WIN;
        m_envSlow = 0.0f;
        m_envFast = 0.0f;
        m_transCool = 0;
        m_transientHold = 0;
    }

    void setPitchScale(float s) { m_targetScale = s; }

    void reengage() {
        m_rdA = (double)((int64_t)m_wr - m_initialReadOffset);
        m_rdB = (double)((int64_t)m_wr - m_initialReadOffset);
        m_useA = true;
        m_xfadeRemain = 0;
        m_xfadeLen = 0;
        m_scale = m_targetScale;
        if (m_snacShared) {
            m_lastGoodPeriodF = m_snac->m_periodValid ? m_snac->m_periodF
                                                      : kReengageSeedPeriod;
        } else {
            m_ownSnac.m_periodValid = false;
            m_lastGoodPeriodF = kReengageSeedPeriod;
        }
        m_haveGoodPeriod = true;
        m_spliceCooldown = 0;
        if (!Ring::kShared) {
            m_grainFormant.reset();
            m_grainFormant.setFormantFactor(powf(2.0f, m_formantDepth));
        }
    }

    void attachSharedRing(const float* samples, const uint32_t* cursor) {
        m_ring.samples = samples;
        m_ring.cursor = cursor;
    }

    void primeHistory(const float* recent, int n) {
        for (int i = 0; i < n; i++) {
            const float x = recent[i];
            m_ring.put(m_wr, x);
            m_wr++;
            if (!Ring::kShared) m_grainFormant.write(x);
            if (!m_snacShared) m_ownSnac.write(x);
            const float ax = fabsf(x);
            m_envSlow += (ax - m_envSlow) * ENV_SLOW_TC;
            m_envFast += (ax - m_envFast) * ENV_FAST_TC;
            m_envFastPrev = m_envFast;
        }
        m_warmup = m_warmup > n ? m_warmup - n : 0;
        m_wholeHistory = n < DL ? n : DL;
    }

    void setInitialReadOffset(int samples) {
        if (samples < 32) samples = 32;
        if (samples > DL - 64) samples = DL - 64;
        m_initialReadOffset = samples;
    }
    int  getInitialReadOffset() const { return m_initialReadOffset; }

    void setRespliceFrac(float f) { if(f<0.25f)f=0.25f; if(f>128.0f)f=128.0f; m_respliceFrac = f; }
    void setXfadeScale(float s) {
        if (s < 0.25f) s = 0.25f;
        if (s > 4.0f) s = 4.0f;
        m_xfadeScale = s;
    }

    void setFidelityThresh(float f) { m_ownSnac.setFidelityThresh(f); }

    void setSpliceSnap(bool on) { m_spliceSnap = on; }

    void setSpliceMatch(bool on) { m_spliceMatch = on; }

    void setDriftLowBand(int samples) {
        if (samples < 1) samples = 1;
        if (samples > DL / 4) samples = DL / 4;
        m_driftLowBand = samples;
    }

    void setDriftHighHead(int samples) {
        if (samples < 16) samples = 16;
        if (samples > DL / 2) samples = DL / 2;
        m_driftHighHead = samples;
    }

    void setFormantDepth(float d) {
        m_formantDepth = d;
        m_grainFormant.setFormantFactor(powf(2.0f, d));
        float a = d < 0 ? -d : d;
        if (a <= kFormantDeadbandSetter) m_grainMixTarget = 0.0f;
        else           m_grainMixTarget = kFormantMixCap * (a - kFormantDeadbandSetter) / (1.0f - kFormantDeadbandSetter);
    }

    void processBlock(const float* in, float* out, int n) {
        m_ring.follow(m_wr, n);
        for (int i = 0; i < n; i++) {
            float xWarped = in[i];

            float x = xWarped;
            m_ring.put(m_wr, x);
            m_wr++;
            if (!Ring::kShared) m_grainFormant.write(x);

            if (!m_snacShared) {
                m_ownSnac.write(x);
                if (i == 0) m_ownSnac.stepSchedule(n);
            }

            float ax = fabsf(x);
            m_envSlow += (ax - m_envSlow) * ENV_SLOW_TC;
            m_envFast += (ax - m_envFast) * ENV_FAST_TC;
            float envDeriv = m_envFast - m_envFastPrev;
            m_envFastPrev = m_envFast;
            bool transient = false;
            if (m_transCool > 0) m_transCool--;
            else if (m_envFast > m_envSlow * 3.0f
                     && m_envFast > 0.05f
                     && envDeriv > 0.005f) {
                transient = true;
                m_transCool = TRANS_REFRACTORY;
            }
            if (transient) m_transientHold = (int)(m_lastGoodPeriodF > 0.0f
                                                   ? m_lastGoodPeriodF * 2.0f : 512.0f);
            if (m_transientHold > 0) m_transientHold--;

            if (m_targetScale == 1.0f) {
                m_scale = 1.0f;
            } else {
                m_scale += (m_targetScale - m_scale) * kFormantGlideInvSamples;
            }

            if (m_warmup > 0) {
                m_warmup--;
                out[i] = 0.0f;
                m_rdA = (double)(m_wr - m_initialReadOffset);
                m_rdB = (double)(m_wr - m_initialReadOffset);
                continue;
            }

            double &rdActive  = m_useA ? m_rdA : m_rdB;

            if (m_snac->m_periodValid && m_snac->m_periodF >= (float)MIN_PERIOD) {
                m_lastGoodPeriodF = m_snac->m_periodF;
                m_haveGoodPeriod = true;
            }
            double targetLag = upshiftTargetLag();
            double gap = (double)m_wr - rdActive;
            if (gap < (double)m_gapMin) m_gapMin = (int)gap;
            if (gap > (double)m_gapMax) m_gapMax = (int)gap;
            double driftFromTarget = gap - targetLag;
            if (m_spliceCooldown > 0) m_spliceCooldown--;
            if (m_haveGoodPeriod) {
                double per = (double)m_lastGoodPeriodF;
                double trigger = per * m_respliceFrac;
                bool driftedPastTrigger = driftFromTarget > trigger
                                          || driftFromTarget < -trigger;
                if (driftedPastTrigger && m_envSlow > 0.003f
                    && m_xfadeRemain == 0 && m_spliceCooldown == 0
                    && m_transientHold == 0) {
                    m_spliceCooldown = spliceCooldownSamples(per);
                    triggerSpliceByPeriod(per, driftFromTarget, targetLag);
                }
            }
            bool quiet = m_envSlow < 0.004f;
            if (gap > (double)(DL - 64) || gap < (double)(SINC_HALF + 2)) {
                if (quiet) {
                    double safe = (double)m_wr - targetLag;
                    m_rdA = safe; m_rdB = safe;
                } else {
                    m_emergencyCount++;
                    triggerSplice(false);
                }
            }
            m_gapBias = 0.0;

            float y;
            if (m_xfadeRemain > 0 && m_xfadeLen > 0) {
                float yA = readSinc(m_rdA);
                float yB = readSinc(m_rdB);
                float w = (float)m_xfadeRemain / (float)m_xfadeLen;
                float wActive  = 1.0f - w;
                float wPassive = w;
                y = m_useA ? (yA * wActive + yB * wPassive)
                           : (yB * wActive + yA * wPassive);
            } else {
                y = readSinc(m_useA ? m_rdA : m_rdB) + 0.0f;
            }
            out[i] = Ring::kShared ? y : withGrainFormant(y);

            double adv = (double)m_scale + m_gapBias;
            m_rdA += adv;
            m_rdB += adv;
            const double maxRd = (double)m_wr - (double)(SINC_HALF + 2);
            if (m_rdA > maxRd) { m_rdA = maxRd; m_clampCount++; }
            if (m_rdB > maxRd) { m_rdB = maxRd; m_clampCount++; }
            if (m_xfadeRemain > 0) m_xfadeRemain--;
            m_effContAccum += adv;
            m_effSamples++;
        }
        if (m_wholeHistory < DL) m_wholeHistory = m_wholeHistory + n < DL ? m_wholeHistory + n : DL;
    }

    static void run(const std::vector<float>& in, std::vector<float>& out,
                    int sr, float scale, float formantDepth = 0.0f) {
        SoladSnacEngine e;
        e.setPitchScale(scale);
        e.setFormantDepth(formantDepth);
        out.assign(in.size(), 0.0f);
        const int CHUNK = 64;
        for (size_t i = 0; i < in.size(); i += CHUNK) {
            size_t left = in.size() - i;
            int n = (int)(left < (size_t)CHUNK ? left : (size_t)CHUNK);
            e.processBlock(&in[i], &out[i], n);
        }
    }

private:
    float withGrainFormant(float y) {
        if (m_haveGoodPeriod) {
            m_grainFormant.setScale(m_scale);
            m_grainFormant.setInputPeriod((double)m_lastGoodPeriodF);
        }
        bool grainAudible = m_formantDepth != 0.0f
                            || m_grainMix > kGrainBypassFloor;
        float gOut;
        if (grainAudible) {
            gOut = m_grainFormant.read();
        } else {
            gOut = 0.0f;
            m_grainFormant.suspend();
        }
        float fmNow = m_grainFormant.factorNow();
        if (!(fmNow == m_octFmKey)) {
            m_octFmKey = fmNow;
            m_octFmVal = fmNow > 0.0f ? log2f(fmNow) : 0.0f;
        }
        if (!(m_scale == m_octScaleKey)) {
            m_octScaleKey = m_scale;
            m_octScaleVal = m_scale > 0.0f ? log2f(m_scale) : 0.0f;
        }
        float octNow = m_octFmVal;
        float octScale = m_octScaleVal;
        float octWanted = octNow - octScale;
        float dev = octNow < 0.0f ? -octNow : octNow;
        float octWantedAbs = octWanted < 0.0f ? -octWanted : octWanted;
        if (octWantedAbs < dev) dev = octWantedAbs;
        float mixTgt = dev <= kFormantDeadbandBlock
                       ? 0.0f
                       : (kFormantMixCap * (dev - kFormantDeadbandBlock) / (1.0f - kFormantDeadbandBlock));
        if (mixTgt > kFormantMixCap) mixTgt = kFormantMixCap;
        m_grainMixTarget = mixTgt;
        m_grainMix += (mixTgt - m_grainMix) * kFormantGlideInvSamples;
        float mix = m_grainMix;
        float dryGain = 1.0f - mix;
        if (!(mix == m_normKey)) {
            m_normKey = mix;
            m_normVal = 1.0f / sqrtf(dryGain * dryGain + mix * mix);
        }
        float norm = m_normVal;
        return (y * dryGain + gOut * mix) * norm;
    }

    static const int DL = kSoladRingSamples;
    static const int MASK = DL - 1;
    static const int SINC_TAPS = SoladSincTable::kTaps;
    static const int SINC_HALF = SINC_TAPS / 2;
    static const int INITIAL_READ_OFFSET_DEFAULT = 64;
    static const int SNAC_WIN = SnacPeriodTracker::SNAC_WIN;
    static const int MIN_PERIOD = SnacPeriodTracker::MIN_PERIOD;
    static const int RESPLICE_GAP = 4096;
    static const int TRANS_REFRACTORY = 14400;
    static constexpr float ENV_SLOW_TC = 1.0f / 4800.0f;
    static constexpr float ENV_FAST_TC = 1.0f / 48.0f;
    static constexpr float kReengageSeedPeriod = 600.0f;
    static constexpr float kFormantGlideInvSamples = 1.0f / 480.0f;
    static constexpr float kFormantDeadbandSetter = 0.35f;
    static constexpr float kFormantDeadbandBlock = 0.04f;
    static constexpr float kFormantMixCap = 0.6f;
    static constexpr double kSpliceCooldownFrac = 0.9;
    static constexpr double kSpliceCooldownMinRate = 1.0;
    static constexpr double kSpliceCooldownFloor = 1.0;
    static constexpr double kUpshiftLagPeriods = 1.5;
    static constexpr float kFineAlignMinGain = 0.003f;
    static constexpr float kGrainBypassFloor = 1.0e-4f;

    Ring     m_ring;
    float    m_formantDepth = 0.0f;
    int      m_initialReadOffset = INITIAL_READ_OFFSET_DEFAULT;
    float    m_xfadeScale = 1.0f;
    float    m_respliceFrac = 1.0f;
    GrainFormant m_grainFormant;
    float  m_grainMix = 0.0f;
    float  m_grainMixTarget = 0.0f;
    bool     m_spliceSnap = true;
    bool     m_spliceMatch = true;
    int      m_driftLowBand = 8;
    int      m_driftHighHead = 256;
    uint32_t m_wr = INITIAL_READ_OFFSET_DEFAULT;
    double   m_rdA = 0.0;
    double   m_rdB = 0.0;
    double   m_gapBias = 0.0;
    int      m_gapMin = 1 << 30;
    int      m_gapMax = -1;
    bool     m_useA = true;
    int      m_xfadeRemain = 0;
    int      m_xfadeLen = 0;
    float    m_scale = 1.0f;
    float    m_octFmKey = NAN;
    float    m_octFmVal = 0.0f;
    float    m_octScaleKey = NAN;
    float    m_octScaleVal = 0.0f;
    float    m_normKey = NAN;
    float    m_normVal = 1.0f;
    float    m_targetScale = 1.0f;
    float    m_lastGoodPeriodF = 256.0f;
    bool     m_haveGoodPeriod = false;
    unsigned m_emergencyCount = 0;
    unsigned m_clampCount = 0;
    int      m_spliceCooldown = 0;
    int      m_wholeHistory = DL;
public:
    unsigned m_spliceCount = 0;
    int      gapNow() const { return (int)((double)m_wr - (m_useA ? m_rdA : m_rdB)); }
    unsigned emergencyCount() const { return m_emergencyCount; }
    unsigned clampCount() const { return m_clampCount; }
    int      gapMinSeen() const { return m_gapMin; }
    int      gapMaxSeen() const { return m_gapMax; }
    float    dbgPeakVal() const { return m_snac->m_dbgPeakVal; }
    int      dbgPeakTau() const { return m_snac->m_dbgPeakTau; }
    double   m_effContAccum = 0.0;
    double   m_spliceJumpAccum = 0.0;
    unsigned m_effSamples = 0;
    float effRateNow() {
        float r = (m_effSamples > 0)
                  ? (float)(m_effContAccum / (double)m_effSamples)
                  : 0.0f;
        m_effContAccum = 0.0; m_spliceJumpAccum = 0.0; m_effSamples = 0;
        return r;
    }
    double   m_splicePhaseErrAccum = 0.0;
    unsigned m_splicePhaseN = 0;
    float splicePhaseErrNow() {
        float e = (m_splicePhaseN > 0)
                  ? (float)(m_splicePhaseErrAccum / (double)m_splicePhaseN)
                  : 0.0f;
        m_splicePhaseErrAccum = 0.0; m_splicePhaseN = 0;
        return e;
    }
    float grainMixNow()    const { return m_grainMix; }
    float grainMixTargetNow() const { return m_grainMixTarget; }
    float grainFactorNow() const { return m_grainFormant.factorNow(); }
    float grainTargetFactorNow() const { return m_grainFormant.targetFactorNow(); }
    float formantDepthRawNow() const { return m_formantDepth; }
    void setGrainFactorDirect(float f) { m_grainFormant.setFormantFactor(f); }
    void setGrainMixDirect(float m) { if(m<0)m=0; if(m>1)m=1; m_grainMixTarget = m; }
    float    scaleNow()  const { return m_scale; }
    int      periodNow() const { return m_snac->m_period; }
    bool     periodOk()  const { return m_snac->m_periodValid; }
    void attachSharedTracker(SnacPeriodTracker* t) {
        m_snac = t ? t : &m_ownSnac;
        m_snacShared = (t != nullptr);
    }
private:
    int      m_warmup = SNAC_WIN;
    float    m_envSlow = 0.0f;
    float    m_envFast = 0.0f;
    float    m_envFastPrev = 0.0f;
    int      m_transCool = 0;
    int      m_transientHold = 0;
    SnacPeriodTracker  m_ownSnac;
    SnacPeriodTracker* m_snac = &m_ownSnac;
    bool     m_snacShared = false;

    static const int SINC_PHASES = SoladSincTable::kPhases;

    inline float readSinc(double pos) const {
        int base = (int)pos;
        if (pos < 0) base = (int)pos - 1;
        double frac = pos - (double)base;
        int p = (int)(frac * SINC_PHASES);
        if (p < 0) p = 0;
        if (p >= SINC_PHASES) p = SINC_PHASES - 1;
        const float* coef = SoladSincTable::table[p];
        const uint32_t first = m_ring.slot((uint32_t)(base - SINC_HALF + 1));
        float v = 0;
        if (first + SINC_TAPS <= (uint32_t)DL) {
            v = aloopDot(m_ring.samples + first, coef, SINC_TAPS);
        } else {
            for (int k = 0; k < SINC_TAPS; k++) v += m_ring.samples[(first + (uint32_t)k) & MASK] * coef[k];
        }
        return v;
    }

    inline float readLinear(double pos) const {
        double fl = floor(pos);
        uint32_t i = (uint32_t)(int64_t)fl;
        float f = (float)(pos - fl);
        float a = m_ring.samples[m_ring.slot(i)], b = m_ring.samples[m_ring.slot(i + 1)];
        return a + (b - a) * f;
    }

    float spliceSimilarity(double activePos, double trialPos, int points, double stride) const {
        double sab = 0.0, saa = 0.0, sbb = 0.0;
        for (int j = 0; j < points; j++) {
            double d = (double)j * stride;
            float a = readLinear(activePos + d);
            float b = readLinear(trialPos + d);
            sab += (double)a * b;
            saa += (double)a * a;
            sbb += (double)b * b;
        }
        double den = saa * sbb;
        if (den < 1e-18) return 0.0f;
        return (float)(sab / sqrt(den));
    }

    int splicePoints(double activePos, double trialPos, int spanSamples, double& stride) const {
        static const int kPoints = 32;
        double limit = (double)m_wr - (double)(SINC_HALF + 2);
        double furthest = activePos > trialPos ? activePos : trialPos;
        double room = (limit - furthest) / (m_scale > 0.0f ? (double)m_scale : 1.0);
        double span = (double)spanSamples;
        if (span > room) span = room;
        if (span < 16.0) return 0;
        int points = kPoints;
        if (span < (double)points) points = (int)span;
        stride = span / (double)points * (double)m_scale;
        return points;
    }

    double fineAlignSplice(double activePos, double coarsePos, double per, double minPos, double maxPos) const {
        int span = (int)(per < 64.0 ? 64.0 : (per > 512.0 ? 512.0 : per));
        int reach = (int)(per * 0.15);
        if (reach > 8) reach = 8;
        if (reach < 1) return coarsePos;
        double coarseStride = 1.0;
        int coarsePoints = splicePoints(activePos, coarsePos, span, coarseStride);
        if (coarsePoints == 0) return coarsePos;
        const float coarseSim = spliceSimilarity(activePos, coarsePos, coarsePoints, coarseStride);
        double bestPos = coarsePos;
        float bestSim = -2.0f;
        for (int d = -reach; d <= reach; d++) {
            double tp = coarsePos + (double)d;
            if (tp < minPos || tp > maxPos) continue;
            double stride = 1.0;
            int points = splicePoints(activePos, tp, span, stride);
            if (points == 0) return coarsePos;
            float sim = spliceSimilarity(activePos, tp, points, stride);
            if (sim > bestSim) { bestSim = sim; bestPos = tp; }
        }
        return bestSim > coarseSim + kFineAlignMinGain ? bestPos : coarsePos;
    }

    double upshiftTargetLag() const {
        double lag = (double)m_initialReadOffset;
        if (m_scale > 1.0f && m_haveGoodPeriod) {
            double headroom = (double)m_lastGoodPeriodF * kUpshiftLagPeriods
                              + (double)(SINC_HALF + 2);
            if (headroom > lag) lag = headroom;
        }
        double ceiling = (double)(DL / 4);
        return lag > ceiling ? ceiling : lag;
    }

    int spliceCooldownSamples(double per) const {
        double rate = fabs((double)m_scale - 1.0);
        if (rate < kSpliceCooldownMinRate) rate = kSpliceCooldownMinRate;
        double c = per * kSpliceCooldownFrac / rate;
        if (c < kSpliceCooldownFloor) c = kSpliceCooldownFloor;
        return (int)c;
    }

    static int shrinkSpliceCount(int n, double per, double rdActive,
                                 double minPos, double maxPos) {
        while (n >  1 && rdActive + (double)n * per > maxPos) n--;
        while (n < -1 && rdActive + (double)n * per < minPos) n++;
        return n;
    }

    static double clampSplicePos(double pos, double minPos, double maxPos) {
        if (pos > maxPos) pos = maxPos;
        if (pos < minPos) pos = minPos;
        return pos;
    }

    void triggerSpliceByPeriod(double per, double drift, double targetLag) {
        if (m_xfadeRemain > 0) return;
        m_spliceCount++;
        double &rdActive  = m_useA ? m_rdA : m_rdB;
        double &rdPassive = m_useA ? m_rdB : m_rdA;
        bool backward = drift < 0.0;
        int n = (int)(drift / per + (backward ? -0.5 : 0.5));
        if (n == 0) n = backward ? -1 : 1;
        if (n >  64) n =  64;
        if (n < -64) n = -64;
        double maxPos = (double)m_wr - targetLag;
        double minPos = (double)m_wr - (double)(m_wholeHistory - SINC_TAPS - 2);
        n = shrinkSpliceCount(n, per, rdActive, minPos, maxPos);

        int span = (int)(per < 64.0 ? 64.0 : (per > 512.0 ? 512.0 : per));
        bool correlated = false;
        {
            int   nBest = n;
            float bestSim = -2.0f;
            for (int nn = n - 3; nn <= n + 3; nn++) {
                if (nn == 0) continue;
                if (backward != (nn < 0)) continue;
                double tp = rdActive + (double)nn * per;
                if (tp < minPos || tp > maxPos) continue;
                double stride = 1.0;
                int points = splicePoints(rdActive, tp, span, stride);
                if (points == 0) continue;
                float sim = spliceSimilarity(rdActive, tp, points, stride);
                if (sim > bestSim) { bestSim = sim; nBest = nn; }
            }
            correlated = bestSim > -2.0f;
            if (!correlated) {
                float vA  = readSinc(rdActive);
                float vAn = readSinc(rdActive + (double)m_scale);
                float dA  = vAn - vA;
                float bestErr = 1e30f;
                for (int nn = n - 3; nn <= n + 3; nn++) {
                    if (nn == 0) continue;
                    if (backward != (nn < 0)) continue;
                    double tp = rdActive + (double)nn * per;
                    if (tp < minPos || tp > maxPos) continue;
                    float vT  = readSinc(tp);
                    float vTn = readSinc(tp + (double)m_scale);
                    float dT  = vTn - vT;
                    float err = fabsf(vT - vA) + fabsf(dT - dA) * 80.0f;
                    if (err < bestErr) { bestErr = err; nBest = nn; }
                }
            }
            nBest = shrinkSpliceCount(nBest, per, rdActive, minPos, maxPos);
            n = nBest;
        }
        double newPos = clampSplicePos(rdActive + (double)n * per, minPos, maxPos);
        if (correlated) newPos = fineAlignSplice(rdActive, newPos, per, minPos, maxPos);
        double jump = newPos - rdActive;
        rdPassive = newPos;
        m_spliceJumpAccum += jump;
        {
            double r = jump / per;
            double frac = r - (double)((long)(r + (r >= 0.0 ? 0.5 : -0.5)));
            m_splicePhaseErrAccum += fabs(frac) * per;
            m_splicePhaseN++;
        }
        double xfadeDiv = (double)m_scale > 1.0 ? (double)m_scale : 1.0;
        int len = (int)(per / xfadeDiv);
        if (len < 32) len = 32;
        if (len > 2048) len = 2048;
        m_xfadeLen = len;
        m_xfadeRemain = len;
        m_useA = !m_useA;
    }

    void triggerSplice(bool toLive) {
        if (m_xfadeRemain > 0) return;
        m_spliceCount++;

        double &rdActive  = m_useA ? m_rdA : m_rdB;
        double &rdPassive = m_useA ? m_rdB : m_rdA;

        double newPos;
        if (toLive) {
            newPos = (double)m_wr - 32.0;
        } else {
            newPos = (double)m_wr - (double)m_initialReadOffset;
        }
        if (m_spliceSnap && m_snac->m_periodValid && m_snac->m_periodF >= (float)MIN_PERIOD) {
            double diff = newPos - rdActive;
            double pf = (double)m_snac->m_periodF;
            int periods = (int)(diff / pf + (diff > 0 ? 0.5 : -0.5));
            newPos = rdActive + (double)periods * pf;

            double strideProbe = 1.0;
            int spanProbe = (int)(pf < 64.0 ? 64.0 : (pf > 512.0 ? 512.0 : pf));
            if (m_spliceMatch && splicePoints(rdActive, newPos, spanProbe, strideProbe) > 0) {
                const int N_TRIAL = 33;
                double maxOff = pf * 0.5;
                double bestDelta = 0.0;
                float bestSim = -2.0f;
                for (int t = -N_TRIAL/2; t <= N_TRIAL/2; t++) {
                    double off = (double)t * maxOff / (double)(N_TRIAL/2);
                    double trialPos = newPos + off;
                    if (trialPos < 0.0) continue;
                    double stride = 1.0;
                    int points = splicePoints(rdActive, trialPos, spanProbe, stride);
                    if (points == 0) continue;
                    float sim = spliceSimilarity(rdActive, trialPos, points, stride);
                    if (sim > bestSim) { bestSim = sim; bestDelta = off; }
                }
                newPos += bestDelta;
                newPos = fineAlignSplice(rdActive, newPos, pf, 0.0, (double)m_wr - 1.0);
            } else if (m_spliceMatch) {
                float vActive = readSinc(rdActive);
                float vActiveNext = readSinc(rdActive + (double)m_scale);
                float dActive = vActiveNext - vActive;
                double bestDelta = 0.0;
                float  bestErr = 1e9f;
                const int N_TRIAL = 33;
                double maxOff = (double)pf * 0.5;
                for (int t = -N_TRIAL/2; t <= N_TRIAL/2; t++) {
                    double off = (double)t * maxOff / (double)(N_TRIAL/2);
                    double trialPos = newPos + off;
                    if (trialPos < 0.0) continue;
                    if (trialPos > (double)m_wr - 1.0) continue;
                    float vTrial = readSinc(trialPos);
                    float vTrialNext = readSinc(trialPos + (double)m_scale);
                    float dTrial = vTrialNext - vTrial;
                    float err = fabsf(vTrial - vActive) * 1.0f
                              + fabsf(dTrial - dActive) * 100.0f;
                    if (err < bestErr) { bestErr = err; bestDelta = off; }
                }
                newPos += bestDelta;
            }
        }
        rdPassive = newPos;
        int len = m_snac->m_periodValid
                  ? (int)(m_snac->m_periodF * 2.0f * m_xfadeScale)
                  : (int)(512.0f * m_xfadeScale);
        if (len < 256)  len = 256;
        if (len > 2048) len = 2048;
        m_xfadeLen = len;
        m_xfadeRemain = len;
        m_useA = !m_useA;
    }

};

typedef SoladSnacEngine<SoladOwnRing> EngineSoladSnac;
typedef SoladSnacEngine<SoladSharedRing> SoladSnacSharedRingEngine;

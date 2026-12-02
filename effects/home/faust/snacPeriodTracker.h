#pragma once

#include <math.h>
#include <stdint.h>

#include "simdUtil.h"

class SnacFft {
public:
    static const int N = 2048;
    static const int M = N / 2;
    static const int LOG2M = 10;

    static const SnacFft& instance() {
        static const SnacFft table;
        return table;
    }

    void autocorr(const float* x, int len, float* re, float* im, float* r, int maxLag) const {
        for (int n = 0; n < M; n++) {
            int a = 2 * n, b = 2 * n + 1;
            re[m_rev[n]] = a < len ? x[a] : 0.0f;
            im[m_rev[n]] = b < len ? x[b] : 0.0f;
        }
        butterflies(re, im, false);
        float pr[M + 1];
        for (int k = 0; k <= M; k++) {
            int km = k == 0 ? 0 : M - k;
            int kk = k == M ? 0 : k;
            float zr = re[kk], zi = im[kk];
            float cr = re[km], ci = -im[km];
            float er = 0.5f * (zr + cr), ei = 0.5f * (zi + ci);
            float dr = 0.5f * (zr - cr), di = 0.5f * (zi - ci);
            float wr = m_cos[k], wi = -m_sin[k];
            float orr = di * wr + dr * wi;
            float oi = di * wi - dr * wr;
            float xr = er + orr, xi = ei + oi;
            pr[k] = xr * xr + xi * xi;
        }
        for (int k = 0; k < M; k++) {
            float a = pr[k], c = pr[M - k];
            float er = 0.5f * (a + c);
            float dr = 0.5f * (a - c);
            float wr = m_cos[k], wi = m_sin[k];
            float fr = -dr * wi;
            float fi = dr * wr;
            int j = m_rev[k];
            re[j] = er + fr;
            im[j] = fi;
        }
        butterflies(re, im, true);
        const float scale = 1.0f / (float)M;
        for (int k = 0; k <= maxLag; k++) {
            int n = k >> 1;
            r[k] = ((k & 1) ? im[n] : re[n]) * scale;
        }
    }

private:
    float m_cos[M + 1];
    float m_sin[M + 1];
    float m_stageWr[M];
    float m_stageWi[M];
    float m_stageWiInv[M];
    int m_rev[M];

    SnacFft() {
        const double pi = 3.14159265358979323846;
        for (int k = 0; k <= M; k++) {
            m_cos[k] = (float)cos(pi * (double)k / (double)M);
            m_sin[k] = (float)sin(pi * (double)k / (double)M);
        }
        for (int size = 2; size <= M; size <<= 1) {
            const int half = size >> 1;
            for (int j = 0; j < half; j++) {
                const double a = 2.0 * pi * (double)j / (double)size;
                m_stageWr[half - 1 + j] = (float)cos(a);
                m_stageWi[half - 1 + j] = (float)-sin(a);
                m_stageWiInv[half - 1 + j] = (float)sin(a);
            }
        }
        for (int i = 0; i < M; i++) {
            int r = 0;
            for (int b = 0; b < LOG2M; b++) if (i & (1 << b)) r |= 1 << (LOG2M - 1 - b);
            m_rev[i] = r;
        }
    }

    void butterflies(float* re, float* im, bool inverse) const {
        const float* wiTable = inverse ? m_stageWiInv : m_stageWi;
        for (int size = 2; size <= M; size <<= 1) {
            const int half = size >> 1;
            const float* __restrict wr = m_stageWr + half - 1;
            const float* __restrict wi = wiTable + half - 1;
            for (int start = 0; start < M; start += size) {
                float* __restrict ra = re + start;
                float* __restrict ia = im + start;
                float* __restrict rb = ra + half;
                float* __restrict ib = ia + half;
                for (int j = 0; j < half; j++) {
                    const float tr = rb[j] * wr[j] - ib[j] * wi[j];
                    const float ti = rb[j] * wi[j] + ib[j] * wr[j];
                    rb[j] = ra[j] - tr;
                    ib[j] = ia[j] - ti;
                    ra[j] += tr;
                    ia[j] += ti;
                }
            }
        }
    }
};

class SnacPeriodTracker {
public:
    static const int SNAC_WIN = 1024;
    static const int SNAC_HOP = 512;
    static const int MIN_PERIOD = 16;
    static const int MAX_PERIOD = 900;
    static const int SHORT_LAG_STRICT_PERIOD = 48;
    static const int LONG_LAG_STRICT_PERIOD = 800;
    static const int LAGS_PER_STEP = 53;
    static const int BLOCK = 64;
    static const int HIST = 2048;
    static const int HIST_MASK = HIST - 1;
    static const int MISSES_TO_INVALIDATE = 4;
    static const int OCTAVE_JUMP_CONFIRMATIONS = 2;
    static const int UNSURE_JUMP_CONFIRMATIONS = 1;
    static const int ACQUIRE_GRACE_DETECTIONS = 2;
    static constexpr float kSureJumpConfidence = 0.85f;
    static constexpr float kJumpAgreeCents = 50.0f;
    static constexpr float kOctaveWindowCents = 60.0f;
    static constexpr float kDemoteMargin = 0.01f;
    static constexpr float kRelativeGateDb = 35.0f;
    static constexpr float kPeakDecayDbPerSec = 4.0f;
    static constexpr float kAbsoluteFloorDbfs = -65.0f;
    static constexpr float FIDELITY_THRESH_DEFAULT = 0.30f;
    static constexpr float kFirstPeakRatio = 0.90f;
    static constexpr float kEnvFloorFrac = 0.05f;
    static constexpr float kDiffAccept = 0.15f;
    static constexpr float kDiffStrict = 0.05f;
    static constexpr float kDiffFallback = 0.50f;
    static constexpr float kDiffReject = 0.35f;
    static constexpr float kContGate = 0.50f;
    static const int CONT_MIN_WIN = 256;
    static const int CONT_MAX_WIN = SNAC_WIN;
    static const int CONT_WIN_PAD = 128;
    static const int CONT_MAX_LAGS = 33;

    SnacPeriodTracker() : m_fft(SnacFft::instance()) { reset(); }

    void reset() {
        for (int i = 0; i < 2 * HIST; i++) m_hist[i] = 0.0f;
        m_wr = 0;
        m_snacEnergy = 0.0f;
        m_snacMaxTau = 0;
        m_sinceDetect = 0;
        m_sinceBlock = 0;
        m_period = 256;
        m_periodF = 256.0f;
        m_periodValid = false;
        m_lockMiss = 0;
        m_confidence = 0.0f;
        m_continuity = 0.0f;
        m_detectCount = 0;
        m_pendingCount = -1;
        m_pendingF = 0.0f;
        m_contActive = false;
        m_energyPeak = 0.0f;
    }

    void setFidelityThresh(float f) {
        if (f < 0.30f) f = 0.30f;
        if (f > 0.95f) f = 0.95f;
        m_fidelityThresh = f;
    }

    void write(float x) {
        const uint32_t i = m_wr & HIST_MASK;
        m_hist[i] = x;
        m_hist[i + HIST] = x;
        m_wr++;
    }

    void stepSchedule(int blockLen) {
        if ((m_sinceDetect += blockLen) >= SNAC_HOP) {
            m_sinceDetect = 0;
            detect();
            if (m_contEnabled) rebuildContinuity();
        }
    }

    void tick(float x) {
        m_contEnabled = true;
        write(x);
        if (m_contActive) advanceContinuity();
        if (m_sinceBlock == 0) { stepSchedule(BLOCK); publishContinuity(); }
        if (++m_sinceBlock >= BLOCK) m_sinceBlock = 0;
    }

    bool  periodValid() const { return m_periodValid; }
    int   period()      const { return m_period; }
    float periodF()     const { return m_periodF; }
    float continuity()  const { return m_continuity; }
    float rawConfidence() const { return m_confidence; }
    float confidence()  const { return m_continuity >= kContGate ? m_confidence : 0.0f; }
    void setSampleRate(float sr) { if (sr > 0.0f) m_sampleRate = sr; }
    float frequencyHz(float sampleRate) const { return m_periodValid && m_periodF > 0.0f ? sampleRate / m_periodF : 0.0f; }

    int   m_period = 256;
    float m_periodF = 256.0f;
    bool  m_periodValid = false;
    int   m_lockMiss = 0;
    float m_fidelityThresh = FIDELITY_THRESH_DEFAULT;
    float m_dbgPeakVal = -1.0f;
    int   m_dbgPeakTau = -1;
    float m_confidence = 0.0f;
    float m_continuity = 0.0f;
    int   m_detectCount = 0;

private:
    const SnacFft& m_fft;
    float m_hist[2 * HIST];
    uint32_t m_wr = 0;
    float m_snacWin[SNAC_WIN];
    float m_snacPre[SNAC_WIN + 1];
    float m_fftRe[SnacFft::M];
    float m_fftIm[SnacFft::M];
    float m_snacEnergy = 0.0f;
    int   m_snacMaxTau = 0;
    int   m_sinceDetect = 0;
    int   m_sinceBlock = 0;
    float m_r[MAX_PERIOD + 2];
    float m_rr[MAX_PERIOD + 2];
    float m_normK[MAX_PERIOD + 2];
    int   m_pendingCount = -1;
    float m_pendingF = 0.0f;
    float m_energyPeak = 0.0f;
    float m_sampleRate = 48000.0f;
    int   m_acquireGrace = 0;

    bool   m_contEnabled = false;
    bool   m_contActive = false;
    int    m_contLo = 0;
    int    m_contHi = -1;
    int    m_contLen = 0;
    float m_contNum[CONT_MAX_LAGS];
    float m_contEa[CONT_MAX_LAGS];
    float m_contEb = 0.0f;

    float histAt(uint32_t t) const { return m_hist[t & HIST_MASK]; }
    const float* histSpan(uint32_t first) const { return m_hist + (first & HIST_MASK); }

    void rebuildContinuity() {
        m_contActive = false;
        if (!m_periodValid || m_periodF <= 0.0f) { m_continuity = 0.0f; return; }
        int lag = (int)(m_periodF + 0.5f);
        if (lag < MIN_PERIOD) lag = MIN_PERIOD;
        int win = 2 * lag + CONT_WIN_PAD;
        if (win < CONT_MIN_WIN) win = CONT_MIN_WIN;
        if (win > CONT_MAX_WIN) win = CONT_MAX_WIN;
        if (lag >= win) { m_continuity = 0.0f; return; }
        int len = win - lag;
        int span = lag / 32;
        if (span < 4) span = 4;
        if (span > 16) span = 16;
        int lo = lag - span;
        if (lo < 8) lo = 8;
        int hi = lag + span;
        if (hi >= win) hi = win - 1;
        if (lo > hi) { m_continuity = 0.0f; return; }
        m_contLo = lo;
        m_contHi = hi;
        m_contLen = len;
        const uint32_t t = m_wr - 1;
        const float* b = histSpan(t - (uint32_t)len + 1u);
        m_contEb = aloopDot(b, b, len);
        for (int L = lo; L <= hi; L++) {
            const float* a = histSpan(t - (uint32_t)(L + len) + 1u);
            aloopDotAndEnergy(a, b, len, m_contNum[hi - L], m_contEa[hi - L]);
        }
        m_contActive = true;
    }

    void advanceContinuity() {
        const uint32_t t = m_wr - 1;
        const uint32_t len = (uint32_t)m_contLen;
        const float xin = histAt(t);
        const float xout = histAt(t - len);
        m_contEb += xin * xin - xout * xout;
        const int n = m_contHi - m_contLo + 1;
        const float* __restrict ain = histSpan(t - (uint32_t)m_contHi);
        const float* __restrict aout = histSpan(t - len - (uint32_t)m_contHi);
        float* __restrict num = m_contNum;
        float* __restrict ea = m_contEa;
        for (int k = 0; k < n; k++) {
            num[k] += xin * ain[k] - xout * aout[k];
            ea[k] += ain[k] * ain[k] - aout[k] * aout[k];
        }
    }

    void publishContinuity() {
        if (!m_contActive) { m_continuity = 0.0f; return; }
        float best = -2.0f;
        const int n = m_contHi - m_contLo + 1;
        for (int k = 0; k < n; k++) {
            float den = m_contEa[k] + m_contEb;
            if (den < 1e-9f) continue;
            float r = 2.0f * m_contNum[k] / den;
            if (r > best) best = r;
        }
        m_continuity = best;
    }

    void flattenEnvelope() {
        const int W = SNAC_WIN;
        int half = m_period / 4;
        if (half < 32) half = 32;
        if (half > 256) half = 256;
        m_snacPre[0] = 0.0f;
        for (int i = 0; i < W; i++) m_snacPre[i + 1] = m_snacPre[i] + fabsf(m_snacWin[i]);
        float floorA = kEnvFloorFrac * m_snacPre[W] / (float)W;
        if (floorA < 1e-12f) return;
        for (int n = 0; n < W; n++) {
            int lo = n - half;
            if (lo < 0) lo = 0;
            int hi = n + half;
            if (hi > W - 1) hi = W - 1;
            float e = (m_snacPre[hi + 1] - m_snacPre[lo]) / (float)(hi - lo + 1);
            if (e < floorA) e = floorA;
            m_snacWin[n] = m_snacWin[n] / e;
        }
    }

    float corrPeakNear(float lag) const {
        int c = (int)(lag + 0.5f);
        int lo = c - 2, hi = c + 2;
        if (lo < 1) lo = 1;
        if (hi > m_snacMaxTau - 1) hi = m_snacMaxTau - 1;
        int best = -1;
        for (int k = lo; k <= hi; k++) if (best < 0 || m_rr[k] > m_rr[best]) best = k;
        if (best < 0) return -2.0f;
        float a = m_rr[best - 1], b = m_rr[best], d = m_rr[best + 1];
        float den = a - 2.0f * b + d;
        if (fabsf(den) < 1e-9f) return b;
        float x = 0.5f * (a - d) / den;
        if (x > 1.0f) x = 1.0f;
        if (x < -1.0f) x = -1.0f;
        return b - 0.25f * (a - d) * x;
    }

    float demoteLag(float refined) const {
        float twice = 2.0f * refined;
        if (twice + 3.0f > (float)m_snacMaxTau) return refined;
        float p1 = corrPeakNear(refined);
        float p2 = corrPeakNear(twice);
        if (p2 >= m_fidelityThresh && p2 > p1 + kDemoteMargin) {
            int c = (int)(twice + 0.5f);
            int best = c;
            for (int k = c - 2; k <= c + 2; k++) if (k >= 1 && k < m_snacMaxTau && m_rr[k] > m_rr[best]) best = k;
            float a = m_rr[best - 1], b = m_rr[best], d = m_rr[best + 1];
            float den = a - 2.0f * b + d;
            float x = fabsf(den) < 1e-9f ? 0.0f : 0.5f * (a - d) / den;
            if (x > 1.0f) x = 1.0f;
            if (x < -1.0f) x = -1.0f;
            return (float)best + x;
        }
        return refined;
    }

    static bool nearOctaveMultiple(float cents, float window) {
        static const float kMultiples[] = { 1200.0f, 1901.955f, 2400.0f };
        float a = fabsf(cents);
        for (float m : kMultiples) if (fabsf(a - m) <= window) return true;
        return false;
    }

    void miss() {
        m_confidence = 0.0f;
        m_pendingCount = -1;
        if (++m_lockMiss >= MISSES_TO_INVALIDATE) m_periodValid = false;
    }

    void detect() {
        const int W = SNAC_WIN;
        const uint32_t first = m_wr - (uint32_t)W;
        for (int i = 0; i < W; i++) m_snacWin[i] = histAt(first + (uint32_t)i);
        float acc = 0.0f;
        for (int i = 0; i < W; i++) acc += m_snacWin[i] * m_snacWin[i];
        m_snacEnergy = acc;
        const float decay = powf(10.0f, -kPeakDecayDbPerSec * (float)SNAC_HOP / m_sampleRate / 10.0f);
        m_energyPeak *= decay;
        if (acc > m_energyPeak) m_energyPeak = acc;
        const float relFloor = m_energyPeak * powf(10.0f, -kRelativeGateDb / 10.0f);
        const float absFloor = (float)SNAC_WIN * powf(10.0f, kAbsoluteFloorDbfs / 10.0f);
        if (acc < absFloor || acc < relFloor) {
            m_periodValid = false;
            m_confidence = 0.0f;
            m_pendingCount = -1;
            return;
        }
        flattenEnvelope();
        acc = 0.0f;
        for (int i = 0; i < W; i++) { m_snacPre[i] = acc; acc += m_snacWin[i] * m_snacWin[i]; }
        m_snacPre[W] = acc;
        m_snacMaxTau = MAX_PERIOD; if (m_snacMaxTau > W - 32) m_snacMaxTau = W - 32;
        const int maxTau = m_snacMaxTau;
        m_fft.autocorr(m_snacWin, W, m_fftRe, m_fftIm, m_r, maxTau);
        m_r[0] = acc;
        m_normK[0] = 2.0f * acc;
        for (int k = 1; k <= maxTau; k++) {
            int limit = W - k;
            float nk = m_snacPre[limit] + (m_snacPre[W] - m_snacPre[k]);
            if (nk < 1e-12f) nk = 1e-12f;
            m_normK[k] = nk;
        }
        analyze();
    }

    void analyze() {
        m_detectCount++;
        int maxTau = m_snacMaxTau;
        int refTau = maxTau < LONG_LAG_STRICT_PERIOD ? maxTau : LONG_LAG_STRICT_PERIOD;
        for (int k = 0; k <= maxTau; k++) m_rr[k] = 2.0f * m_r[k] / m_normK[k];
        { float gmax = -1.0f; int gtau = -1;
          for (int kk = MIN_PERIOD; kk < maxTau - 1; kk++) {
              if (m_rr[kk] > gmax) { gmax = m_rr[kk]; gtau = kk; }
          }
          m_dbgPeakVal = gmax; m_dbgPeakTau = gtau; }
        for (int k = 0; k <= maxTau; k++) m_r[k] = m_normK[k] - 2.0f * m_r[k];
        double cum = 0.0;
        for (int k = 1; k <= maxTau; k++) {
            cum += (double)m_r[k];
            double mean = cum / (double)k;
            m_normK[k] = (float)((mean > 1e-12) ? mean : 1e-12);
        }
        for (int k = 1; k <= maxTau; k++) m_r[k] = m_r[k] / m_normK[k];
        float refMin = 1e9f;
        int refMinTau = -1;
        for (int k = MIN_PERIOD; k < refTau - 1; k++) {
            if (m_r[k] < refMin) { refMin = m_r[k]; refMinTau = k; }
        }
        bool longOpen = refMin > kDiffAccept;
        float rPeak = 0.0f;
        for (int k = MIN_PERIOD; k < refTau - 1; k++) {
            if (m_r[k] < m_r[k - 1] && m_r[k] < m_r[k + 1] && m_r[k] < kDiffAccept && m_rr[k] > rPeak)
                rPeak = m_rr[k];
        }
        float rFloor = rPeak * kFirstPeakRatio;
        int bestTau = -1;
        float bestVal = 1e9f;
        for (int k = MIN_PERIOD; k < maxTau - 1; k++) {
            if (k >= LONG_LAG_STRICT_PERIOD && !longOpen) continue;
            float lim = k >= LONG_LAG_STRICT_PERIOD ? kDiffStrict : kDiffAccept;
            if (m_r[k] < m_r[k - 1] && m_r[k] < m_r[k + 1] && m_r[k] < lim && m_rr[k] >= rFloor) {
                bestTau = k;
                bestVal = m_r[k];
                break;
            }
        }
        bool fromDiff = bestTau >= 0;
        float q = bestVal;
        float qThresh = 1.0f - m_fidelityThresh;
        if (qThresh > kDiffReject) qThresh = kDiffReject;
        if (!fromDiff) {
            if (refMinTau >= 0 && refMin < kDiffStrict) {
                bestTau = refMinTau;
                q = refMin;
                fromDiff = true;
            } else {
                float peakBest = -1.0f;
                int peakEnd = longOpen ? maxTau : refTau;
                for (int k = MIN_PERIOD; k < peakEnd - 1; k++) {
                    if (m_rr[k] > m_rr[k - 1] && m_rr[k] > m_rr[k + 1] && m_rr[k] > m_fidelityThresh && m_rr[k] > peakBest) {
                        peakBest = m_rr[k];
                        bestTau = k;
                    }
                }
                if (bestTau >= 0) {
                    float peakFloor = peakBest * kFirstPeakRatio;
                    for (int k = MIN_PERIOD; k < bestTau; k++) {
                        if (m_rr[k] > m_rr[k - 1] && m_rr[k] > m_rr[k + 1] && m_rr[k] > m_fidelityThresh && m_rr[k] >= peakFloor) {
                            peakBest = m_rr[k];
                            bestTau = k;
                            break;
                        }
                    }
                }
                if (bestTau >= 0 && m_r[bestTau] > (bestTau < SHORT_LAG_STRICT_PERIOD ? kDiffAccept : (bestTau >= LONG_LAG_STRICT_PERIOD ? kDiffStrict : kDiffFallback))) bestTau = -1;
                q = 1.0f - peakBest;
                qThresh = 1.0f - m_fidelityThresh;
            }
        }
        if (bestTau < 0 || q > qThresh) { miss(); return; }
        m_lockMiss = 0;
        m_confidence = 1.0f - q;
        if (m_confidence < 0.0f) m_confidence = 0.0f;
        const float* ref = fromDiff ? m_r : m_rr;
        float a = ref[bestTau - 1];
        float b = ref[bestTau];
        float c = ref[bestTau + 1];
        float refined = (float)bestTau;
        float denom = 2.0f * b - a - c;
        if (fabsf(denom) > 1e-9f) {
            float delta = (c - a) / (2.0f * denom);
            if (!fromDiff) delta = -delta;
            if (delta > 1.0f) delta = 1.0f;
            if (delta < -1.0f) delta = -1.0f;
            refined += delta;
        }
        refined = demoteLag(refined);
        if (refined < (float)MIN_PERIOD) refined = (float)MIN_PERIOD;
        if (refined > (float)MAX_PERIOD) refined = (float)MAX_PERIOD;
        int np = (int)(refined + 0.5f);
        if (!m_periodValid) m_acquireGrace = ACQUIRE_GRACE_DETECTIONS;
        else if (m_acquireGrace > 0) m_acquireGrace--;
        else {
            int maxDelta = m_period / 8 + 2;
            int delta = np - m_period;
            if (delta > maxDelta || delta < -maxDelta) {
                float jumpCents = 1200.0f * log2f(m_periodF / refined);
                int need = nearOctaveMultiple(jumpCents, kOctaveWindowCents) ? OCTAVE_JUMP_CONFIRMATIONS
                         : (m_confidence >= kSureJumpConfidence ? 0 : UNSURE_JUMP_CONFIRMATIONS);
                if (m_pendingCount >= 0 && fabsf(1200.0f * log2f(m_pendingF / refined)) <= kJumpAgreeCents) m_pendingCount++;
                else { m_pendingCount = 0; m_pendingF = refined; }
                if (m_pendingCount < need) return;
            }
        }
        m_pendingCount = -1;
        m_period = np;
        m_periodF = refined;
        m_periodValid = true;
    }
};


#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <type_traits>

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
        pr[0] = power(re[0], im[0], re[0], -im[0], m_cos[0], -m_sin[0]);
        pr[M] = power(re[0], im[0], re[0], -im[0], m_cos[M], -m_sin[M]);
        int k = 1;
        for (; k + 4 <= M; k += 4)
            aloopStore4(pr + k, power(aloopLoad4(re + k), aloopLoad4(im + k), aloopReverse4(re + M - k - 3),
                                      -aloopReverse4(im + M - k - 3), aloopLoad4(m_cos + k), -aloopLoad4(m_sin + k)));
        for (; k < M; k++) pr[k] = power(re[k], im[k], re[M - k], -im[M - k], m_cos[k], -m_sin[k]);
        const AloopV4f halfOf = aloopSplat4(0.5f);
        for (int n = 0; n < M; n += 4) {
            const AloopV4f a = aloopLoad4(pr + n), c = aloopReverse4(pr + M - n - 3);
            const AloopV4f d = halfOf * (a - c);
            const AloopV4f fr = halfOf * (a + c) + -d * aloopLoad4(m_sin + n);
            const AloopV4f fi = d * aloopLoad4(m_cos + n);
            for (int i = 0; i < 4; i++) {
                re[m_rev[n + i]] = fr[i];
                im[m_rev[n + i]] = fi[i];
            }
        }
        butterflies(re, im, true);
        const float scale = 1.0f / (float)M;
        for (int lag = 0; lag <= maxLag; lag++) r[lag] = ((lag & 1) ? im[lag >> 1] : re[lag >> 1]) * scale;
    }

private:
    template <class V>
    static V power(V zr, V zi, V cr, V ci, V wr, V wi) {
        const V er = 0.5f * (zr + cr), ei = 0.5f * (zi + ci);
        const V dr = 0.5f * (zr - cr), di = 0.5f * (zi - ci);
        const V xr = er + (di * wr + dr * wi), xi = ei + (di * wi - dr * wr);
        return xr * xr + xi * xi;
    }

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

    struct Lines {
        AloopV4f ar, ai, br, bi, cr, ci, dr, di;
    };
    struct Turns {
        AloopV4f firstR, firstI, nearR, nearI, farR, farI;
    };

    static void butterfly(AloopV4f& ar, AloopV4f& ai, AloopV4f& br, AloopV4f& bi, AloopV4f wr, AloopV4f wi) {
        const AloopV4f tr = br * wr - bi * wi;
        const AloopV4f ti = br * wi + bi * wr;
        br = ar - tr;
        bi = ai - ti;
        ar += tr;
        ai += ti;
    }

    static void twoStages(Lines& v, const Turns& w) {
        butterfly(v.ar, v.ai, v.br, v.bi, w.firstR, w.firstI);
        butterfly(v.cr, v.ci, v.dr, v.di, w.firstR, w.firstI);
        butterfly(v.ar, v.ai, v.cr, v.ci, w.nearR, w.nearI);
        butterfly(v.br, v.bi, v.dr, v.di, w.farR, w.farI);
    }

    void butterflies(float* __restrict re, float* __restrict im, bool inverse) const {
        static_assert(LOG2M % 2 == 0 && M % 16 == 0, "stages run in pairs");
        const float* __restrict wrTable = m_stageWr;
        const float* __restrict wiTable = inverse ? m_stageWiInv : m_stageWi;
        const Turns shortest = {aloopSplat4(wrTable[0]), aloopSplat4(wiTable[0]), aloopSplat4(wrTable[1]),
                                aloopSplat4(wiTable[1]), aloopSplat4(wrTable[2]), aloopSplat4(wiTable[2])};
        for (int n = 0; n < M; n += 16) {
            float* r = re + n;
            float* i = im + n;
            Lines v = {aloopLoad4(r), aloopLoad4(i), aloopLoad4(r + 4), aloopLoad4(i + 4),
                       aloopLoad4(r + 8), aloopLoad4(i + 8), aloopLoad4(r + 12), aloopLoad4(i + 12)};
            aloopTranspose4(v.ar, v.br, v.cr, v.dr);
            aloopTranspose4(v.ai, v.bi, v.ci, v.di);
            twoStages(v, shortest);
            aloopTranspose4(v.ar, v.br, v.cr, v.dr);
            aloopTranspose4(v.ai, v.bi, v.ci, v.di);
            storeLines(v, r, i, 4);
        }
        for (int half = 4; half < M; half <<= 2) {
            const float* firstR = wrTable + half - 1;
            const float* firstI = wiTable + half - 1;
            const float* secondR = wrTable + 2 * half - 1;
            const float* secondI = wiTable + 2 * half - 1;
            for (int start = 0; start < M; start += 4 * half) {
                for (int j = 0; j < half; j += 4) {
                    float* r = re + start + j;
                    float* i = im + start + j;
                    Lines v = {aloopLoad4(r), aloopLoad4(i), aloopLoad4(r + half), aloopLoad4(i + half),
                               aloopLoad4(r + 2 * half), aloopLoad4(i + 2 * half),
                               aloopLoad4(r + 3 * half), aloopLoad4(i + 3 * half)};
                    const Turns w = {aloopLoad4(firstR + j), aloopLoad4(firstI + j),
                                     aloopLoad4(secondR + j), aloopLoad4(secondI + j),
                                     aloopLoad4(secondR + half + j), aloopLoad4(secondI + half + j)};
                    twoStages(v, w);
                    storeLines(v, r, i, half);
                }
            }
        }
    }

    static void storeLines(const Lines& v, float* r, float* i, int apart) {
        aloopStore4(r, v.ar);
        aloopStore4(i, v.ai);
        aloopStore4(r + apart, v.br);
        aloopStore4(i + apart, v.bi);
        aloopStore4(r + 2 * apart, v.cr);
        aloopStore4(i + 2 * apart, v.ci);
        aloopStore4(r + 3 * apart, v.dr);
        aloopStore4(i + 3 * apart, v.di);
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
    static constexpr float kHalfLagMargin = 0.03f;
    static constexpr float kHalfLagSameRatio = 1.05f;
    static constexpr float kHalfLagCorr = 0.92f;
    static constexpr float kHalfLagSampledSlack = 0.25f;
    static constexpr float kHalfLagDip = 0.20f;
    static constexpr float kEnterOddShare = 0.002f;
    static constexpr float kHoldOddShare = 0.004f;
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
    static const int CONT_MAX_LAGS = 36;
    static const int kCatchUpDetections = 3;

    struct CatchUp {
        int detections;
        float hz[kCatchUpDetections];
        int  octavesLow[kCatchUpDetections];
        int heldSamples[kCatchUpDetections];
    };

    SnacPeriodTracker() : m_fft(&SnacFft::instance()) { reset(); }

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
        m_octavesLow = 0;
        m_liftedPeriod = 0.0f;
        m_lockMiss = 0;
        m_confidence = 0.0f;
        m_continuity = 0.0f;
        m_detectCount = 0;
        m_pendingCount = -1;
        m_pendingF = 0.0f;
        m_contActive = false;
        m_contBehind = 0;
        m_energyPeak = 0.0f;
        m_analysisPaused = false;
        m_pausedHops = 0;
        m_pausedHopNext = 0;
        for (int i = 0; i < kCatchUpDetections; i++) {
            m_pausedHopEnd[i] = 0;
            m_pausedPeakBefore[i] = 0.0f;
        }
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

    void writeRun(const float* x, int count) {
        int done = 0;
        while (done < count) {
            const uint32_t at = m_wr & HIST_MASK;
            int len = HIST - (int)at;
            if (len > count - done) len = count - done;
            memcpy(m_hist + at, x + done, sizeof(float) * (size_t)len);
            memcpy(m_hist + at + HIST, x + done, sizeof(float) * (size_t)len);
            m_wr += (uint32_t)len;
            done += len;
        }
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
        if (m_analysisPaused) {
            if (m_sinceBlock == 0) countPausedHop();
        } else {
            if (m_contActive) m_contBehind++;
            if (m_sinceBlock == 0) {
                catchUpContinuity();
                stepSchedule(BLOCK);
                publishContinuity();
            }
        }
        if (++m_sinceBlock >= BLOCK) m_sinceBlock = 0;
    }

    void tickBlock(const float* x, int n) {
        m_contEnabled = true;
        int i = 0;
        while (i < n) {
            if (m_sinceBlock == 0) {
                tick(x[i]);
                i++;
                continue;
            }
            int run = BLOCK - m_sinceBlock;
            if (run > n - i) run = n - i;
            writeRun(x + i, run);
            if (!m_analysisPaused && m_contActive) m_contBehind += run;
            m_sinceBlock += run;
            if (m_sinceBlock >= BLOCK) m_sinceBlock = 0;
            i += run;
        }
    }

    bool analysisPaused() const { return m_analysisPaused; }

    void pauseAnalysis() {
        if (m_analysisPaused) return;
        m_analysisPaused = true;
        m_pausedHops = 0;
        m_contActive = false;
        m_contBehind = 0;
        m_continuity = 0.0f;
    }

    CatchUp resumeAnalysis() {
        CatchUp c;
        c.detections = 0;
        if (!m_analysisPaused) return c;
        m_analysisPaused = false;
        const int hops = m_pausedHops;
        m_pausedHops = 0;
        if (hops > 0) {
            const float pausedPeak = m_energyPeak;
            uint32_t ends[kCatchUpDetections];
            forgetLock();
            for (int back = hops - 1; back >= 0; back--) {
                const int slot = (m_pausedHopNext - 1 - back + 2 * kCatchUpDetections) % kCatchUpDetections;
                const uint32_t end = m_pausedHopEnd[slot];
                if (m_wr - end > (uint32_t)(HIST - SNAC_WIN)) continue;
                m_energyPeak = m_pausedPeakBefore[slot];
                detectEndingAt(end);
                ends[c.detections] = end;
                c.hz[c.detections] = frequencyHz(m_sampleRate);
                c.octavesLow[c.detections] = m_octavesLow;
                c.detections++;
            }
            for (int k = 0; k < c.detections; k++) {
                const uint32_t next = k + 1 < c.detections ? ends[k + 1] : m_wr + 1u;
                c.heldSamples[k] = (int)(next - ends[k]);
            }
            m_energyPeak = pausedPeak;
        }
        m_contActive = false;
        m_contBehind = 0;
        if (m_contEnabled) rebuildContinuity();
        publishContinuity();
        return c;
    }

    void copyHistory(float* dst, int count, int newestSkipped) const {
        const float* src = histSpan(m_wr - (uint32_t)(newestSkipped + count));
        for (int i = 0; i < count; i++) dst[i] = src[i];
    }

    bool  periodValid() const { return m_periodValid; }
    int   period()      const { return m_period; }
    float periodF()     const { return m_periodF; }
    int   octavesLow() const { return m_octavesLow; }
    float continuity()  const { return m_continuity; }
    float rawConfidence() const { return m_confidence; }
    float confidence()  const { return m_continuity >= kContGate ? m_confidence : 0.0f; }
    void setSampleRate(float sr) { if (sr > 0.0f) m_sampleRate = sr; }
    float frequencyHz(float sampleRate) const { return m_periodValid && m_periodF > 0.0f ? sampleRate / m_periodF : 0.0f; }

    struct Published {
        int   period;
        float periodF;
        bool  periodValid;
        int   lockMiss;
        float dbgPeakVal;
        int   dbgPeakTau;
        float confidence;
        float continuity;
        int   detectCount;
    };

    bool analysesOnNextTick() const { return m_sinceBlock == 0; }
    int  ticksIntoBlock() const { return m_sinceBlock; }
    bool sameSettingsAs(const SnacPeriodTracker& o) const {
        return m_sampleRate == o.m_sampleRate && m_fidelityThresh == o.m_fidelityThresh;
    }
    Published published() const {
        return { m_period, m_periodF, m_periodValid, m_lockMiss, m_dbgPeakVal, m_dbgPeakTau, m_confidence, m_continuity, m_detectCount };
    }
    void adopt(const Published& p) {
        m_period = p.period;
        m_periodF = p.periodF;
        m_periodValid = p.periodValid;
        m_lockMiss = p.lockMiss;
        m_dbgPeakVal = p.dbgPeakVal;
        m_dbgPeakTau = p.dbgPeakTau;
        m_confidence = p.confidence;
        m_continuity = p.continuity;
        m_detectCount = p.detectCount;
    }
    void copyStateFrom(const SnacPeriodTracker& o) { memcpy((void*)this, (const void*)&o, sizeof *this); }

    int   m_period = 256;
    float m_periodF = 256.0f;
    bool  m_periodValid = false;
    int   m_octavesLow = 0;
    float m_liftedPeriod = 0.0f;
    int   m_lockMiss = 0;
    float m_fidelityThresh = FIDELITY_THRESH_DEFAULT;
    float m_dbgPeakVal = -1.0f;
    int   m_dbgPeakTau = -1;
    float m_confidence = 0.0f;
    float m_continuity = 0.0f;
    int   m_detectCount = 0;

private:
    const SnacFft* m_fft;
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
    bool     m_analysisPaused = false;
    int      m_pausedHops = 0;
    int      m_pausedHopNext = 0;
    uint32_t m_pausedHopEnd[kCatchUpDetections];
    float    m_pausedPeakBefore[kCatchUpDetections];

    bool   m_contEnabled = false;
    bool   m_contActive = false;
    int    m_contLo = 0;
    int    m_contHi = -1;
    int    m_contLen = 0;
    int    m_contBehind = 0;
    float m_contNum[CONT_MAX_LAGS];
    float m_contEa[CONT_MAX_LAGS];
    float m_contEb = 0.0f;

    float histAt(uint32_t t) const { return m_hist[t & HIST_MASK]; }
    const float* histSpan(uint32_t first) const { return m_hist + (first & HIST_MASK); }

    void rebuildContinuity() {
        m_contActive = false;
        m_contBehind = 0;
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
        for (int k = hi - lo + 1; k < CONT_MAX_LAGS; k++) m_contNum[k] = m_contEa[k] = 0.0f;
        for (int L = lo; L <= hi; L++) {
            const float* a = histSpan(t - (uint32_t)(L + len) + 1u);
            aloopDotAndEnergy(a, b, len, m_contNum[hi - L], m_contEa[hi - L]);
        }
        m_contActive = true;
    }

    void catchUpContinuity() {
        const int samples = m_contBehind;
        m_contBehind = 0;
        if (samples == 0) return;
        const uint32_t first = m_wr - (uint32_t)samples;
        const uint32_t len = (uint32_t)m_contLen;
        const float* in = histSpan(first);
        const float* out = histSpan(first - len);
        const float* lagIn = histSpan(first - (uint32_t)m_contHi);
        const float* lagOut = histSpan(first - len - (uint32_t)m_contHi);
        const int lags = m_contHi - m_contLo + 1;
        float energyStep[BLOCK + CONT_MAX_LAGS];
        for (int i = 0; i < samples; i++) m_contEb += in[i] * in[i] - out[i] * out[i];
        for (int i = 0; i < samples + CONT_MAX_LAGS - 1; i++) energyStep[i] = lagIn[i] * lagIn[i] - lagOut[i] * lagOut[i];
        for (int k = 0; k < lags; k += 4) {
            AloopV4f num = aloopLoad4(m_contNum + k);
            AloopV4f ea = aloopLoad4(m_contEa + k);
            for (int i = 0; i < samples; i++) {
                num += in[i] * aloopLoad4(lagIn + k + i) - out[i] * aloopLoad4(lagOut + k + i);
                ea += aloopLoad4(energyStep + k + i);
            }
            aloopStore4(m_contNum + k, num);
            aloopStore4(m_contEa + k, ea);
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

    float corrAtFraction(float lag) const {
        const int base = (int)lag;
        const float frac = lag - (float)base;
        const float wave = sinf(3.14159265f * frac) / 3.14159265f;
        float sum = 0.0f;
        float weight = 0.0f;
        for (int j = -5; j <= 6; j++) {
            const float d = frac - (float)j;
            const float sinc = fabsf(d) < 1e-4f ? 1.0f : ((j & 1) ? -wave : wave) / d;
            const float fall = 1.0f - d * d * (1.0f / 36.0f);
            const float w = sinc * fall * fall;
            const int at = base + j;
            sum += w * m_rr[at < 0 ? -at : at];
            weight += w;
        }
        return sum / weight;
    }

    float corrPeakBetween(float lag) const {
        float at = lag;
        float top = corrAtFraction(at);
        for (float step = 0.25f; step > 0.05f; step *= 0.5f) {
            const float below = corrAtFraction(at - step);
            const float above = corrAtFraction(at + step);
            if (below > top && below >= above) { top = below; at -= step; }
            else if (above > top) { top = above; at += step; }
        }
        const float sampled = corrPeakNear(lag);
        if (sampled > top) top = sampled;
        return top > 1.0f ? 1.0f : top;
    }

    int shorterOctaves(float lag, bool held) const {
        int octaves = 0;
        while (octaves < 2 && halfLagHolds(lag, held)) {
            lag *= 0.5f;
            octaves++;
        }
        return octaves;
    }

    bool standsOut(float lag) const {
        const int c = (int)(lag + 0.5f);
        int best = c - 2;
        for (int k = c - 1; k <= c + 2; k++) if (m_rr[k] > m_rr[best]) best = k;
        if (m_rr[best] < m_rr[best - 1] || m_rr[best] < m_rr[best + 1]) return false;
        for (int k = best / 4; k < (3 * best) / 4; k++) if (m_rr[k] < m_rr[best] - kHalfLagDip) return true;
        return false;
    }

    struct OddBins {
        AloopV4f c, s, turnC, turnS, re, im;

        explicit OddBins(float turn)
            : c(AloopV4f{1.0f, cosf(turn), cosf(2.0f * turn), cosf(3.0f * turn)}),
              s(AloopV4f{0.0f, sinf(turn), sinf(2.0f * turn), sinf(3.0f * turn)}),
              turnC(aloopSplat4(cosf(4.0f * turn))), turnS(aloopSplat4(sinf(4.0f * turn))),
              re(aloopSplat4(0.0f)), im(aloopSplat4(0.0f)) {}

        void add(AloopV4f y) {
            re += y * c;
            im += y * s;
        }

        void turn() {
            const AloopV4f next = c * turnC - s * turnS;
            s = s * turnC + c * turnS;
            c = next;
        }

        float power() const {
            const float r = aloopSum4(re), i = aloopSum4(im);
            return r * r + i * i;
        }
    };

    static float oddOfWhole(float first, float third, AloopV4f power, AloopV4f weight) {
        const float whole = aloopSum4(power) * aloopSum4(weight);
        return whole > 0.0f ? 2.0f * (first + third) / whole : 1.0f;
    }

    float oddShare(float lag, bool withWhole) const {
        const int half = SNAC_WIN / 2;
        const float turn = 6.28318531f / lag;
        OddBins first(turn), third(3.0f * turn);
        OddBins newFirst = first, newThird = third;
        const AloopV4f len = aloopSplat4((float)SNAC_WIN), from = aloopSplat4((float)half);
        const AloopV4f four = aloopSplat4(4.0f);
        AloopV4f at = {0.0f, 1.0f, 2.0f, 3.0f};
        AloopV4f power = aloopSplat4(0.0f), weight = power, newPower = power, newWeight = power;
        if (withWhole) {
            for (int n = 0; n < half; n += 4, at += four) {
                const AloopV4f x = aloopLoad4(m_snacWin + n), w = at * (len - at), y = w * x;
                first.add(y);
                third.add(y);
                power += y * x;
                weight += w;
                first.turn();
                third.turn();
            }
            newFirst.c = first.c;
            newFirst.s = first.s;
            newThird.c = third.c;
            newThird.s = third.s;
        }
        at = from + AloopV4f{0.0f, 1.0f, 2.0f, 3.0f};
        for (int n = half; n < SNAC_WIN; n += 4, at += four) {
            const AloopV4f x = aloopLoad4(m_snacWin + n), newW = (at - from) * (len - at), newY = newW * x;
            newFirst.add(newY);
            newThird.add(newY);
            newPower += newY * x;
            newWeight += newW;
            if (withWhole) {
                const AloopV4f w = at * (len - at), y = w * x;
                first.c = newFirst.c;
                first.s = newFirst.s;
                third.c = newThird.c;
                third.s = newThird.s;
                first.add(y);
                third.add(y);
                power += y * x;
                weight += w;
            }
            newFirst.turn();
            newThird.turn();
        }
        const float newer = oddOfWhole(newFirst.power(), newThird.power(), newPower, newWeight);
        if (!withWhole) return newer;
        const float whole = oddOfWhole(first.power(), third.power(), power, weight);
        return whole > newer ? whole : newer;
    }

    bool halfLagHolds(float lag, bool held) const {
        const float half = 0.5f * lag;
        if (half < (float)MIN_PERIOD || half >= (float)SHORT_LAG_STRICT_PERIOD || lag + 3.0f > (float)m_snacMaxTau) return false;
        if (held) return oddShare(lag, false) < kHoldOddShare;
        const float full = corrPeakNear(lag);
        const float floor = full - kHalfLagMargin > kHalfLagCorr ? full - kHalfLagMargin : kHalfLagCorr;
        if (corrPeakNear(half) < floor - kHalfLagSampledSlack || !standsOut(half)) return false;
        return corrPeakBetween(half) >= floor && oddShare(lag, true) < kEnterOddShare;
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

    void forgetLock() {
        m_periodValid = false;
        m_octavesLow = 0;
        m_liftedPeriod = 0.0f;
        m_lockMiss = 0;
        m_confidence = 0.0f;
        m_pendingCount = -1;
        m_pendingF = 0.0f;
        m_acquireGrace = 0;
    }

    void countPausedHop() {
        if ((m_sinceDetect += BLOCK) < SNAC_HOP) return;
        m_sinceDetect = 0;
        const float* window = histSpan(m_wr - (uint32_t)SNAC_WIN);
        const float energy = aloopDot(window, window, SNAC_WIN);
        m_pausedHopEnd[m_pausedHopNext] = m_wr;
        m_pausedPeakBefore[m_pausedHopNext] = m_energyPeak;
        m_pausedHopNext = (m_pausedHopNext + 1) % kCatchUpDetections;
        if (m_pausedHops < kCatchUpDetections) m_pausedHops++;
        m_energyPeak *= powf(10.0f, -kPeakDecayDbPerSec * (float)SNAC_HOP / m_sampleRate / 10.0f);
        if (energy > m_energyPeak) m_energyPeak = energy;
    }

    void miss() {
        m_confidence = 0.0f;
        m_pendingCount = -1;
        if (++m_lockMiss >= MISSES_TO_INVALIDATE) m_periodValid = false;
    }

    void detect() { detectEndingAt(m_wr); }

    void detectEndingAt(uint32_t end) {
        const int W = SNAC_WIN;
        const uint32_t first = end - (uint32_t)W;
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
        m_fft->autocorr(m_snacWin, W, m_fftRe, m_fftIm, m_r, maxTau);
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
                if (m_pendingCount < need) {
                    if (m_octavesLow > 0) m_octavesLow = shorterOctaves(m_periodF, true);
                    return;
                }
            }
        }
        m_pendingCount = -1;
        m_period = np;
        const bool held = refined < m_liftedPeriod * kHalfLagSameRatio && refined > m_liftedPeriod / kHalfLagSameRatio;
        m_periodF = refined;
        m_periodValid = true;
        m_octavesLow = shorterOctaves(refined, held);
        if (m_octavesLow > 0) m_liftedPeriod = refined;
    }
};

static_assert(std::is_trivially_copyable<SnacPeriodTracker>::value, "copyStateFrom copies a tracker byte for byte");


#ifndef ALOOP_SAMPLER_H
#define ALOOP_SAMPLER_H

#include <stdint.h>
#include <string.h>
#include <math.h>
#include <atomic>
#include <chrono>

#include "../sample_pool.h"

namespace aloop {

class Sampler {
public:
    static const int SR             = 48000;
    static const int CHROM_MAX      = 5 * SR;
    static const int DRUM_MAX       = 2 * SR;
    static const int NUM_DRUM       = 25;
    static const int PRESET_COPIES  = 10;
    static const int BASE_NOTE      = 48;
    static const int ROOT_NOTE      = 60;
    static const int VOICES         = 16;
    static const int EVENT_RING     = 64;
    static const int TRIM_THRESH    = 200;
    static const int EDGE_FADE      = 64;
    static const int PREROLL        = 32;
    static const int LEAD_DECLICK   = 8;
    static const int MAX_GRAINS     = 48;
    static constexpr float kGrainToneMinHz = 120.0f;
    static constexpr float kGrainToneMaxHz = 18000.0f;
    static const int kGrainLiveRingSpan = 1 << 17;
    static const int kGrainLiveRingLen = kGrainLiveRingSpan + 4;
    static constexpr float kGrainTimingJitterAmt = 0.15f;
    static constexpr float kGrainAttackMinMs = 8.0f;
    static constexpr float kGrainReleaseMinMs = 450.0f;

    enum GrainPitchQuantize {
        kGrainPitchContinuousSpray = 0,
        kGrainPitchOctaves,
        kGrainPitchFifths,
        kGrainPitchMinorTriad,
        kGrainPitchMinorPentatonic,
        kGrainPitchQuantizeCount
    };

    enum EvType { EV_NONE = 0, EV_NOTE_ON, EV_NOTE_OFF,
                  EV_REC_START, EV_REC_STOP, EV_SUSTAIN,
                  EV_PRESET_STORE, EV_PRESET_PLAY, EV_PRESET_CLEAR };

    struct SampleSrc {
        const short* flat = nullptr;
        const PoolTrack* track = nullptr;
        int origin = 0;
        float at(int i) const { return flat ? (float)flat[i] : track->read(origin + i); }
        bool operator==(const SampleSrc& o) const { return flat == o.flat && track == o.track; }
    };

    Sampler()
    {
        m_chromM.reserve(&samplePool(), CHROM_MAX);
        m_chromLen = 0;
        m_chromOrigin = 0;
        m_chromLoaded = false;

        for (int k = 0; k < NUM_DRUM; k++) {
            m_drumM[k].reserve(&samplePool(), DRUM_MAX);
            m_drumLen[k] = 0;
            m_drumOrigin[k] = 0;
            m_drumLoaded[k] = false;
        }

        m_presetStage.reserve(&samplePool(), DRUM_MAX);
        for (int s = 0; s < PRESET_COPIES; s++) {
            m_presetM[s].reserve(&samplePool(), DRUM_MAX);
            m_presetLen[s] = 0;
            m_presetFilled[s] = false;
            m_presetStoreResult[s].store(0, std::memory_order_relaxed);
        }

        for (int v = 0; v < VOICES; v++) m_voice[v].active = false;
        m_ageCtr = 0;

        m_recActive = false;
        m_recTarget = -2;
        m_recPos    = 0;

        m_evHead = 0;
        m_evTail = 0;

        m_ampAttackMs     = 0.0f;
        m_ampDecayMs      = 50.0f;
        m_ampSustainLevel = 1.0f;
        m_ampReleaseMs    = 1000.0f / 48.0f;
        m_filterAttackMs     = 0.0f;
        m_filterDecayMs      = 0.0f;
        m_filterSustainLevel = 1.0f;
        m_filterReleaseMs    = 0.0f;
        _recomputeFilterEngaged();
        _rebuildFilterAlphaTable();

        m_granOn         = false;
        m_grainMs        = 60.0f;
        m_grainRateHz    = 20.0f;
        m_pitchSprayCents= 0.0f;
        m_posJitterMs    = 0.0f;
        m_scanRate       = 1.0f;
        m_reverseProb    = 0.0f;
        m_envShape       = 0.0f;
        _recomputeGrainGainComp();
        _rebuildGrainWindowLut();
        for (int g = 0; g < MAX_GRAINS; g++) { m_grains[g].active = false; m_grains[g].winSlot = 0; }
        for (int v = 0; v < VOICES; v++) { m_voice[v].grainAccum = 0.0; m_voice[v].grainCount = 0; }
    }

    ~Sampler()
    {
    }

    bool pushEvent(EvType type, int note, int vel)
    {
        unsigned head = m_evHead;
        unsigned next = (head + 1) % EVENT_RING;
        if (next == m_evTail) return false;
        m_ev[head].type = (uint8_t)type;
        m_ev[head].note = (int16_t)note;
        m_ev[head].vel  = (int16_t)vel;
        m_evHead = next;
        return true;
    }

    bool presetFilled(int slot) const { return _validPresetSlot(slot) && m_presetFilled[slot]; }
    int takePresetStoreResult(int slot)
    {
        return _validPresetSlot(slot) ? m_presetStoreResult[slot].exchange(0, std::memory_order_acq_rel) : 0;
    }
    uint32_t presetStoreCount() const { return m_presetStoreCount.load(std::memory_order_relaxed); }
    uint32_t presetStoreFailures() const { return m_presetStoreFailures.load(std::memory_order_relaxed); }
    uint32_t presetStoreLastUs() const { return m_presetStoreLastUs.load(std::memory_order_relaxed); }
    uint32_t presetStoreMaxBlockUs() const { return m_presetStoreMaxBlockUs.load(std::memory_order_relaxed); }

    void setSampleRate(float sr)
    {
        if (sr <= 0.0f) return;
        m_sr = sr;
        _rebuildFilterAlphaTable();
    }

    bool chromaticLoaded() const { return m_chromLoaded; }
    bool drumLoaded(int keyIdx) const
    {
        return (keyIdx >= 0 && keyIdx < NUM_DRUM) ? m_drumLoaded[keyIdx] : false;
    }
    static int keyIndex(int note)
    {
        return (note >= BASE_NOTE && note < BASE_NOTE + NUM_DRUM) ? (note - BASE_NOTE) : -1;
    }

    void setAmpAttackMs(float ms)  { m_ampAttackMs  = _clampMs(ms); }
    void setAmpDecayMs(float ms)   { m_ampDecayMs   = _clampMs(ms); }
    void setAmpSustain(float v01)  { m_ampSustainLevel = _clamp01(v01); }
    void setAmpReleaseMs(float ms) { m_ampReleaseMs = _clampMs(ms); }

    void setFilterAttackMs(float ms)  { m_filterAttackMs  = _clampMs(ms); _recomputeFilterEngaged(); }
    void setFilterDecayMs(float ms)   { m_filterDecayMs   = _clampMs(ms); _recomputeFilterEngaged(); }
    void setFilterSustain(float v01)  { m_filterSustainLevel = _clamp01(v01); _recomputeFilterEngaged(); }
    void setFilterReleaseMs(float ms) { m_filterReleaseMs = _clampMs(ms); _recomputeFilterEngaged(); }

    void setGranulatorEnabled(bool on) { m_granOn = on; }
    bool granulatorEnabled() const     { return m_granOn; }

    void setGrainPatch(float grainMs, float grainRateHz, float pitchSprayCents,
                        float posJitterMs, float scanRate, float reverseProb,
                        float envShape, float liveMix, float toneNorm)
    {
        if (grainMs < 5.0f) grainMs = 5.0f;
        if (grainMs > 500.0f) grainMs = 500.0f;
        if (grainRateHz < 0.5f) grainRateHz = 0.5f;
        if (grainRateHz > 200.0f) grainRateHz = 200.0f;
        if (pitchSprayCents < 0.0f) pitchSprayCents = 0.0f;
        if (pitchSprayCents > 1200.0f) pitchSprayCents = 1200.0f;
        if (posJitterMs < 0.0f) posJitterMs = 0.0f;
        if (posJitterMs > 1000.0f) posJitterMs = 1000.0f;
        if (scanRate < 0.0f) scanRate = 0.0f;
        if (scanRate > 8.0f) scanRate = 8.0f;
        if (reverseProb < 0.0f) reverseProb = 0.0f;
        if (reverseProb > 1.0f) reverseProb = 1.0f;
        if (envShape < 0.0f) envShape = 0.0f;
        if (envShape > 1.0f) envShape = 1.0f;
        if (liveMix < 0.0f) liveMix = 0.0f;
        if (liveMix > 1.0f) liveMix = 1.0f;
        if (toneNorm < 0.0f) toneNorm = 0.0f;
        if (toneNorm > 1.0f) toneNorm = 1.0f;

        m_grainMs = grainMs;
        m_grainRateHz = grainRateHz;
        m_pitchSprayCents = pitchSprayCents;
        m_posJitterMs = posJitterMs;
        m_scanRate = scanRate;
        m_reverseProb = reverseProb;
        m_envShape = envShape;
        m_grainLiveMix = liveMix;
        m_grainToneNorm = toneNorm;
        _recomputeGrainGainComp();
        _rebuildGrainWindowLut();
    }

    void feedLiveGrainSource(const int *in, int n)
    {
        if (m_grainFreeze > 0.5f) return;
        int write = m_grainLiveWrite;
        for (int i = 0; i < n;) {
            const int room = kGrainLiveRingSpan - write;
            const int run = n - i < room ? n - i : room;
            short *dst = m_grainLiveRing + write;
            const int *src = in + i;
            for (int k = 0; k < run; k++) dst[k] = _clip16(src[k]);
            write = (write + run) & (kGrainLiveRingSpan - 1);
            i += run;
        }
        m_grainLiveWrite = write;
    }

    float grainLiveMix() const { return m_grainLiveMix; }
    float grainToneNorm() const { return m_grainToneNorm; }

    float _cachedGrainToneAlpha()
    {
        if (m_grainToneAlphaNorm != m_grainToneNorm || m_grainToneAlphaSr != m_sr) {
            m_grainToneAlphaNorm = m_grainToneNorm;
            m_grainToneAlphaSr = m_sr;
            m_grainToneAlpha = _grainToneAlpha();
        }
        return m_grainToneAlpha;
    }

    float _grainToneAlpha() const
    {
        if (m_grainToneNorm >= 0.999f) return 1.0f;
        const float hz = kGrainToneMinHz * powf(kGrainToneMaxHz / kGrainToneMinHz, m_grainToneNorm);
        float a = 1.0f - expf(-2.0f * 3.14159265f * hz / m_sr);
        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;
        return a;
    }

    void setGrainFreeze(float f) { m_grainFreeze = f > 0.5f ? 1.0f : 0.0f; }

    void setGrainTransposeCents(float c)
    {
        if (c < -2400.0f) c = -2400.0f;
        if (c >  2400.0f) c =  2400.0f;
        m_grainTransposeCents = c;
    }

    float grainTransposeCents() const { return m_grainTransposeCents; }

    void setGrainPitchQuantize(int mode)
    {
        if (mode < 0) mode = kGrainPitchContinuousSpray;
        if (mode >= kGrainPitchQuantizeCount) mode = kGrainPitchQuantizeCount - 1;
        m_grainPitchQuantize.store(mode, std::memory_order_relaxed);
    }

    int grainPitchQuantize() const
    {
        return m_grainPitchQuantize.load(std::memory_order_relaxed);
    }

    static const char *grainPitchQuantizeName(int mode)
    {
        switch (mode) {
            case kGrainPitchOctaves:          return "Octaves";
            case kGrainPitchFifths:           return "Fifths";
            case kGrainPitchMinorTriad:       return "Minor Triad";
            case kGrainPitchMinorPentatonic:  return "Minor Pentatonic";
            default:                          return "Continuous Spray";
        }
    }

    void _rebuildGrainWindowLut()
    {
        float (&dst)[129] = m_grainWinLutBuf[1 - m_grainWinLutLive.load(std::memory_order_relaxed)];
        for (int i = 0; i < Grain::kWindowLutSize; i++) {
            float winPhase = (float)i / (float)(Grain::kWindowLutSize - 1);
            dst[i] = _grainWindow(winPhase, m_envShape);
        }
        m_grainWinLutLive.store(1 - m_grainWinLutLive.load(std::memory_order_relaxed), std::memory_order_release);
        m_grainWinLutVersion.fetch_add(1, std::memory_order_release);
    }

    void captureBlock(const int *in, int n)
    {
        if (!m_recActive) return;
        PoolTrack *dm; int maxLen; int *lenp;
        if (!_recBuffers(dm, maxLen, lenp)) return;
        const int storable = maxLen < dm->maxSamples() ? maxLen : dm->maxSamples();
        float converted[kCaptureRun];
        for (int i = 0; i < n;) {
            if (m_recPos >= storable) { m_recActive = false; break; }
            int run = n - i;
            const int chunkRoom = SamplePool::kChunkSamples - (m_recPos & SamplePool::kChunkMask);
            if (run > chunkRoom) run = chunkRoom;
            if (run > storable - m_recPos) run = storable - m_recPos;
            if (run > kCaptureRun) run = kCaptureRun;
            for (int k = 0; k < run; k++) converted[k] = (float)_clip16(in[i + k]);
            if (dm->writeRange(m_recPos, converted, run) != 0) {
                int stored = 0;
                while (converted[stored] == 0.0f) stored++;
                m_recPos += stored;
                m_recActive = false;
                break;
            }
            m_recPos += run;
            i += run;
        }
        *lenp = m_recPos;
    }

    void renderInto(int *inout, int n)
    {
        _drainEvents();
        _pumpPresetStore();
        _recomputePerVoiceGrainBudget();

        for (int v = 0; v < VOICES; v++) {
            Voice &vo = m_voice[v];
            if (!vo.active) continue;

            if (vo.granular) {
                _renderGranularVoice(v, inout, n);
                continue;
            }

            if (vo.isChrom) {
                _renderChromaticVoice(vo, inout, n);
                continue;
            }

            _renderOneShotVoice(vo, inout, n);
        }
    }

    bool recording() const   { return m_recActive; }
    int  recLen() const      { return m_recPos; }
    int  drumLoadedCount() const
    {
        int c = 0; for (int k = 0; k < NUM_DRUM; k++) if (m_drumLoaded[k]) c++;
        return c;
    }
    int  activeVoices() const
    {
        int c = 0; for (int v = 0; v < VOICES; v++) if (m_voice[v].active) c++;
        return c;
    }

private:
    static constexpr float GAIN_STEP = 1.0f / 48.0f;

    enum AdsrPhase : uint8_t { kAdsrAttack, kAdsrDecay, kAdsrSustain, kAdsrRelease, kAdsrIdle };

    static float _clampMs(float ms)  { return ms < 0.0f ? 0.0f : (ms > 2000.0f ? 2000.0f : ms); }
    static float _clamp01(float v)   { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

    static void _advanceEnv(uint8_t &phase, float &level, float attackStep, float decayStep, float sustainLevel, float releaseStep)
    {
        switch (phase) {
            case kAdsrAttack:
                level += attackStep;
                if (level >= 1.0f) { level = 1.0f; phase = kAdsrDecay; }
                break;
            case kAdsrDecay:
                if (level > sustainLevel) {
                    level -= decayStep;
                    if (level <= sustainLevel) { level = sustainLevel; phase = kAdsrSustain; }
                } else {
                    phase = kAdsrSustain;
                }
                break;
            case kAdsrSustain:
                level = sustainLevel;
                break;
            case kAdsrRelease:
                level -= releaseStep;
                if (level <= 0.0f) { level = 0.0f; phase = kAdsrIdle; }
                break;
            default:
                break;
        }
    }

    float _msToStep(float ms) const
    {
        float samples = (ms * 0.001f) * m_sr;
        return samples > 0.0f ? (1.0f / samples) : 1.0f;
    }

    static constexpr float kFilterCutoffMinHz = 80.0f;
    static constexpr float kFilterCutoffMaxHz = 18000.0f;
    static float _filterCutoffHz(float envLevel)
    {
        return kFilterCutoffMinHz * powf(kFilterCutoffMaxHz / kFilterCutoffMinHz, envLevel);
    }
    float _filterAlpha(float cutoffHz) const
    {
        float a = 1.0f - expf(-2.0f * 3.14159265f * cutoffHz / m_sr);
        return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    }

    static const int kFilterAlphaSteps = 1024;

    void _rebuildFilterAlphaTable()
    {
        for (int i = 0; i <= kFilterAlphaSteps; i++)
            m_filterAlphaTable[i] = _filterAlpha(_filterCutoffHz((float)i / (float)kFilterAlphaSteps));
    }

    float _filterAlphaAt(float envLevel) const
    {
        float x = envLevel * (float)kFilterAlphaSteps;
        if (x < 0.0f) x = 0.0f;
        if (x > (float)kFilterAlphaSteps) x = (float)kFilterAlphaSteps;
        int i = (int)x;
        if (i > kFilterAlphaSteps - 1) i = kFilterAlphaSteps - 1;
        const float frac = x - (float)i;
        return m_filterAlphaTable[i] + frac * (m_filterAlphaTable[i + 1] - m_filterAlphaTable[i]);
    }

    struct Voice {
        float grainLpState = 0.0f;
        float grainLpState2 = 0.0f;
        bool   active;
        SampleSrc M;
        int    len;
        double pos;
        double rate;
        bool   sustain;
        bool   pedalHeld;
        int    note;
        float  gain;
        float  target;
        float  attackStep;
        float  releaseStep;
        unsigned age;
        bool   isChrom;
        bool   granular;
        double grainAccum;
        double grainNextPeriod;
        float  velGain;
        int    grainIdx[MAX_GRAINS];
        int    grainCount;

        uint8_t ampPhase;
        float   ampLevel;
        float   ampAttackStep;
        float   ampDecayStep;
        float   ampSustainLevel;
        float   ampReleaseStep;

        uint8_t filterPhase;
        float   filterLevel;
        float   filterAttackStep;
        float   filterDecayStep;
        float   filterSustainLevel;
        float   filterReleaseStep;
        float   lpState;
        float   filterAlpha;
        float   filterAlphaLevel;
    };

    struct Grain {
        static const int kWindowLutSize = 129;

        bool   active;
        bool   wrap;
        int    voiceSlot;
        SampleSrc M;
        int    len;
        double pos;
        double rate;
        int    lifeSamples;
        int    lifePos;
        int    winSlot;
    };

    struct SourceReader {
        const short *flat;
        const PoolTrack *track;
        int origin;
        int len;
        int slot = -1;
        const float *chunk = nullptr;

        SourceReader(const SampleSrc &src, int length) : flat(src.flat), track(src.track), origin(src.origin), len(length) {}

        float at(int i) { return flat ? (float)flat[i] : track->read(origin + i); }

        bool chunkTaps(int first, float *out)
        {
            const int phys = origin + first;
            const int sl = phys >> SamplePool::kChunkShift;
            if (sl != ((phys + 3) >> SamplePool::kChunkShift)) return false;
            if (sl != slot) { slot = sl; chunk = track->chunkAt(sl); }
            if (!chunk) { out[0] = out[1] = out[2] = out[3] = 0.0f; return true; }
            const float *p = chunk + (phys & SamplePool::kChunkMask);
            out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
            return true;
        }

        bool chunkPair(int first, float &a, float &b)
        {
            const int phys = origin + first;
            const int sl = phys >> SamplePool::kChunkShift;
            if (sl != ((phys + 1) >> SamplePool::kChunkShift)) return false;
            if (sl != slot) { slot = sl; chunk = track->chunkAt(sl); }
            if (!chunk) { a = b = 0.0f; return true; }
            const float *p = chunk + (phys & SamplePool::kChunkMask);
            a = p[0]; b = p[1];
            return true;
        }

        float linear(double pos)
        {
            if (len <= 0) return 0.0f;
            if (pos < 0.0) pos = 0.0;
            const int i0 = (int)pos;
            if (i0 >= len) return 0.0f;
            float frac = (float)(pos - (double)i0);
            if (frac < 0.0f) frac = 0.0f;
            float a, b;
            if (i0 + 1 < len) {
                if (flat) { a = (float)flat[i0]; b = (float)flat[i0 + 1]; }
                else if (!chunkPair(i0, a, b)) { a = at(i0); b = at(i0 + 1); }
            } else {
                a = b = at(i0);
            }
            return a * (1.0f - frac) + b * frac;
        }

        float cubic(double pos)
        {
            if (len <= 0) return 0.0f;
            if (pos < 0.0) pos = 0.0;
            const int i1 = (int)pos;
            if (i1 >= len) return 0.0f;
            float frac = (float)(pos - (double)i1);
            if (frac < 0.0f) frac = 0.0f;
            float s[4];
            if (i1 >= 1 && i1 + 2 < len) {
                if (flat) {
                    const short *p = flat + i1 - 1;
                    s[0] = (float)p[0]; s[1] = (float)p[1]; s[2] = (float)p[2]; s[3] = (float)p[3];
                } else if (!chunkTaps(i1 - 1, s)) {
                    s[0] = at(i1 - 1); s[1] = at(i1); s[2] = at(i1 + 1); s[3] = at(i1 + 2);
                }
            } else {
                const int i0 = (i1 > 0) ? i1 - 1 : 0;
                const int i2 = (i1 + 1 < len) ? i1 + 1 : i1;
                const int i3 = (i1 + 2 < len) ? i1 + 2 : i2;
                s[0] = at(i0); s[1] = at(i1); s[2] = at(i2); s[3] = at(i3);
            }
            const float c1 = frac * (-0.5f + frac * (1.0f - 0.5f * frac));
            const float c2 = 1.0f + frac * frac * (1.5f * frac - 2.5f);
            const float c3 = frac * (0.5f + frac * (2.0f - 1.5f * frac));
            const float c4 = 0.5f * frac * frac * (frac - 1.0f);
            return s[0] * c1 + s[1] * c2 + s[2] * c3 + s[3] * c4;
        }
    };

    void _renderChromaticVoice(Voice &vo, int *inout, int n)
    {
        SourceReader reader(vo.M, vo.len);
        const double last = (double)(vo.len - 1);
        for (int i = 0; i < n; i++) {
            if (vo.pos >= last && vo.ampPhase != kAdsrRelease && vo.ampPhase != kAdsrIdle) {
                vo.ampPhase = kAdsrRelease;
                vo.filterPhase = kAdsrRelease;
            }

            float sm = reader.linear(vo.pos);

            _advanceEnv(vo.ampPhase, vo.ampLevel, vo.ampAttackStep, vo.ampDecayStep, vo.ampSustainLevel, vo.ampReleaseStep);
            if (m_filterEngaged) {
                _advanceEnv(vo.filterPhase, vo.filterLevel, vo.filterAttackStep, vo.filterDecayStep, vo.filterSustainLevel, vo.filterReleaseStep);
                if (vo.filterLevel != vo.filterAlphaLevel) {
                    vo.filterAlpha = _filterAlphaAt(vo.filterLevel);
                    vo.filterAlphaLevel = vo.filterLevel;
                }
                vo.lpState += vo.filterAlpha * (sm - vo.lpState);
                sm = vo.lpState;
            }

            inout[i] += (int)(sm * vo.ampLevel * vo.velGain);

            vo.pos += vo.rate;
            if (vo.ampPhase == kAdsrIdle) { vo.active = false; return; }
        }
    }

    int _steadyOneShotRun(const Voice &vo, int remaining) const
    {
        if (vo.gain != vo.target || vo.target <= 0.0f || vo.rate != 1.0 || !vo.M.track) return 0;
        const int idx = (int)vo.pos;
        int run = vo.len - 1 - idx;
        if (run > remaining) run = remaining;
        if (run <= 0) return 0;
        const int phys = vo.M.origin + idx;
        const int chunkLeft = SamplePool::kChunkSamples - (phys & SamplePool::kChunkMask);
        return run < chunkLeft ? run : chunkLeft;
    }

    void _renderOneShotVoice(Voice &vo, int *inout, int n)
    {
        SourceReader reader(vo.M, vo.len);
        for (int i = 0; i < n;) {
            const int run = _steadyOneShotRun(vo, n - i);
            if (run > 0) {
                const int phys = vo.M.origin + (int)vo.pos;
                const float *chunk = vo.M.track->chunkAt(phys >> SamplePool::kChunkShift);
                if (chunk) {
                    const float *src = chunk + (phys & SamplePool::kChunkMask);
                    const float g = vo.gain;
                    for (int k = 0; k < run; k++) inout[i + k] += (int)(src[k] * g);
                }
                vo.pos += (double)run;
                i += run;
                continue;
            }

            if (vo.pos >= (double)(vo.len - 1)) { vo.target = 0.0f; }

            float sm = reader.linear(vo.pos);

            if (vo.gain < vo.target)      { vo.gain += vo.attackStep;  if (vo.gain > vo.target) vo.gain = vo.target; }
            else if (vo.gain > vo.target) { vo.gain -= vo.releaseStep; if (vo.gain < vo.target) vo.gain = vo.target; }

            inout[i] += (int)(sm * vo.gain);

            vo.pos += vo.rate;
            if (vo.gain <= 0.0f && vo.target == 0.0f) { vo.active = false; return; }
            i++;
        }
    }

    static short _clip16(int v)
    {
        return v > 32767 ? 32767 : (v < -32768 ? -32768 : (short)v);
    }

    float _randBipolar()
    {
        m_grainRngState ^= m_grainRngState << 13;
        m_grainRngState ^= m_grainRngState >> 17;
        m_grainRngState ^= m_grainRngState << 5;
        uint32_t bits = m_grainRngState;
        float u = (float)(bits >> 8) * (1.0f / 16777216.0f);
        return u * 2.0f - 1.0f;
    }

    float _randTriangular()
    {
        return 0.5f * (_randBipolar() + _randBipolar());
    }

    float _randUnitInterval()
    {
        return _randBipolar() * 0.5f + 0.5f;
    }

    static constexpr float kGrainOctaveCents[]          = { -1200.0f, 0.0f, 1200.0f };
    static constexpr float kGrainFifthCents[]           = { -1200.0f, -500.0f, 0.0f, 700.0f, 1200.0f };
    static constexpr float kGrainMinorTriadCents[]      = { -1200.0f, 0.0f, 300.0f, 700.0f, 1200.0f };
    static constexpr float kGrainMinorPentatonicCents[] = { -1200.0f, 0.0f, 300.0f, 500.0f, 700.0f, 1000.0f, 1200.0f };

    struct GrainPitchDegrees { const float *cents; int count; };

    static constexpr GrainPitchDegrees kGrainPitchDegreeTable[kGrainPitchQuantizeCount] = {
        { nullptr,                     0 },
        { kGrainOctaveCents,           (int)(sizeof(kGrainOctaveCents) / sizeof(float)) },
        { kGrainFifthCents,            (int)(sizeof(kGrainFifthCents) / sizeof(float)) },
        { kGrainMinorTriadCents,       (int)(sizeof(kGrainMinorTriadCents) / sizeof(float)) },
        { kGrainMinorPentatonicCents,  (int)(sizeof(kGrainMinorPentatonicCents) / sizeof(float)) },
    };

    static const int kMaxGrainPitchDegrees = 7;

    void _refreshGrainPitchRatios(float transposeCents)
    {
        if (m_grainRatiosValid && transposeCents == m_grainRatiosTranspose) return;
        for (int mode = 0; mode < kGrainPitchQuantizeCount; mode++) {
            const GrainPitchDegrees &degrees = kGrainPitchDegreeTable[mode];
            for (int d = 0; d < degrees.count; d++)
                m_grainDegreeRatio[mode][d] = pow(2.0, ((double)degrees.cents[d] + (double)transposeCents) / 1200.0);
        }
        m_grainTransposeRatio = pow(2.0, (double)transposeCents / 1200.0);
        m_grainRatiosTranspose = transposeCents;
        m_grainRatiosValid = true;
    }

    double _grainPitchRatio()
    {
        const int mode = m_grainPitchQuantize.load(std::memory_order_relaxed);
        const GrainPitchDegrees &degrees = kGrainPitchDegreeTable[mode];
        const float transposeCents = m_grainTransposeCents;
        if (degrees.count > 0) {
            int pick = (int)(_randUnitInterval() * (float)degrees.count);
            if (pick < 0) pick = 0;
            if (pick >= degrees.count) pick = degrees.count - 1;
            _refreshGrainPitchRatios(transposeCents);
            return m_grainDegreeRatio[mode][pick];
        }
        if (m_pitchSprayCents > 0.0f)
            return pow(2.0, ((double)(_randTriangular() * m_pitchSprayCents) + (double)transposeCents) / 1200.0);
        if (transposeCents != 0.0f) {
            _refreshGrainPitchRatios(transposeCents);
            return m_grainTransposeRatio;
        }
        return 1.0;
    }

    void _recomputePerVoiceGrainBudget()
    {
        int granularVoices = 0;
        for (int v = 0; v < VOICES; v++)
            if (m_voice[v].active && m_voice[v].granular) granularVoices++;
        if (granularVoices < 1) granularVoices = 1;
        int budget = MAX_GRAINS / granularVoices;
        m_perVoiceGrainBudget = budget < 1 ? 1 : budget;
    }

    static float _blackmanWindow(float phase)
    {
        const float pi = 3.14159265f;
        return 0.42f - 0.5f * cosf(2.0f * pi * phase) + 0.08f * cosf(4.0f * pi * phase);
    }

    static float _grainWindow(float phase, float envShape)
    {
        if (phase < 0.0f) phase = 0.0f;
        if (phase > 1.0f) phase = 1.0f;
        if (envShape < 0.5f) {
            float x = envShape * 2.0f;
            float blackmanWin = _blackmanWindow(phase);
            if (x <= 0.0f) return blackmanWin;
            float hannWin = 0.5f * (1.0f - cosf(2.0f * 3.14159265f * phase));
            return blackmanWin + (hannWin - blackmanWin) * x;
        }
        float x = (envShape - 0.5f) * 2.0f;
        float hannWin = 0.5f * (1.0f - cosf(2.0f * 3.14159265f * phase));
        if (x <= 0.0f) return hannWin;
        float percAttack = 0.12f;
        float percWin;
        if (phase < percAttack) {
            percWin = phase / percAttack;
        } else {
            float t = (phase - percAttack) / (1.0f - percAttack);
            percWin = (1.0f - t) * (1.0f - t);
        }
        return hannWin + (percWin - hannWin) * x;
    }

    static float _grainWindowRmsLevel(float envShape)
    {
        const int kSteps = 65;
        float sumSq = 0.0f;
        for (int i = 0; i < kSteps; i++) {
            float phase = (float)i / (float)(kSteps - 1);
            float w = _grainWindow(phase, envShape);
            sumSq += w * w;
        }
        return sqrtf(sumSq / (float)kSteps);
    }

    static int _clipGrainLifeToBuffer(double pos, double rate, int len, int nominalLifeSamples)
    {
        int maxLifeSamples = nominalLifeSamples;
        if (rate > 1e-6) {
            double samplesToEnd = ((double)(len - 1) - pos) / rate;
            if (samplesToEnd < (double)maxLifeSamples) maxLifeSamples = (int)samplesToEnd;
        } else if (rate < -1e-6) {
            double samplesToStart = pos / (-rate);
            if (samplesToStart < (double)maxLifeSamples) maxLifeSamples = (int)samplesToStart;
        }
        return maxLifeSamples < 2 ? 2 : maxLifeSamples;
    }

    int _stealMostFinishedGrainSlot() const
    {
        int best = 0;
        int64_t bestLived = -1, bestLife = 1;
        for (int g = 0; g < MAX_GRAINS; g++) {
            const int64_t lived = m_grains[g].lifePos;
            const int64_t life = m_grains[g].lifeSamples > 0 ? m_grains[g].lifeSamples : 1;
            if (lived * bestLife > bestLived * life) { bestLived = lived; bestLife = life; best = g; }
        }
        return best;
    }

    void _retireGrain(Grain &gr)
    {
        if (!gr.active) return;
        gr.active = false;
        m_grainWinRefs[gr.winSlot]--;
    }

    int _currentGrainWindowSlot()
    {
        const uint32_t version = m_grainWinLutVersion.load(std::memory_order_acquire);
        if (m_grainWinCurrent >= 0 && version == m_grainWinSeen) return m_grainWinCurrent;
        int slot = 0;
        while (slot < kGrainWindowSnapshots - 1 && m_grainWinRefs[slot] > 0) slot++;
        memcpy(m_grainWinSnapshots[slot], m_grainWinLutBuf[m_grainWinLutLive.load(std::memory_order_acquire)], sizeof(m_grainWinSnapshots[slot]));
        m_grainWinCurrent = slot;
        m_grainWinSeen = version;
        return slot;
    }

    void _killGrainsOwnedByVoice(int vSlot)
    {
        for (int g = 0; g < MAX_GRAINS; g++)
            if (m_grains[g].active && m_grains[g].voiceSlot == vSlot) _retireGrain(m_grains[g]);
        m_voice[vSlot].grainCount = 0;
    }

    void _removeGrainIdxFromVoice(int vSlot, int grainSlot)
    {
        Voice &vo = m_voice[vSlot];
        for (int i = 0; i < vo.grainCount; i++) {
            if (vo.grainIdx[i] == grainSlot) {
                vo.grainIdx[i] = vo.grainIdx[--vo.grainCount];
                return;
            }
        }
    }

    void _releaseVoicesUsingBuffer(const SampleSrc &buf)
    {
        for (int v = 0; v < VOICES; v++) {
            if (m_voice[v].active && m_voice[v].M == buf) {
                m_voice[v].active = false;
                _killGrainsOwnedByVoice(v);
            }
        }
    }

    void _spawnGrain(int vSlot, double scanPos)
    {
        Voice &vo = m_voice[vSlot];
        if (vo.grainCount >= m_perVoiceGrainBudget) return;
        int slot = -1;
        for (int g = 0; g < MAX_GRAINS; g++) { if (!m_grains[g].active) { slot = g; break; } }
        if (slot < 0) slot = _stealMostFinishedGrainSlot();

        Grain &gr = m_grains[slot];
        bool wasActive = gr.active;
        int  oldOwner  = gr.voiceSlot;
        _retireGrain(gr);
        gr.active = true;
        gr.voiceSlot = vSlot;
        gr.M = vo.M;
        gr.len = vo.len;

        if (wasActive) _removeGrainIdxFromVoice(oldOwner, slot);
        vo.grainIdx[vo.grainCount++] = slot;

        bool useLiveSource = (m_grainFreeze > 0.5f)
                          || ((m_grainLiveMix > 0.0f)
                              && ((_randBipolar() * 0.5f + 0.5f) < m_grainLiveMix));

        double jitterSamples = 0.0;
        if (m_posJitterMs > 0.0f) {
            jitterSamples = (double)(_randTriangular() * m_posJitterMs * 0.001f * m_sr);
        }

        int nominalLifeSamples = (int)((m_grainMs * 0.001f) * m_sr);
        if (nominalLifeSamples < 2) nominalLifeSamples = 2;

        gr.wrap = false;
        if (useLiveSource) {
            gr.M = SampleSrc{ m_grainLiveRing, nullptr };
            gr.len = kGrainLiveRingSpan;
            gr.wrap = true;
            gr.rate = vo.rate * _grainPitchRatio();
            bool grainReversed = (m_reverseProb > 0.0f) && ((_randBipolar() * 0.5f + 0.5f) < m_reverseProb);
            if (grainReversed) gr.rate = -gr.rate;
            double lag = (gr.rate > 0.0) ? (double)nominalLifeSamples * gr.rate : 2.0;
            double p = (double)m_grainLiveWrite - lag + jitterSamples;
            p = fmod(p, (double)kGrainLiveRingSpan);
            if (p < 0.0) p += (double)kGrainLiveRingSpan;
            gr.pos = p;
        } else {
            double p = scanPos + jitterSamples;
            if (p < 0.0) p = 0.0;
            if (p > (double)(vo.len - 1)) p = (double)(vo.len - 1);
            gr.pos = p;

            gr.rate = vo.rate * _grainPitchRatio();

            bool grainReversed = (m_reverseProb > 0.0f) && ((_randBipolar() * 0.5f + 0.5f) < m_reverseProb);
            if (grainReversed) gr.rate = -gr.rate;
        }

        gr.lifeSamples = _clipGrainLifeToBuffer(gr.pos, gr.rate, gr.len, nominalLifeSamples);
        gr.lifePos = 0;

        gr.winSlot = _currentGrainWindowSlot();
        m_grainWinRefs[gr.winSlot]++;
    }

    static const int kGranularSpan = 256;

    void _renderGranularVoice(int vSlot, int *inout, int n)
    {
        for (int done = 0; done < n && m_voice[vSlot].active; done += kGranularSpan) {
            const int span = n - done < kGranularSpan ? n - done : kGranularSpan;
            _renderGranularSpan(vSlot, inout + done, span);
        }
    }

    static float _windowAt(const float *table, float phase)
    {
        const float idx = phase * (float)(Grain::kWindowLutSize - 1);
        int i0 = (int)idx;
        if (i0 > Grain::kWindowLutSize - 2) i0 = Grain::kWindowLutSize - 2;
        const float frac = idx - (float)i0;
        return table[i0] * (1.0f - frac) + table[i0 + 1] * frac;
    }

    bool _renderGrain(Grain &gr, float *acc, int from, int to)
    {
        const float *win = m_grainWinSnapshots[gr.winSlot];
        const int life = gr.lifeSamples;
        const float invLife = 1.0f / (float)life;
        const double rate = gr.rate;
        const double lenD = (double)gr.len;
        const double lastD = (double)(gr.len - 1);
        const bool wrap = gr.wrap;
        SourceReader reader(gr.M, gr.len);
        double pos = gr.pos;
        int lifePos = gr.lifePos;
        bool alive = true;
        for (int k = from; k < to; k++) {
            const float sm = reader.cubic(pos);
            acc[k] += sm * _windowAt(win, (float)lifePos * invLife);
            pos += rate;
            lifePos++;
            if (wrap) {
                if (pos < 0.0) pos += lenD;
                else if (pos >= lenD) pos -= lenD;
            }
            if (lifePos >= life || (!wrap && (pos < 0.0 || pos >= lastD))) { alive = false; break; }
        }
        gr.pos = pos;
        gr.lifePos = lifePos;
        return alive;
    }

    void _renderVoiceGrains(int vSlot, float *acc, int from, int to)
    {
        if (from >= to) return;
        Voice &vo = m_voice[vSlot];
        int gi = 0;
        while (gi < vo.grainCount) {
            const int g = vo.grainIdx[gi];
            if (_renderGrain(m_grains[g], acc, from, to)) {
                gi++;
            } else {
                _retireGrain(m_grains[g]);
                vo.grainIdx[gi] = vo.grainIdx[--vo.grainCount];
            }
        }
    }

    void _renderGranularSpan(int vSlot, int *inout, int n)
    {
        Voice &vo = m_voice[vSlot];
        const bool chrom = vo.isChrom;
        const bool filtered = chrom && m_filterEngaged;
        const float ga = _cachedGrainToneAlpha();

        float densityFromVel = 0.4f + 0.6f * vo.velGain;
        double spawnPeriod = (double)m_sr / ((double)m_grainRateHz * (double)densityFromVel);
        double grainLifeSamples = (double)(m_grainMs * 0.001f) * (double)m_sr;
        double budgetSpawnPeriod = grainLifeSamples / (double)m_perVoiceGrainBudget;
        double spawnPeriodFloor = 0.0;
        float grainGainComp = m_grainGainComp;
        if (budgetSpawnPeriod > spawnPeriod) {
            grainGainComp *= sqrtf((float)(budgetSpawnPeriod / spawnPeriod));
            spawnPeriod = budgetSpawnPeriod;
            spawnPeriodFloor = budgetSpawnPeriod;
        }
        if (vo.grainNextPeriod < 0.0) vo.grainNextPeriod = spawnPeriod;

        float acc[kGranularSpan];
        float envLevel[kGranularSpan];
        float filterLevel[kGranularSpan];
        for (int k = 0; k < n; k++) acc[k] = 0.0f;

        int end = n;
        bool finished = false;
        int rendered = 0;
        for (int k = 0; k < n; k++) {
            bool sounding;
            if (chrom) {
                _advanceEnv(vo.ampPhase, vo.ampLevel, vo.ampAttackStep, vo.ampDecayStep, vo.ampSustainLevel, vo.ampReleaseStep);
                if (filtered) _advanceEnv(vo.filterPhase, vo.filterLevel, vo.filterAttackStep, vo.filterDecayStep, vo.filterSustainLevel, vo.filterReleaseStep);
                envLevel[k] = vo.ampLevel;
                filterLevel[k] = vo.filterLevel;
                sounding = (vo.ampPhase != kAdsrIdle);
            } else {
                if (vo.gain < vo.target)      { vo.gain += vo.attackStep;  if (vo.gain > vo.target) vo.gain = vo.target; }
                else if (vo.gain > vo.target) { vo.gain -= vo.releaseStep; if (vo.gain < vo.target) vo.gain = vo.target; }
                envLevel[k] = vo.gain;
                filterLevel[k] = vo.filterLevel;
                sounding = (vo.gain > 0.0f || vo.target > 0.0f);
            }
            if (!sounding) { end = k + 1; finished = true; break; }

            vo.grainAccum += 1.0;
            if (vo.grainAccum >= vo.grainNextPeriod) {
                _renderVoiceGrains(vSlot, acc, rendered, k);
                rendered = k;
                vo.grainAccum -= vo.grainNextPeriod;
                _spawnGrain(vSlot, vo.pos);
                float jitter = 1.0f + kGrainTimingJitterAmt * _randBipolar();
                vo.grainNextPeriod = spawnPeriod * (double)jitter;
                if (vo.grainNextPeriod < spawnPeriodFloor) vo.grainNextPeriod = spawnPeriodFloor;
            }
            vo.pos += vo.rate * (double)m_scanRate;
            if (vo.pos >= (double)(vo.len - 1)) vo.pos = 0.0;
        }
        _renderVoiceGrains(vSlot, acc, rendered, end);

        if (filtered) {
            for (int k = 0; k < end; k++) {
                if (filterLevel[k] != vo.filterAlphaLevel) {
                    vo.filterAlpha = _filterAlphaAt(filterLevel[k]);
                    vo.filterAlphaLevel = filterLevel[k];
                }
                vo.lpState += vo.filterAlpha * (acc[k] - vo.lpState);
                acc[k] = vo.lpState;
            }
        }

        if (ga >= 1.0f) {
            if (end > 0) vo.grainLpState = vo.grainLpState2 = acc[end - 1];
        } else {
            float s1 = vo.grainLpState, s2 = vo.grainLpState2;
            for (int k = 0; k < end; k++) {
                s1 += ga * (acc[k] - s1);
                s2 += ga * (s1 - s2);
                acc[k] = s2;
            }
            vo.grainLpState = s1;
            vo.grainLpState2 = s2;
        }

        const float outGain = chrom ? vo.velGain * grainGainComp : grainGainComp;
        for (int k = 0; k < end; k++) inout[k] += (int)(acc[k] * envLevel[k] * outGain);

        if (finished) {
            _killGrainsOwnedByVoice(vSlot);
            vo.active = false;
        }
    }

    bool _recBuffers(PoolTrack *&dm, int &maxLen, int *&lenp)
    {
        int *originp;
        return _recBuffers(dm, maxLen, lenp, originp);
    }

    bool _recBuffers(PoolTrack *&dm, int &maxLen, int *&lenp, int *&originp)
    {
        if (m_recTarget == -1) { dm = &m_chromM; maxLen = CHROM_MAX; lenp = &m_chromLen; originp = &m_chromOrigin; return true; }
        if (m_recTarget >= 0 && m_recTarget < NUM_DRUM) {
            dm = &m_drumM[m_recTarget];
            maxLen = DRUM_MAX; lenp = &m_drumLen[m_recTarget]; originp = &m_drumOrigin[m_recTarget]; return true;
        }
        return false;
    }

    void _startRecord(int target)
    {
        if (target >= 0 && target < NUM_DRUM) {
            _releaseVoicesUsingBuffer(SampleSrc{ nullptr, &m_drumM[target] });
            m_drumLoaded[target] = false;
            m_drumLen[target] = 0;
            m_drumOrigin[target] = 0;
            m_drumM[target].clear();
        } else if (target == -1) {
            _releaseVoicesUsingBuffer(SampleSrc{ nullptr, &m_chromM });
            m_chromLoaded = false;
            m_chromLen = 0;
            m_chromOrigin = 0;
            m_chromM.clear();
        }
        m_recActive = true;
        m_recTarget = target;
        m_recPos    = 0;
    }

    void _stopRecord()
    {
        if (m_recTarget == -2) return;
        m_recActive = false;
        PoolTrack *dm; int maxLen; int *lenp; int *originp;
        if (!_recBuffers(dm, maxLen, lenp, originp)) { m_recTarget = -2; return; }
        int len = *lenp;
        int trimmed = _autoTrim(*dm, len, *originp);
        *lenp = trimmed;
        if (m_recTarget == -1) m_chromLoaded = (trimmed > 0);
        else if (m_recTarget >= 0 && m_recTarget < NUM_DRUM) m_drumLoaded[m_recTarget] = (trimmed > 0);
        m_recTarget = -2;
    }

    static constexpr int kCaptureRun = 256;
    static constexpr float kTrimLoudMagnitude = (float)(TRIM_THRESH + 1);
    static constexpr float kTrimNonzeroMagnitude = 1.0f;

    static int _autoTrim(PoolTrack &M, int len, int &origin)
    {
        origin = 0;
        if (len <= 0) { M.clear(); return 0; }
        const int loud = M.firstMagnitudeAtLeast(0, len, kTrimLoudMagnitude);
        if (loud < 0) { M.clear(); return 0; }
        const int end = M.lastMagnitudeAtLeast(len, kTrimNonzeroMagnitude);
        if (end < loud) { M.clear(); return 0; }
        const int start = loud > PREROLL ? loud - PREROLL : 0;
        int newLen = end - start + 1;
        M.releaseOutside(start, start + newLen);
        origin = start;
        int fin = newLen < LEAD_DECLICK ? newLen : LEAD_DECLICK;
        for (int i = 0; i < fin; i++) {
            float g = (float)i / (float)fin;
            M.write(start + i, (float)(short)(M.read(start + i) * g));
        }
        int fout = newLen < EDGE_FADE ? newLen : EDGE_FADE;
        for (int i = 0; i < fout; i++) {
            float g = (float)i / (float)fout;
            int j = start + newLen - 1 - i;
            M.write(j, (float)(short)(M.read(j) * g));
        }
        return newLen;
    }

    int _spawnVoice(SampleSrc M, int len, double rate, bool sustain, int note, bool isChrom, float velGain)
    {
        if (len <= 0) return -1;
        int slot = -1; unsigned oldest = 0xFFFFFFFF;
        for (int v = 0; v < VOICES; v++) {
            if (!m_voice[v].active) { slot = v; break; }
            if (m_voice[v].age < oldest) { oldest = m_voice[v].age; slot = v; }
        }
        Voice &vo = m_voice[slot];
        vo.active = true; vo.M = M; vo.len = len;
        vo.pos = 0.0; vo.rate = rate; vo.sustain = sustain; vo.pedalHeld = false; vo.note = note;
        vo.gain = 0.0f; vo.target = velGain; vo.age = ++m_ageCtr;
        vo.isChrom = isChrom;
        vo.granular = false;
        vo.grainAccum = 0.0;
        vo.grainNextPeriod = -1.0;
        vo.velGain = velGain;
        _killGrainsOwnedByVoice(slot);

        double playable = (rate > 0.0) ? ((double)len / rate) : (double)len;
        float fastStep = (playable > 4.0) ? (float)(1.0 / (playable * 0.25)) : 0.25f;
        float legacyAttackStep = fastStep > GAIN_STEP ? fastStep : GAIN_STEP;
        vo.attackStep  = legacyAttackStep;
        vo.releaseStep = GAIN_STEP;

        if (isChrom) {
            vo.ampPhase = kAdsrAttack;
            vo.ampLevel = 0.0f;
            vo.ampAttackStep   = _msToStep(m_ampAttackMs);
            vo.ampDecayStep    = _msToStep(m_ampDecayMs);
            vo.ampSustainLevel = m_ampSustainLevel;
            vo.ampReleaseStep  = _msToStep(m_ampReleaseMs);

            vo.filterPhase = kAdsrAttack;
            vo.filterLevel = 0.0f;
            vo.filterAttackStep   = _msToStep(m_filterAttackMs);
            vo.filterDecayStep    = _msToStep(m_filterDecayMs);
            vo.filterSustainLevel = m_filterSustainLevel;
            vo.filterReleaseStep  = _msToStep(m_filterReleaseMs);
            vo.lpState = 0.0f;
            vo.filterAlpha = 0.0f;
            vo.filterAlphaLevel = -1.0f;
        }
        return slot;
    }

    static void _releaseChromVoice(Voice &vo)
    {
        if (vo.ampPhase != kAdsrIdle) vo.ampPhase = kAdsrRelease;
        if (vo.filterPhase != kAdsrIdle) vo.filterPhase = kAdsrRelease;
    }

    static void _releaseVoice(Voice &vo)
    {
        vo.pedalHeld = false;
        if (vo.isChrom) _releaseChromVoice(vo);
        else vo.target = 0.0f;
    }

    void _releaseNote(int note)
    {
        for (int v = 0; v < VOICES; v++)
            if (m_voice[v].active && m_voice[v].sustain && m_voice[v].note == note)
                _releaseVoice(m_voice[v]);
    }

    void _makeGranular(int slot, int note)
    {
        if (slot < 0) return;
        Voice &vo = m_voice[slot];
        vo.granular = true;
        vo.sustain = true;
        vo.note = note;
        float atk = _msToStep(m_ampAttackMs > kGrainAttackMinMs ? m_ampAttackMs : kGrainAttackMinMs);
        float rel = _msToStep(m_ampReleaseMs > kGrainReleaseMinMs ? m_ampReleaseMs : kGrainReleaseMinMs);
        if (vo.isChrom) {
            vo.ampAttackStep = atk;
            vo.ampReleaseStep = rel;
        } else {
            vo.attackStep = atk * vo.velGain;
            vo.releaseStep = rel * vo.velGain;
        }
    }

    void _noteOn(int note, int vel)
    {
        float velGain = (float)(vel < 1 ? 1 : (vel > 127 ? 127 : vel)) / 127.0f;
        int k = keyIndex(note);
        if (k >= 0 && m_drumLoaded[k]) {
            if (m_granOn) _releaseNote(note);
            int slot = _spawnVoice(SampleSrc{ nullptr, &m_drumM[k], m_drumOrigin[k] }, m_drumLen[k], 1.0, false, -1, false, velGain);
            if (m_granOn) _makeGranular(slot, note);
            return;
        }
        if (m_chromLoaded) {
            _releaseNote(note);
            double rate = pow(2.0, (double)(note - ROOT_NOTE) / 12.0);
            int slot = _spawnVoice(SampleSrc{ nullptr, &m_chromM, m_chromOrigin }, m_chromLen, rate, true, note, true, velGain);
            if (m_granOn) _makeGranular(slot, note);
        } else if (m_granOn) {
            _releaseNote(note);
            double rate = pow(2.0, (double)(note - ROOT_NOTE) / 12.0);
            int slot = _spawnVoice(SampleSrc{ m_grainLiveRing, nullptr }, kGrainLiveRingSpan, rate, true, note, true, velGain);
            _makeGranular(slot, note);
        }
    }

    void _noteOff(int note)
    {
        for (int v = 0; v < VOICES; v++) {
            Voice &vo = m_voice[v];
            if (!vo.active || !vo.sustain || vo.note != note) continue;
            if (m_sustainDown) vo.pedalHeld = true;
            else _releaseVoice(vo);
        }
    }

    void _sustain(bool down)
    {
        m_sustainDown = down;
        if (down) return;
        for (int v = 0; v < VOICES; v++)
            if (m_voice[v].active && m_voice[v].pedalHeld) _releaseVoice(m_voice[v]);
    }

    static bool _validPresetSlot(int slot) { return slot >= 0 && slot < PRESET_COPIES; }

    void _countPresetStoreFailure(int slot)
    {
        m_presetStoreFailures.fetch_add(1, std::memory_order_relaxed);
        m_presetStoreResult[slot].store(-1, std::memory_order_release);
    }

    void _startPresetStore(int slot, int key)
    {
        if (!_validPresetSlot(slot)) return;
        const bool recordingThisDrum = m_recActive && m_recTarget == key;
        if (m_presetJobSlot >= 0 || key < 0 || key >= NUM_DRUM || !m_drumLoaded[key] || recordingThisDrum) {
            _countPresetStoreFailure(slot);
            return;
        }
        m_presetStage.clear();
        m_presetJobSlot = slot;
        m_presetJobKey = key;
        m_presetJobChunk = 0;
        m_presetJobLen = m_drumLen[key];
        m_presetJobOrigin = m_drumOrigin[key];
        m_presetJobUsTotal = 0;
        m_presetJobUsMax = 0;
    }

    void _pumpPresetStore()
    {
        if (m_presetJobSlot < 0) return;
        const int key = m_presetJobKey;
        if (m_recActive && m_recTarget == key) { _abortPresetStore(); return; }
        const auto t0 = std::chrono::steady_clock::now();
        const int srcFirst = m_presetJobOrigin + (m_presetJobChunk << SamplePool::kChunkShift);
        const bool copied = m_presetStage.copyChunkFrom(m_drumM[key], srcFirst, m_presetJobChunk);
        const auto t1 = std::chrono::steady_clock::now();
        const uint32_t us = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
        m_presetJobUsTotal += us;
        if (us > m_presetJobUsMax) m_presetJobUsMax = us;
        if (!copied) { _abortPresetStore(); return; }
        m_presetJobChunk++;
        const int chunks = (m_presetJobLen + SamplePool::kChunkMask) >> SamplePool::kChunkShift;
        if (m_presetJobChunk >= chunks) _finishPresetStore();
    }

    void _finishPresetStore()
    {
        const int slot = m_presetJobSlot;
        _releaseVoicesUsingBuffer(SampleSrc{ nullptr, &m_presetM[slot] });
        m_presetM[slot].swapStorage(m_presetStage);
        m_presetStage.clear();
        m_presetLen[slot] = m_presetJobLen;
        m_presetFilled[slot] = true;
        m_presetStoreLastUs.store(m_presetJobUsTotal, std::memory_order_relaxed);
        m_presetStoreMaxBlockUs.store(m_presetJobUsMax, std::memory_order_relaxed);
        m_presetStoreCount.fetch_add(1, std::memory_order_relaxed);
        m_presetJobSlot = -1;
        m_presetStoreResult[slot].store(1, std::memory_order_release);
    }

    void _abortPresetStore()
    {
        const int slot = m_presetJobSlot;
        m_presetStage.clear();
        m_presetJobSlot = -1;
        _countPresetStoreFailure(slot);
    }

    void _cancelPresetStore(int slot)
    {
        m_presetStage.clear();
        m_presetJobSlot = -1;
        m_presetStoreResult[slot].store(-1, std::memory_order_release);
    }

    void _playPreset(int slot)
    {
        if (!_validPresetSlot(slot) || !m_presetFilled[slot]) return;
        _spawnVoice(SampleSrc{ nullptr, &m_presetM[slot] }, m_presetLen[slot], 1.0, false, -1, false, 1.0f);
    }

    void _clearPreset(int slot)
    {
        if (!_validPresetSlot(slot)) return;
        if (m_presetJobSlot == slot) _cancelPresetStore(slot);
        _releaseVoicesUsingBuffer(SampleSrc{ nullptr, &m_presetM[slot] });
        m_presetM[slot].clear();
        m_presetLen[slot] = 0;
        m_presetFilled[slot] = false;
    }

    void _drainEvents()
    {
        while (m_evTail != m_evHead) {
            uint8_t type = m_ev[m_evTail].type;
            int     note = m_ev[m_evTail].note;
            int     vel  = m_ev[m_evTail].vel;
            m_evTail = (m_evTail + 1) % EVENT_RING;
            switch (type) {
                case EV_NOTE_ON:      _noteOn(note, vel);  break;
                case EV_NOTE_OFF:     _noteOff(note);      break;
                case EV_REC_START:    _startRecord(note);  break;
                case EV_REC_STOP:     _stopRecord();       break;
                case EV_SUSTAIN:      _sustain(note != 0); break;
                case EV_PRESET_STORE: _startPresetStore(note, vel); break;
                case EV_PRESET_PLAY:  _playPreset(note);   break;
                case EV_PRESET_CLEAR: _clearPreset(note);  break;
                default: break;
            }
        }
    }

    float m_sr = (float)SR;
    PoolTrack m_chromM;
    int    m_chromLen;
    int    m_chromOrigin;
    volatile bool m_chromLoaded;

    PoolTrack m_drumM[NUM_DRUM];
    int    m_drumLen[NUM_DRUM];
    int    m_drumOrigin[NUM_DRUM];
    volatile bool m_drumLoaded[NUM_DRUM];

    PoolTrack m_presetM[PRESET_COPIES];
    PoolTrack m_presetStage;
    int    m_presetLen[PRESET_COPIES];
    volatile bool m_presetFilled[PRESET_COPIES];
    std::atomic<int> m_presetStoreResult[PRESET_COPIES];
    std::atomic<uint32_t> m_presetStoreCount{0};
    std::atomic<uint32_t> m_presetStoreFailures{0};
    std::atomic<uint32_t> m_presetStoreLastUs{0};
    std::atomic<uint32_t> m_presetStoreMaxBlockUs{0};
    int      m_presetJobSlot = -1;
    int      m_presetJobKey = -1;
    int      m_presetJobChunk = 0;
    int      m_presetJobLen = 0;
    int      m_presetJobOrigin = 0;
    uint32_t m_presetJobUsTotal = 0;
    uint32_t m_presetJobUsMax = 0;

    Voice    m_voice[VOICES];
    unsigned m_ageCtr;

    volatile bool m_recActive;
    int  m_recTarget;
    int  m_recPos;

    struct Ev { uint8_t type; int16_t note; int16_t vel; };
    volatile Ev m_ev[EVENT_RING];
    volatile unsigned m_evHead, m_evTail;

    float m_ampAttackMs;
    float m_ampDecayMs;
    float m_ampSustainLevel;
    float m_ampReleaseMs;
    float m_filterAttackMs;
    float m_filterDecayMs;
    float m_filterSustainLevel;
    float m_filterReleaseMs;
    bool  m_filterEngaged = true;
    float m_filterAlphaTable[kFilterAlphaSteps + 1] = {};

    void _recomputeFilterEngaged()
    {
        m_filterEngaged = (m_filterSustainLevel < 0.999f) || (m_filterAttackMs > 5.0f) || (m_filterDecayMs > 5.0f) || (m_filterReleaseMs > 5.0f);
    }

    static constexpr float kGrainGainCompReferenceWindowRms = 0.612372f;

    void _recomputeGrainGainComp()
    {
        float overlap = (m_grainMs * 0.001f) * m_grainRateHz;
        if (overlap < 1.0f) overlap = 1.0f;
        float windowRms = _grainWindowRmsLevel(m_envShape);
        if (windowRms < 0.05f) windowRms = 0.05f;
        float effectiveOverlap = overlap * (windowRms / kGrainGainCompReferenceWindowRms);
        if (effectiveOverlap < 1.0f) effectiveOverlap = 1.0f;
        m_grainGainComp = 1.0f / sqrtf(effectiveOverlap);
    }

    Grain    m_grains[MAX_GRAINS];
    bool     m_granOn;
    bool     m_sustainDown = false;
    float    m_grainMs;
    float    m_grainRateHz;
    float    m_pitchSprayCents;
    float    m_grainTransposeCents = 0.0f;
    float    m_posJitterMs;
    float    m_scanRate;
    float    m_reverseProb = 0.0f;
    float    m_envShape = 0.0f;
    float    m_grainWinLutBuf[2][129] = {{0.0f}, {0.0f}};
    std::atomic<int> m_grainWinLutLive{0};
    std::atomic<uint32_t> m_grainWinLutVersion{0};
    static const int kGrainWindowSnapshots = MAX_GRAINS + 1;
    float    m_grainWinSnapshots[kGrainWindowSnapshots][Grain::kWindowLutSize] = {};
    int      m_grainWinRefs[kGrainWindowSnapshots] = {};
    int      m_grainWinCurrent = -1;
    uint32_t m_grainWinSeen = 0;
    float    m_grainToneAlphaNorm = -1.0f;
    float    m_grainToneAlphaSr = 0.0f;
    float    m_grainToneAlpha = 1.0f;
    bool     m_grainRatiosValid = false;
    float    m_grainRatiosTranspose = 0.0f;
    double   m_grainTransposeRatio = 1.0;
    double   m_grainDegreeRatio[kGrainPitchQuantizeCount][kMaxGrainPitchDegrees] = {};
    float    m_grainGainComp = 1.0f;
    std::atomic<int> m_grainPitchQuantize{kGrainPitchContinuousSpray};
    int      m_perVoiceGrainBudget = MAX_GRAINS;
    uint32_t m_grainRngState = 2463534242u;
    float    m_grainLiveMix = 0.5f;
    float    m_grainToneNorm = 1.0f;
    float    m_grainFreeze = 0.0f;
    int      m_grainLiveWrite = 0;
    short    m_grainLiveRing[kGrainLiveRingLen] = {0};
};

}
#endif

#ifndef ALOOP_PRE_STAGE_H
#define ALOOP_PRE_STAGE_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "jump_smoother.h"
#include "repeat_turns.h"
#include "pitch_lock_guard.h"
#include "snacPeriodTracker.h"
#include "soladSnacOctaver.h"
#include "vowelFormant.h"

namespace aloop {

class PreStage {
public:
    static constexpr int kVoices = 6;
    static constexpr int kInputs = 3 + 2 * kVoices;
    static constexpr int kOutputs = 4;
    static constexpr int kPitchStageLatencySamples = 64;

    PreStage() = default;
    PreStage(const PreStage&) = delete;
    PreStage& operator=(const PreStage&) = delete;

    void init(int sampleRate, int blockSize) {
        const float rate = sampleRate < 1 ? 1.0f : (sampleRate > 192000 ? 192000.0f : (float)sampleRate);
        m_sampleRate = rate;
        m_blockSize = blockSize < 1 ? 1 : (blockSize > kMaxBlock ? kMaxBlock : blockSize);
        m_c1 = 44.1f / rate;
        m_c2 = 1.0f - m_c1;
        m_c3 = 10.0f / rate;
        m_c4 = 16.666666f / rate;
        m_c5 = expf(-(125.0f / rate));
        m_c6 = 1.0f - m_c5;
        m_c7 = 0.08f * rate;
        m_c8 = 1.0f / maxf(1.0f, 0.003f * rate);
        m_c9 = 1.0f / maxf(1.0f, 0.05f * rate);
        m_releaseSilentAfter = 0;
        while (1.0f - m_c9 * (float)m_releaseSilentAfter > 0.0f) m_releaseSilentAfter++;

        m_div = 0.0f;
        m_engaged = 0.0f;
        m_formant = 0.0f;
        m_hpCut = 0.0f;
        m_lpCut = 1.0f;
        m_lpRes = 0.0f;
        m_lpSlope = 0.0f;
        m_mlb = 0.0f;
        m_recordedBeats = 16.0f;
        m_semis = 0.0f;
        m_multimode = 0.0f;

        m_lead.reset();
        m_lead.setSampleRate(rate);
        m_bank.reset();
        m_bank.setSampleRate(rate);
        m_guard = PitchLockGuard();
        m_restore.reset();
        m_guard.setUpdateInterval((float)m_blockSize / rate);
        m_lingerBlocks = 0;
        m_following = false;
        m_followStarted = false;
        m_samplesSinceFold = 0;
        m_voiceTracker = nullptr;
        m_leadRawHz = 0.0f;
        m_ext = 0.0f;
        m_heldExt = 0.0f;
        m_everTrusted = false;
        m_extApplies = false;
        m_rawDetNoteFor = -1.0f;
        m_rawDetNote = 0.0f;
        m_confidentPeriod = 0.0f;
        m_confidentSerial = 0;
        m_firstBlock = true;

        for (int i = 0; i < kSoladRingSamples; i++) m_ring[i] = 0.0f;
        m_ringWritten = 0;
        m_ringCursor = 0;
        m_ringGap = kHistory;
        for (int v = 0; v < kVoices; v++) {
            Voice& voice = m_voices[v];
            voice.engine.reset();
            voice.engine.attachSharedRing(m_ring, &m_ringCursor);
            voice.engine.attachSharedTracker(&m_lead);
            voice.formant.reset();
            voice.formant.setAnalysisPhase(v, kVoices);
            voice.sibilance = SibilanceDetector();
            voice.gatePrev = 0.0f;
            voice.sinceAttack = 0.0f;
            voice.lastConvergedNote = 0.0f;
            voice.smoothedNote = 0.0f;
            voice.heldNote = 0.0f;
            voice.shift = 0.0f;
            voice.attackCount = 0.0f;
            voice.releaseCount = 0;
            voice.engageHold = 0.0f;
            voice.engaged = false;
            voice.scale = 1.0f;
            voice.formantDepth = 0.0f;
            voice.pendingPeriod = 0.0f;
            voice.pendingScale = 1.0f;
            voice.periodPending = false;
            voice.confidentSerialSeen = 0;
        }
        m_voiceTracker = &m_lead;
        m_voiceActive = 0.0f;
        m_freeSmooth = 0.0f;
        m_dryGate = 0.0f;

        m_mono.reset();
        m_monoScale = 1.0f;
        m_monoFormant = 0.0f;
        m_monoEngaged = false;
        m_monoSemisFor = 0.0f;
        m_monoScaleForSemis = 1.0f;

        for (int i = 0; i < kMicroRing; i++) m_microRing[i] = 0.0f;
        m_microIndex = 0;
        m_microActive = false;
        m_microSlice = 0;
        m_microTaken = 0;
        m_repeatTurns = RepeatTurns();
        m_microSeam.reset();
        m_monoSeam.reset();
        m_hpSeam.reset();
        m_hpCutNow = -1.0f;

        m_lpOneMinusCut = Smoother();
        m_lpG = Smoother();
        m_lpK12 = Smoother();
        m_lpSlopeS = Smoother();
        m_lpK24 = Smoother();
        m_lpGFor = -1.0f;
        m_lpGTarget = 0.0f;
        m_lpAimedCut = -1.0f;
        m_lpAimedRes = -1.0f;
        m_lpAimedSlope = -1.0f;
        m_lpRunning = false;
        m_lpLastInput = 0.0f;
        for (int k = 0; k < 2; k++) { m_lp12[k] = 0.0f; m_lpA[k] = 0.0f; m_lp24[k] = 0.0f; m_hp[k] = 0.0f; }
        m_hpRunning = false;
        m_hpCutFor = -1.0f;
        m_hpG = 0.0f;
        m_hpTwoOverD = 0.0f;
        m_hpGOverD = 0.0f;
        m_hpOutCoef = 0.0f;
    }

    void setRepeat(const RepeatDials& dials) { m_repeatTurns.set(dials); }

    template <class UI>
    void buildUserInterface(UI* ui) {
        ui->openVerticalBox("aloop_pre");
        ui->addNumEntry("DIV", &m_div, 0.0f, 0.0f, 16.0f, 1.0f);
        ui->addCheckButton("ENGAGED", &m_engaged);
        ui->addHorizontalSlider("FORMANT", &m_formant, 0.0f, -3.0f, 3.0f, 0.001f);
        ui->addHorizontalSlider("HPCUT", &m_hpCut, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("LPCUT", &m_lpCut, 1.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("LPRES", &m_lpRes, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("LPSLOPE", &m_lpSlope, 0.0f, 0.0f, 1.0f, 1.0f);
        ui->addNumEntry("MLB", &m_mlb, 0.0f, 0.0f, 4096.0f, 1.0f);
        ui->addNumEntry("RECORDEDBEATS", &m_recordedBeats, 16.0f, 1.0f, 128.0f, 1.0f);
        ui->addHorizontalSlider("SEMIS", &m_semis, 0.0f, -12.0f, 12.0f, 0.001f);
        ui->addCheckButton("fx/keys/multimode", &m_multimode);
        ui->closeBox();
    }

    void compute(int n, float** ins, float** outs) {
        for (int done = 0; done < n;) {
            const int len = n - done < kMaxBlock ? n - done : kMaxBlock;
            const float* in[kInputs];
            float* out[kOutputs];
            for (int c = 0; c < kInputs; c++) in[c] = ins[c] + done;
            for (int c = 0; c < kOutputs; c++) out[c] = outs[c] + done;
            computeBlock(len, in, out);
            done += len;
        }
    }

    float leadRawHz() const { return m_leadRawHz; }
    float leadAnchorHz() const { return m_guard.anchor(); }
    float extFreqDetHz() const { return m_ext; }
    bool analysing() const { return !m_lead.analysisPaused(); }
    void setContinuousAnalysis(bool on) { m_continuousAnalysis = on; }

private:
    static constexpr int kMaxBlock = 1024;
    static constexpr int kSubBlock = 16;
    static constexpr int kHistory = SnacPeriodTracker::HIST;
    static constexpr int kMicroRing = 96000;
    static constexpr int kMicroBlock = 64;
    static constexpr int kMicroRampBlocks = 16;
    static constexpr int kIndexWrapGuard = 2147483646;
    static constexpr int kCountCeiling = 1 << 30;
    static constexpr int64_t kFoldReleaseSamples = 192000;
    static constexpr float kExtFreqDetMaxHz = 1500.0f;
    static constexpr float kExtFreqTrustedAboveHz = 61.0f;
    static constexpr float kMinTrackHz = 60.0f;
    static constexpr float kConfidenceGate = 0.85f;
    static constexpr float kVoiceGain = 0.6f;
    static constexpr float kSibilanceBlend = 0.85f;
    static constexpr float kTanhClamp = 7.905311f;
    static constexpr float kSettledWithin = 1.0e-6f;
    static constexpr float kSemitoneOctaves = 0.083333336f;
    static constexpr float kFloatCounterCeiling = 16777216.0f;
    static constexpr float kLpBypassBelow = 0.005f;

    struct Voice {
        SoladSnacSharedRingEngine engine;
        LpcFormantShifter formant{48000.0f};
        SibilanceDetector sibilance;
        float gatePrev = 0.0f;
        float sinceAttack = 0.0f;
        float lastConvergedNote = 0.0f;
        float smoothedNote = 0.0f;
        float heldNote = 0.0f;
        float shift = 0.0f;
        float attackCount = 0.0f;
        int releaseCount = 0;
        float engageHold = 0.0f;
        bool engaged = false;
        float scale = 1.0f;
        float formantDepth = 0.0f;
        float pendingPeriod = 0.0f;
        float pendingScale = 1.0f;
        bool periodPending = false;
        uint32_t confidentSerialSeen = 0;
    };

    struct Smoother {
        float value = 0.0f;
        float drive = 0.0f;
        float target = 0.0f;
        bool settled = true;

        void aim(float newTarget, float newDrive) {
            if (newTarget == target && newDrive == drive) return;
            target = newTarget;
            drive = newDrive;
            settled = false;
        }

        void advance(int n, float pole) {
            if (settled) return;
            float y = value;
            for (int i = 0; i < n; i++) y = drive + pole * y;
            if (reachedRest(y, drive, pole)) {
                y = target;
                settled = true;
            }
            value = y;
        }
    };

    static bool reachedRest(float y, float drive, float pole) {
        const float rest = drive / (1.0f - pole);
        const float scale = rest > 1.0f ? rest : (rest < -1.0f ? -rest : 1.0f);
        const float off = y - rest;
        return off <= kSettledWithin * scale && off >= -kSettledWithin * scale;
    }

    struct Ramp {
        float from;
        float step;
        float at(int i) const { return from + step * (float)(i + 1); }
    };

    static float maxf(float a, float b) { return a > b ? a : b; }
    static float minf(float a, float b) { return a < b ? a : b; }

    static Ramp rampBetween(float from, float to, int n) {
        Ramp r;
        r.from = from;
        r.step = (to - from) / (float)n;
        return r;
    }

    static float svfGain(float g, float k) { return 1.0f / (1.0f + g * (g + k)); }

    static float tanhNumerator(float x2) {
        return x2 * (x2 * (x2 * (x2 * (x2 * (2.000188e-13f - 2.7607684e-16f * x2) + -8.604672e-11f) + 5.1222973e-08f) + 1.48572235e-05f) + 0.00063726195f) + 0.0048935246f;
    }

    static float tanhDenominator(float x2) {
        return x2 * (x2 * (1.1982584e-06f * x2 + 0.00011853471f) + 0.0022684347f) + 0.004893525f;
    }

    void computeBlock(int n, const float** in, float** out) {
        const float* dry = in[0];
        const float* loopSum = in[1];
        const float free = in[2][0];
        const bool fold = free != 0.0f;
        float notes[kVoices];
        float gates[kVoices];
        bool anyGateHigh = false;
        for (int v = 0; v < kVoices; v++) {
            notes[v] = in[3 + 2 * v][0];
            gates[v] = in[4 + 2 * v][0];
            anyGateHigh = anyGateHigh || gates[v] > 0.5f;
        }

        followOrFold(fold);
        steerAnalysis(anyGateHigh || m_voiceActive > 0.0f);
        SnacPeriodTracker& voiceTracker = m_following ? m_lead : m_bank;
        if (&voiceTracker != m_voiceTracker) {
            for (int v = 0; v < kVoices; v++) m_voices[v].engine.attachSharedTracker(&voiceTracker);
            m_voiceTracker = &voiceTracker;
        }

        const float* fsAt = advanceFreeSmooth(n, free);
        const float* sigIn = voiceInput(n, dry, loopSum, fsAt);

        const int boundary = (SnacPeriodTracker::BLOCK - voiceTracker.ticksIntoBlock()) % SnacPeriodTracker::BLOCK;
        const float confidenceBefore = voiceTracker.confidence();
        m_lead.tickBlock(dry, n);
        if (!m_following) m_bank.tickBlock(sigIn, n);
        const float confidenceAfter = voiceTracker.confidence();
        m_leadRawHz = m_lead.frequencyHz(m_sampleRate);
        if (!m_lead.analysisPaused()) {
            const float anchor = m_guard.update(m_leadRawHz);
            publishExt(m_restore.apply(anchor, m_leadRawHz, m_lead.octavesLow()));
        }
        if (!fold && m_samplesSinceFold < kFoldReleaseSamples) m_samplesSinceFold += n;

        adoptExt();
        const bool confident = voiceTracker.m_periodValid && voiceTracker.m_periodF > 0.0f && confidenceAfter >= kConfidenceGate;
        if (confident) {
            m_confidentPeriod = voiceTracker.m_periodF;
            m_confidentSerial++;
        }

        const bool wetSounds = runVoices(n, notes, gates, sigIn, voiceTracker, boundary, confidenceBefore, confidenceAfter, confident);
        const float* mono = runMono(n, dry);
        const float* chain = mixPreChain(n, gates, anyGateHigh, mono, fsAt, wetSounds, out[1]);
        const float* repeated = runMicrorepeat(n, chain);
        runFilters(n, repeated, out[0]);
        memcpy(out[2], out[0], sizeof(float) * (size_t)n);
        memcpy(out[3], loopSum, sizeof(float) * (size_t)n);
        m_firstBlock = false;
    }

    void publishExt(float hz) { m_ext = hz > kExtFreqDetMaxHz ? kExtFreqDetMaxHz : hz; }

    void adoptExt() {
        m_extApplies = m_ext > kExtFreqTrustedAboveHz;
        if (m_extApplies) m_heldExt = m_ext;
        m_everTrusted = m_everTrusted || m_extApplies;
        const float freqDet = maxf(kMinTrackHz, m_heldExt);
        if (freqDet != m_rawDetNoteFor) {
            m_rawDetNoteFor = freqDet;
            m_rawDetNote = 17.31234f * logf(0.0022727272f * maxf(20.0f, freqDet)) + 69.0f;
        }
    }

    void settleRestingVoicesOnCaughtUpPitch() {
        adoptExt();
        for (int v = 0; v < kVoices; v++) {
            Voice& voice = m_voices[v];
            if (!(voice.sinceAttack < m_c7)) voice.lastConvergedNote = m_rawDetNote;
            if (m_extApplies) voice.heldNote = voice.smoothedNote;
        }
    }

    void followOrFold(bool fold) {
        if (!m_followStarted) {
            m_followStarted = true;
            if (!fold) {
                m_bank.copyStateFrom(m_lead);
                m_samplesSinceFold = kFoldReleaseSamples;
                m_following = true;
            }
        }
        if (fold) {
            m_samplesSinceFold = 0;
            if (m_following) {
                m_bank.copyStateFrom(m_lead);
                m_following = false;
            }
        } else if (!m_following && m_samplesSinceFold >= kFoldReleaseSamples) {
            m_following = true;
        }
    }

    void steerAnalysis(bool voicesSound) {
        if (voicesSound) m_lingerBlocks = m_guard.warmUpdates();
        else if (m_lingerBlocks > 0) m_lingerBlocks--;
        const bool analyse = m_continuousAnalysis || voicesSound || m_lingerBlocks > 0;
        if (analyse == !m_lead.analysisPaused()) return;
        if (!analyse) {
            m_lead.pauseAnalysis();
            m_bank.pauseAnalysis();
            return;
        }
        const SnacPeriodTracker::CatchUp caught = m_lead.resumeAnalysis();
        if (!m_following) m_bank.resumeAnalysis();
        if (caught.detections == 0) return;
        m_guard.forgetAnchor();
        m_restore.reset();
        float restored = 0.0f;
        for (int k = 0; k < caught.detections; k++) {
            const int updates = caught.heldSamples[k] / m_blockSize;
            for (int u = 0; u < updates; u++) restored = m_restore.apply(m_guard.update(caught.hz[k]), caught.hz[k], caught.octavesLow[k]);
        }
        publishExt(restored);
        settleRestingVoicesOnCaughtUpPitch();
    }

    const float* advanceFreeSmooth(int n, float free) {
        if (m_freeSmooth == free) return nullptr;
        const float drive = m_c1 * free;
        float y = m_freeSmooth;
        for (int i = 0; i < n; i++) {
            y = drive + m_c2 * y;
            m_fsAt[i] = y;
        }
        m_freeSmooth = reachedRest(y, drive, m_c2) ? free : y;
        return m_fsAt;
    }

    const float* voiceInput(int n, const float* dry, const float* loopSum, const float* fsAt) {
        if (fsAt == nullptr) {
            if (m_freeSmooth == 0.0f) return dry;
            if (m_freeSmooth == 1.0f) return loopSum;
            const float fs = m_freeSmooth;
            for (int i = 0; i < n; i++) m_sigIn[i] = dry[i] * (1.0f - fs) + loopSum[i] * fs;
            return m_sigIn;
        }
        for (int i = 0; i < n; i++) m_sigIn[i] = dry[i] * (1.0f - fsAt[i]) + loopSum[i] * fsAt[i];
        return m_sigIn;
    }

    bool voiceIsIdle(const Voice& v, float gate) const {
        return gate == 0.0f && v.gatePrev == 0.0f && v.engageHold == 0.0f &&
               (v.attackCount == 0.0f || v.releaseCount >= m_releaseSilentAfter);
    }

    void restVoice(Voice& v, int n) {
        const float since = v.sinceAttack + (float)n;
        v.sinceAttack = since < kFloatCounterCeiling ? since : kFloatCounterCeiling;
        if (!(v.sinceAttack < m_c7)) v.lastConvergedNote = m_rawDetNote;
        if (m_extApplies) v.heldNote = v.smoothedNote;
        v.releaseCount = v.releaseCount < kCountCeiling - n ? v.releaseCount + n : kCountCeiling;
    }

    int stepVoiceControls(Voice& v, int n, float note, float gate, int boundary, float confidenceBefore, float confidenceAfter) {
        const float rawTerm = m_c6 * m_rawDetNote;
        int engagedCount = 0;
        bool engagedSoFar = true;
        float gatePrev = v.gatePrev;
        for (int i = 0; i < n; i++) {
            const bool edge = gate > gatePrev;
            v.sinceAttack = edge ? 0.0f : v.sinceAttack + 1.0f;
            if (!(v.sinceAttack < m_c7)) v.lastConvergedNote = m_rawDetNote;
            v.engageHold = gate > 0.5f ? 1.0f : maxf(0.0f, v.engageHold - m_c4);
            const bool engaged = v.engageHold > 0.0f;
            const float confidence = engaged ? (i <= boundary ? confidenceBefore : confidenceAfter) : 0.0f;
            if (edge) v.smoothedNote = (m_firstBlock && i == 0) ? note : v.lastConvergedNote;
            else if (m_extApplies && confidence >= kConfidenceGate) v.smoothedNote = m_c5 * v.smoothedNote + rawTerm;
            if (m_extApplies) v.heldNote = v.smoothedNote;
            else if (edge && !m_everTrusted) v.heldNote = note;
            const float shiftTarget = note - v.heldNote;
            v.shift = edge ? shiftTarget : m_c5 * v.shift + m_c6 * shiftTarget;
            v.attackCount = gate + v.attackCount * (gatePrev >= gate ? 1.0f : 0.0f);
            if (gate == 0.0f) {
                if (v.releaseCount < kCountCeiling) v.releaseCount++;
            } else {
                v.releaseCount = 0;
            }
            m_env[i] = maxf(0.0f, minf(m_c8 * v.attackCount, 1.0f) * (1.0f - m_c9 * (float)v.releaseCount));
            m_shiftAt[i] = v.shift;
            engagedSoFar = engagedSoFar && engaged;
            if (engagedSoFar) engagedCount++;
            gatePrev = gate;
        }
        v.gatePrev = gate;
        return engagedCount;
    }

    void prepareVoiceHistory(int n, const SnacPeriodTracker& source) {
        m_historyCount = kHistory - n;
        source.copyHistory(m_history, m_historyCount, n);
    }

    void writeVoiceRing(int n, const float* sigIn) {
        if (m_ringGap > 0) {
            const int primed = m_ringGap < m_historyCount ? m_ringGap : m_historyCount;
            const float* recent = m_history + (m_historyCount - primed);
            for (int k = 0; k < primed; k++) m_ring[(m_ringWritten - (uint32_t)(primed - k)) & kSoladRingMask] = recent[k];
        }
        for (int i = 0; i < n; i++) m_ring[(m_ringWritten + (uint32_t)i) & kSoladRingMask] = sigIn[i];
        m_ringGap = 0;
    }

    void shapeVoice(Voice& v, const float* input, float* wet, int len) {
        const bool shiftFormants = v.formantDepth != 0.0f;
        if (shiftFormants) v.formant.beginBlock(len);
        const bool locked = v.engine.periodOk();
        for (int i = 0; i < len; i++) {
            float y = wet[i];
            if (shiftFormants) y = v.formant.process(y);
            else v.formant.observe(y);
            const float sib = v.sibilance.update(input[i], locked);
            if (sib > 0.0f) y = y * (1.0f - sib * kSibilanceBlend) + input[i] * (sib * kSibilanceBlend);
            wet[i] = y;
        }
    }

    void setVoiceScale(Voice& v, float scale) {
        if (scale == v.scale) return;
        v.engine.setPitchScale(scale);
        v.scale = scale;
    }

    bool runVoices(int n, const float* notes, const float* gates, const float* sigIn, const SnacPeriodTracker& voiceTracker,
                   int boundary, float confidenceBefore, float confidenceAfter, bool confident) {
        bool anyActive = false;
        bool anyEngages = false;
        bool anyEngageEdge = false;
        bool idle[kVoices];
        for (int v = 0; v < kVoices; v++) {
            const Voice& voice = m_voices[v];
            idle[v] = voiceIsIdle(voice, gates[v]);
            anyActive = anyActive || !idle[v];
            const bool engages = gates[v] > 0.5f || voice.engageHold > 0.0f;
            anyEngages = anyEngages || engages;
            anyEngageEdge = anyEngageEdge || (engages && !voice.engaged);
        }
        m_historyCount = 0;
        if (anyEngages) {
            if (m_ringGap > 0 || anyEngageEdge) prepareVoiceHistory(n, voiceTracker);
            writeVoiceRing(n, sigIn);
        } else if (m_ringGap < kCountCeiling) {
            m_ringGap += n;
        }
        const uint32_t blockStart = m_ringWritten;
        m_ringWritten += (uint32_t)n;
        if (!anyActive) {
            for (int v = 0; v < kVoices; v++) restVoice(m_voices[v], n);
            return false;
        }
        memset(m_wetFirst, 0, sizeof(float) * (size_t)n);
        memset(m_wetRest, 0, sizeof(float) * (size_t)n);
        for (int v = 0; v < kVoices; v++) {
            Voice& voice = m_voices[v];
            if (idle[v]) {
                restVoice(voice, n);
                continue;
            }
            const int engagedCount = stepVoiceControls(voice, n, notes[v], gates[v], boundary, confidenceBefore, confidenceAfter);
            if (m_formant != voice.formantDepth) {
                voice.formantDepth = m_formant;
                voice.formant.setFormantOctaves(m_formant);
            }
            if (engagedCount > 0) {
                if (!voice.engaged) {
                    const float edgeScale = powf(2.0f, kSemitoneOctaves * m_shiftAt[0]);
                    setVoiceScale(voice, edgeScale);
                    if (voice.confidentSerialSeen != m_confidentSerial) {
                        voice.pendingPeriod = m_confidentPeriod;
                        voice.periodPending = true;
                    }
                    voice.pendingScale = edgeScale;
                    voice.engine.primeHistory(m_history, m_historyCount);
                    voice.engine.reengage();
                    voice.formant.resetFilterState();
                }
                for (int s = 0; s < engagedCount; s += kSubBlock) {
                    const int e = s + kSubBlock < engagedCount ? s + kSubBlock : engagedCount;
                    const float scale = powf(2.0f, kSemitoneOctaves * m_shiftAt[e - 1]);
                    setVoiceScale(voice, scale);
                    if (confident) {
                        voice.pendingPeriod = voiceTracker.m_periodF;
                        voice.pendingScale = scale;
                        voice.periodPending = true;
                    }
                    if (voice.periodPending) {
                        voice.formant.setOutputPeriodSamples(voice.pendingPeriod / voice.pendingScale);
                        voice.periodPending = false;
                    }
                    m_ringCursor = blockStart + (uint32_t)s;
                    voice.engine.processBlock(sigIn + s, m_shifted + s, e - s);
                    shapeVoice(voice, sigIn + s, m_shifted + s, e - s);
                }
                voice.confidentSerialSeen = m_confidentSerial;
            }
            voice.engaged = engagedCount == n;
            if (v == 0) {
                for (int i = 0; i < n; i++) {
                    const float y = i < engagedCount ? m_shifted[i] : sigIn[i];
                    m_wetFirst[i] = kVoiceGain * y * m_env[i];
                }
            } else {
                for (int i = 0; i < n; i++) {
                    const float y = i < engagedCount ? m_shifted[i] : sigIn[i];
                    m_wetRest[i] += y * m_env[i];
                }
            }
        }
        return true;
    }

    const float* runMono(int n, const float* dry) {
        if (m_semis != m_monoSemisFor) {
            m_monoSemisFor = m_semis;
            m_monoScaleForSemis = powf(2.0f, kSemitoneOctaves * m_semis);
        }
        if (m_monoScaleForSemis != m_monoScale) {
            m_mono.setPitchScale(m_monoScaleForSemis);
            m_monoScale = m_monoScaleForSemis;
        }
        if (m_formant != m_monoFormant) {
            m_mono.setFormantDepth(m_formant);
            m_monoFormant = m_formant;
        }
        const bool engaged = m_engaged >= 0.5f;
        if (engaged != m_monoEngaged) m_monoSeam.jump();
        if (!engaged) {
            m_monoEngaged = false;
            return seamless(m_monoSeam, dry, m_monoOut, n);
        }
        if (!m_monoEngaged) {
            const int primed = kHistory - n;
            m_lead.copyHistory(m_history, primed, n);
            m_mono.primeHistory(m_history, primed);
            m_mono.reengage();
            m_monoEngaged = true;
        }
        for (int s = 0; s < n; s += kSubBlock) {
            const int len = s + kSubBlock < n ? kSubBlock : n - s;
            m_mono.processBlock(dry + s, m_monoOut + s, len);
        }
        return seamless(m_monoSeam, m_monoOut, m_monoOut, n);
    }

    static const float* seamless(JumpSmoother& seam, const float* x, float* room, int n) {
        if (seam.resting()) {
            seam.pass(x[n - 1]);
            return x;
        }
        seam.process(x, room, n);
        return room;
    }

    const float* mixPreChain(int n, const float* gates, bool anyGateHigh, const float* mono, const float* fsAt,
                             bool wetSounds, float* loopWet) {
        const float gateSum = ((((gates[5] + gates[4]) + gates[3]) + gates[2]) + gates[0]) + gates[1];
        const float dryTarget = (1.0f - m_multimode) * (1.0f - minf(1.0f, gateSum));
        const float dryDrive = (m_c1 * (1.0f - m_multimode)) * (1.0f - minf(1.0f, gateSum));
        const bool dryMoves = m_dryGate != dryTarget;
        const bool activeMoves = !anyGateHigh && m_voiceActive > 0.0f;
        if (anyGateHigh) m_voiceActive = 1.0f;
        if (!wetSounds && !dryMoves) {
            if (activeMoves) advanceVoiceActive(n);
            memset(loopWet, 0, sizeof(float) * (size_t)n);
            if (m_dryGate == 1.0f) return mono;
            const float gain = m_dryGate;
            for (int i = 0; i < n; i++) m_chain[i] = gain * mono[i];
            return m_chain;
        }
        float dryGate = m_dryGate;
        float voiceActive = m_voiceActive;
        const float fsSettled = m_freeSmooth;
        for (int i = 0; i < n; i++) {
            if (dryMoves) dryGate = dryDrive + m_c2 * dryGate;
            if (activeMoves) voiceActive = maxf(0.0f, voiceActive - m_c3);
            float chain = dryGate * mono[i];
            if (wetSounds) {
                const float fs = fsAt ? fsAt[i] : fsSettled;
                const float x = maxf(-kTanhClamp, minf(kTanhClamp, m_wetFirst[i] + kVoiceGain * m_wetRest[i]));
                const float x2 = x * x;
                const float num = tanhNumerator(x2);
                const float den = tanhDenominator(x2);
                chain += (1.0f - fs) * voiceActive * x * num / den;
                loopWet[i] = fs * voiceActive * x * num / den;
            }
            m_chain[i] = chain;
        }
        if (!wetSounds) memset(loopWet, 0, sizeof(float) * (size_t)n);
        if (dryMoves && reachedRest(dryGate, dryDrive, m_c2)) dryGate = dryTarget;
        m_dryGate = dryGate;
        m_voiceActive = voiceActive;
        return m_chain;
    }

    void advanceVoiceActive(int n) {
        float voiceActive = m_voiceActive;
        for (int i = 0; i < n && voiceActive > 0.0f; i++) voiceActive = maxf(0.0f, voiceActive - m_c3);
        m_voiceActive = voiceActive;
    }

    const float* runMicrorepeat(int n, const float* live) {
        const float beats = maxf(1.0f, m_recordedBeats);
        const bool active = m_div != 0.0f && m_mlb >= beats;
        if (!active) {
            if (m_microActive) m_microSeam.jump();
            m_microActive = false;
            return seamless(m_microSeam, live, m_microOut, n);
        }
        const int beatBlocks = (int)floorf(m_mlb / beats + 0.5f);
        const int sliceBlocks = (int)floorf((float)(beatBlocks > 1 ? beatBlocks : 1) / maxf(1.0f, m_div) + 0.5f);
        const int sliceLenRaw = kMicroBlock * (sliceBlocks > 1 ? sliceBlocks : 1);
        const int sliceLen = sliceLenRaw < kMicroRing ? sliceLenRaw : kMicroRing;
        const int wholeSlices = sliceLen * (int)(1.0737418e+09f / (float)sliceLen);
        if (m_microActive && sliceLen != m_microSlice) {
            m_microSeam.jump();
            const bool stillTaking = m_microTaken == m_microIndex + 1;
            if (sliceLen > m_microTaken && !stillTaking) m_microActive = false;
        }
        m_microSlice = sliceLen;
        int index = m_microIndex;
        for (int i = 0; i < n; i++) {
            if (i == 0 && !m_microActive) index = 0;
            else index = index >= kIndexWrapGuard ? index + 1 - wholeSlices : index + 1;
            const float x = live[i];
            const bool capturing = index < sliceLen;
            float replayed;
            if (capturing) {
                m_microRing[index] = x;
                m_microTaken = index + 1;
                replayed = x;
                if (index == 0) m_repeatTurns.capture();
            } else {
                const int at = index % sliceLen;
                const bool turned = at == 0 && m_repeatTurns.beginRepeat();
                if (turned || (at == 0 && sliceLen >= 3 * JumpSmoother::kFade)) m_microSeam.jump();
                if (m_repeatTurns.plain()) {
                    replayed = m_microRing[at];
                } else {
                    if (at > 0 && m_repeatTurns.turnAt(at, sliceLen) != m_repeatTurns.turnAt(at - 1, sliceLen)) m_microSeam.jump();
                    replayed = m_repeatTurns.read(m_microRing, at, sliceLen);
                }
            }
            const int block = index / kMicroBlock;
            if (block >= kMicroRampBlocks) {
                m_microOut[i] = m_microSeam.next(replayed);
                continue;
            }
            const float wetStart = minf(1.0f, 0.0625f * (float)block);
            const float wetEnd = minf(1.0f, 0.0625f * (float)(block + 1));
            const float ramp = wetStart + 0.015625f * (wetEnd - wetStart) * (float)(index - kMicroBlock * block);
            m_microOut[i] = m_microSeam.next(x * (1.0f - ramp) + ramp * replayed);
        }
        m_microIndex = index;
        m_microActive = true;
        return m_microOut;
    }

    void aimLowpass() {
        const float cut = m_lpCut;
        const float res = m_lpRes;
        if (cut == m_lpAimedCut && res == m_lpAimedRes && m_lpSlope == m_lpAimedSlope) return;
        m_lpAimedCut = cut;
        m_lpAimedRes = res;
        m_lpAimedSlope = m_lpSlope;
        if (cut != m_lpGFor) {
            m_lpGFor = cut;
            m_lpGTarget = tanf(6.544984e-05f * minf(20.0f * powf(1000.0f, cut), 21600.0f));
        }
        m_lpOneMinusCut.aim(1.0f - cut, m_c1 * (1.0f - cut));
        m_lpG.aim(m_lpGTarget, m_c1 * m_lpGTarget);
        m_lpK12.aim(1.0f / (10.492893f * res + 0.70710677f), m_c1 / (10.492893f * res + 0.70710677f));
        m_lpSlopeS.aim(m_lpSlope, m_c1 * m_lpSlope);
        m_lpK24.aim(1.0f / (19.133436f * res + 1.3065629f), m_c1 / (19.133436f * res + 1.3065629f));
    }

    static float svfStep(float* state, float x, float g, float a) {
        const float v1 = a * (state[0] + g * (x - state[1]));
        const float v2 = state[1] + g * v1;
        state[0] = 2.0f * v1 - state[0];
        state[1] = 2.0f * v2 - state[1];
        return v2;
    }

    void runFilters(int n, const float* x, float* y) {
        aimLowpass();
        const float sFrom = m_lpOneMinusCut.value, gFrom = m_lpG.value, k12From = m_lpK12.value;
        const float slopeFrom = m_lpSlopeS.value, k24From = m_lpK24.value;
        m_lpOneMinusCut.advance(n, m_c2);
        m_lpG.advance(n, m_c2);
        m_lpK12.advance(n, m_c2);
        m_lpSlopeS.advance(n, m_c2);
        m_lpK24.advance(n, m_c2);
        const bool lowpass = sFrom > kLpBypassBelow || m_lpOneMinusCut.value > kLpBypassBelow;
        const float* stage = x;
        if (lowpass) {
            if (!m_lpRunning) {
                m_lp12[0] = 0.0f; m_lp12[1] = m_lpLastInput;
                m_lpA[0] = 0.0f; m_lpA[1] = m_lpLastInput;
                m_lp24[0] = 0.0f; m_lp24[1] = m_lpLastInput;
                m_lpRunning = true;
            }
            const float gTo = m_lpG.value;
            const Ramp s = rampBetween(sFrom, m_lpOneMinusCut.value, n);
            const Ramp g = rampBetween(gFrom, gTo, n);
            const Ramp slope = rampBetween(slopeFrom, m_lpSlopeS.value, n);
            const Ramp a12 = rampBetween(svfGain(gFrom, k12From), svfGain(gTo, m_lpK12.value), n);
            const Ramp aA = rampBetween(svfGain(gFrom, 1.847759f), svfGain(gTo, 1.847759f), n);
            const Ramp a24 = rampBetween(svfGain(gFrom, k24From), svfGain(gTo, m_lpK24.value), n);
            for (int i = 0; i < n; i++) {
                const float in = x[i];
                const float gi = g.at(i);
                const float lp12 = svfStep(m_lp12, in, gi, a12.at(i));
                const float lpA = svfStep(m_lpA, in, gi, aA.at(i));
                const float lp24 = svfStep(m_lp24, lpA, gi, a24.at(i));
                const float mix = lp12 + slope.at(i) * (lp24 - lp12);
                const float wet = minf(1.0f, maxf(0.0f, 100.0f * (s.at(i) - kLpBypassBelow)));
                y[i] = in + wet * (mix - in);
            }
            stage = y;
        } else {
            m_lpRunning = false;
        }
        m_lpLastInput = x[n - 1];
        glideHighpass();
        const bool highpass = m_hpCutNow > kHpBypassBelow;
        if (highpass != m_hpRunning) m_hpSeam.jump();
        if (!highpass) {
            m_hpRunning = false;
            const float* const open = seamless(m_hpSeam, stage, y, n);
            if (open != y) memcpy(y, open, sizeof(float) * (size_t)n);
            return;
        }
        if (m_hpCutNow != m_hpCutFor) {
            m_hpCutFor = m_hpCutNow;
            m_hpG = tanf(0.0013089969f * powf(1000.0f, m_hpCutNow));
            const float d = m_hpG * (m_hpG + 1.4142135f) + 1.0f;
            m_hpTwoOverD = 2.0f / d;
            m_hpGOverD = m_hpG / d;
            m_hpOutCoef = (-1.4142135f - m_hpG) / d;
        }
        if (!m_hpRunning) {
            m_hp[0] = 0.0f;
            m_hp[1] = 0.0f;
            m_hpRunning = true;
        }
        float s1 = m_hp[0], s2 = m_hp[1];
        for (int i = 0; i < n; i++) {
            const float in = stage[i];
            const float t = s1 + m_hpG * (in - s2);
            y[i] = in + m_hpOutCoef * t - s2;
            s1 = m_hpTwoOverD * t - s1;
            s2 = 2.0f * (s2 + m_hpGOverD * t) - s2;
        }
        m_hp[0] = s1;
        m_hp[1] = s2;
        seamless(m_hpSeam, y, y, n);
    }

    void glideHighpass() {
        if (m_hpCutNow == m_hpCut) return;
        const float asked = m_hpCut > kHpBypassBelow ? m_hpCut : 0.0f;
        if (m_hpCutNow < 0.0f) {
            m_hpCutNow = m_hpCut;
            return;
        }
        const float from = maxf(m_hpCutNow, kHpBypassBelow);
        const float moved = from + kHpGlidePerBlock * (asked - from);
        const bool arrived = fabsf(asked - moved) < kHpGlideSettled || (asked == 0.0f && moved <= kHpBypassBelow);
        m_hpCutNow = arrived ? m_hpCut : moved;
    }

    RepeatTurns m_repeatTurns;
    float m_div = 0.0f;
    float m_engaged = 0.0f;
    float m_formant = 0.0f;
    float m_hpCut = 0.0f;
    float m_lpCut = 1.0f;
    float m_lpRes = 0.0f;
    float m_lpSlope = 0.0f;
    float m_mlb = 0.0f;
    float m_recordedBeats = 16.0f;
    float m_semis = 0.0f;
    float m_multimode = 0.0f;

    float m_sampleRate = 48000.0f;
    int m_blockSize = 64;
    float m_c1 = 0.0f, m_c2 = 0.0f, m_c3 = 0.0f, m_c4 = 0.0f, m_c5 = 0.0f;
    float m_c6 = 0.0f, m_c7 = 0.0f, m_c8 = 0.0f, m_c9 = 0.0f;
    int m_releaseSilentAfter = 0;

    SnacPeriodTracker m_lead;
    SnacPeriodTracker m_bank;
    const SnacPeriodTracker* m_voiceTracker = nullptr;
    PitchLockGuard m_guard;
    OctaveRestore m_restore;
    bool m_continuousAnalysis = false;
    int m_lingerBlocks = 0;
    bool m_following = false;
    bool m_followStarted = false;
    int64_t m_samplesSinceFold = 0;
    float m_leadRawHz = 0.0f;
    float m_ext = 0.0f;
    float m_heldExt = 0.0f;
    bool m_everTrusted = false;
    bool m_extApplies = false;
    float m_rawDetNoteFor = -1.0f;
    float m_rawDetNote = 0.0f;
    float m_confidentPeriod = 0.0f;
    uint32_t m_confidentSerial = 0;
    bool m_firstBlock = true;

    Voice m_voices[kVoices];
    float m_ring[kSoladRingSamples];
    uint32_t m_ringWritten = 0;
    uint32_t m_ringCursor = 0;
    int m_ringGap = 0;
    float m_history[kHistory];
    int m_historyCount = 0;
    float m_voiceActive = 0.0f;
    float m_freeSmooth = 0.0f;
    float m_dryGate = 0.0f;

    EngineSoladSnac m_mono;
    float m_monoScale = 1.0f;
    float m_monoFormant = 0.0f;
    bool m_monoEngaged = false;
    float m_monoSemisFor = 0.0f;
    float m_monoScaleForSemis = 1.0f;

    float m_microRing[kMicroRing];
    int m_microIndex = 0;
    bool m_microActive = false;

    Smoother m_lpOneMinusCut;
    Smoother m_lpG;
    Smoother m_lpK12;
    Smoother m_lpSlopeS;
    Smoother m_lpK24;
    float m_lpGFor = -1.0f;
    float m_lpGTarget = 0.0f;
    float m_lpAimedCut = -1.0f;
    float m_lpAimedRes = -1.0f;
    float m_lpAimedSlope = -1.0f;
    bool m_lpRunning = false;
    float m_lpLastInput = 0.0f;
    float m_lp12[2] = {0.0f, 0.0f};
    float m_lpA[2] = {0.0f, 0.0f};
    float m_lp24[2] = {0.0f, 0.0f};
    float m_hp[2] = {0.0f, 0.0f};
    static constexpr float kHpBypassBelow = 0.01f;
    static constexpr float kHpGlidePerBlock = 0.2f;
    static constexpr float kHpGlideSettled = 1.0e-4f;
    bool m_hpRunning = false;
    float m_hpCutNow = -1.0f;
    JumpSmoother m_hpSeam;
    JumpSmoother m_monoSeam;
    JumpSmoother m_microSeam;
    int m_microSlice = 0;
    int m_microTaken = 0;
    float m_hpCutFor = -1.0f;
    float m_hpG = 0.0f;
    float m_hpTwoOverD = 0.0f;
    float m_hpGOverD = 0.0f;
    float m_hpOutCoef = 0.0f;

    float m_fsAt[kMaxBlock];
    float m_sigIn[kMaxBlock];
    float m_env[kMaxBlock];
    float m_shiftAt[kMaxBlock];
    float m_shifted[kMaxBlock];
    float m_wetFirst[kMaxBlock];
    float m_wetRest[kMaxBlock];
    float m_monoOut[kMaxBlock];
    float m_chain[kMaxBlock];
    float m_microOut[kMaxBlock];
};

}

#endif

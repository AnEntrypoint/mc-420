#ifndef ALOOP_SAMPLER_H
#define ALOOP_SAMPLER_H

#include <stdint.h>
#include <string.h>
#include <math.h>
#include <atomic>
#include <chrono>

#include "../flight_heard.h"
#include "../level_line.h"
#include "../relaxed_cell.h"
#include "../sample_pool.h"
#include "../seqlock_cell.h"
#include "../spsc_ring.h"
#include "coded_source.h"
#include "drum_bus.h"

namespace aloop {

class Sampler {
public:
    static const int SR             = 48000;
    static const int CHROM_MAX      = 5 * SR;
    static const int DRUM_MAX       = 2 * SR;
    static const int NUM_DRUM       = 25;
    static const int PRESET_COPIES  = 10;
    static const int STATE_SLOTS    = 10;
    static const int BANKS          = 3;
    static constexpr float SWITCH_FADE_MS = 10.0f;
    static const int kNoBank = -1;
    static const int BASE_NOTE      = 48;
    static const int ROOT_NOTE      = 60;
    static const int VOICES         = 16;
    static const int TAIL_SLOTS     = VOICES;
    static const int VOICE_SLOTS    = VOICES + TAIL_SLOTS;
    static const int RETRIGGER_FADE = 48;
    static const uint32_t HAT_CHOKE_KEYS = (1u << 6) | (1u << 8) | (1u << 10) | (1u << 17);
    static const int EVENT_RING     = 256;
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
                  EV_PRESET_STORE, EV_PRESET_PLAY, EV_PRESET_CLEAR,
                  EV_STATE_STORE, EV_STATE_APPLY, EV_STATE_CLEAR, EV_STATE_ADOPT,
                  EV_CLEAR_DRUMS, EV_KEYS_TRIAL, EV_KEYS_KEEP };

    struct Ev { uint8_t type; int16_t note; int16_t vel; };
    using EventRing = SpscRing<Ev, EVENT_RING>;

    struct TimedNote {
        int offset;
        bool on;
        uint8_t note;
        uint8_t velocity;
    };

    struct SampleSrc {
        const short* flat = nullptr;
        const ClipTrack* track = nullptr;
        int origin = 0;
        float at(int i) const { return flat ? (float)flat[i] : track->read(origin + i); }
    };

    struct Clip {
        ClipTrack track;
        int len = 0;
        int origin = 0;
        CodedDrum coded;
        RelaxedCell<bool> loaded{false};

        void clear()
        {
            loaded = false;
            coded = CodedDrum{};
            len = 0;
            origin = 0;
            track.clear();
        }

        void shareFrom(const Clip &other)
        {
            if (!other.loaded) { clear(); return; }
            track.shareFrom(other.track);
            len = other.len;
            origin = other.origin;
            coded = other.coded;
            loaded = true;
        }

        void swap(Clip &other)
        {
            track.swap(other.track);
            std::swap(len, other.len);
            std::swap(origin, other.origin);
            std::swap(coded, other.coded);
            const bool wasLoaded = loaded;
            loaded = other.loaded;
            other.loaded = wasLoaded;
        }

        SampleSrc source() const { return SampleSrc{ nullptr, &track, origin }; }
    };

    struct Bank {
        Clip chrom;
        Clip drum[NUM_DRUM];

        void reserve(SamplePool *pool)
        {
            chrom.track.reserve(pool, CHROM_MAX);
            for (Clip &d : drum) d.track.reserve(pool, DRUM_MAX);
        }

        void clear()
        {
            chrom.clear();
            for (Clip &d : drum) d.clear();
        }

        void shareFrom(const Bank &other)
        {
            chrom.shareFrom(other.chrom);
            for (int k = 0; k < NUM_DRUM; k++) drum[k].shareFrom(other.drum[k]);
        }

        void swap(Bank &other)
        {
            chrom.swap(other.chrom);
            for (int k = 0; k < NUM_DRUM; k++) drum[k].swap(other.drum[k]);
        }

        bool empty() const
        {
            if (chrom.loaded) return false;
            for (const Clip &d : drum) if (d.loaded) return false;
            return true;
        }
    };

    Sampler()
    {
        for (Bank &b : m_bank) b.reserve(&samplePool());
        for (Bank &b : m_state) b.reserve(&samplePool());
        for (int s = 0; s < PRESET_COPIES; s++) {
            m_preset[s].track.reserve(&samplePool(), DRUM_MAX);
            m_presetStoreResult[s].store(0, std::memory_order_relaxed);
        }
        m_takeKeys.track.reserve(&samplePool(), CHROM_MAX);
        m_takeDrum.track.reserve(&samplePool(), DRUM_MAX);
        for (int h = 0; h < kRetiredClips; h++) {
            m_retired[h].track.reserve(&samplePool(), h < kRetiredDrumClips ? DRUM_MAX : CHROM_MAX);
            m_retiredHeld[h] = false;
        }

        for (int v = 0; v < VOICE_SLOTS; v++) m_voice[v].active = false;
        for (int &key : m_codedKey) key = -1;
        m_ageCtr = 0;

        m_recTarget = -2;
        m_recPos    = 0;

        const Envelopes usual;
        m_ampAttackMs     = usual.ampAttackMs;
        m_ampDecayMs      = usual.ampDecayMs;
        m_ampSustainLevel = usual.ampSustain;
        m_ampReleaseMs    = usual.ampReleaseMs;
        m_filterAttackMs     = usual.filterAttackMs;
        m_filterDecayMs      = usual.filterDecayMs;
        m_filterSustainLevel = usual.filterSustain;
        m_filterReleaseMs    = usual.filterReleaseMs;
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
        for (int v = 0; v < VOICE_SLOTS; v++) { m_voice[v].grainAccum = 0.0; m_voice[v].grainCount = 0; }
    }

    ~Sampler()
    {
    }

    bool pushEvent(EvType type, int note, int vel)
    {
        if (m_events.push(Ev{ (uint8_t)type, (int16_t)note, (int16_t)vel })) return true;
        _bump(m_droppedEvents);
        return false;
    }

    uint32_t droppedEvents() const { return m_droppedEvents.load(std::memory_order_relaxed); }
    uint32_t handledEvents() const { return m_handledEvents.load(std::memory_order_relaxed); }
    uint32_t voiceSteals() const { return m_voiceSteals.load(std::memory_order_relaxed); }
    uint32_t voiceCuts() const { return m_voiceCuts.load(std::memory_order_relaxed); }
    uint32_t refusedNotes() const { return m_refusedNotes.load(std::memory_order_relaxed); }

    void setChokeKeys(uint32_t keyMask) { m_chokeKeys.store(keyMask, std::memory_order_relaxed); }
    uint32_t chokeKeys() const { return m_chokeKeys.load(std::memory_order_relaxed); }
    void setRingingKeys(uint32_t keyMask) { m_ringingKeys.store(keyMask, std::memory_order_relaxed); }
    uint32_t ringingKeys() const { return m_ringingKeys.load(std::memory_order_relaxed); }

    bool presetFilled(int slot) const { return _validPresetSlot(slot) && m_preset[slot].loaded; }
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

    bool empty() const { return _live().empty(); }
    void shareLiveBank(Bank &out) const { out.shareFrom(_live()); }
    void shareStateBank(int slot, Bank &out) const
    {
        if (stateFilled(slot)) out.shareFrom(m_state[slot]);
        else out.clear();
    }
    void setCodedPlayer(CodedPlayer *player) { m_coded = player; }
    void setDrumBus(DrumBus *bus) { m_drumBus = bus; }

    void setDrumShape(int semitones, float decay)
    {
        const float d = decay < 0.0f ? 0.0f : decay > 1.0f ? 1.0f : decay;
        if (semitones == m_drumSemitones && d == m_drumDecay) return;
        m_drumSemitones = semitones;
        m_drumDecay = d;
        m_drumRatio = semitones == 0 ? 1.0 : pow(2.0, (double)semitones / 12.0);
        m_drumFall = d == 0.0f ? 1.0f : expf(-d / (m_sr * (kDrumShortestSeconds * d + kDrumMiddleSeconds * (1.0f - d))));
        if (m_coded) m_coded->shape(semitones, d);
    }

    void fadeOutAll()
    {
        _stopRecord();
        for (Voice &vo : m_voice) if (vo.active) _fadeOutForSwitch(vo);
        _quietCoded();
    }

    void adoptPerformance(Bank &live, Bank (&states)[STATE_SLOTS], uint32_t filledStates, Clip (&drums)[PRESET_COPIES])
    {
        for (int v = 0; v < VOICE_SLOTS; v++) if (m_voice[v].active) _silence(v);
        _quietCoded();
        _live().swap(live);
        for (int s = 0; s < STATE_SLOTS; s++) m_state[s].swap(states[s]);
        for (int p = 0; p < PRESET_COPIES; p++) m_preset[p].swap(drums[p]);
        m_stateFilled.store(filledStates, std::memory_order_release);
        m_fadingBanks = true;
        _prepareCoded();
    }

    void playBank(const Bank &bank) { _switchTo(bank); }

    void offerState(int slot, Bank &bank)
    {
        if (!_validStateSlot(slot)) return;
        m_offered[slot].store(&bank, std::memory_order_release);
        pushEvent(EV_STATE_ADOPT, slot, 0);
    }

    void shareStoredDrum(int slot, Clip &out) const { if (_validPresetSlot(slot)) out.shareFrom(m_preset[slot]); }
    bool stateFilled(int slot) const { return _validStateSlot(slot) && (m_stateFilled.load(std::memory_order_acquire) >> slot & 1u); }
    uint32_t stateFilledMask() const { return m_stateFilled.load(std::memory_order_relaxed); }
    uint32_t stateSwitchCount() const { return m_stateSwitches.load(std::memory_order_relaxed); }
    uint32_t stateMaxUs() const { return m_stateMaxUs.load(std::memory_order_relaxed); }

    bool chromaticLoaded() const { return _live().chrom.loaded; }
    bool drumLoaded(int keyIdx) const
    {
        return (keyIdx >= 0 && keyIdx < NUM_DRUM) ? _live().drum[keyIdx].loaded : false;
    }
    static int keyIndex(int note)
    {
        return (note >= BASE_NOTE && note < BASE_NOTE + NUM_DRUM) ? (note - BASE_NOTE) : -1;
    }

    void setAmpAttackMs(float ms)  { m_ampAttackMs  = _clampMs(ms); }
    void setAmpDecayMs(float ms)   { m_ampDecayMs   = _clampMs(ms); }
    void setAmpSustain(float v01)  { m_ampSustainLevel = _clamp01(v01); }
    void setAmpReleaseMs(float ms) { m_ampReleaseMs = _clampMs(ms); }

    struct Envelopes {
        float ampAttackMs = 0.0f, ampDecayMs = 50.0f, ampSustain = 1.0f, ampReleaseMs = 1000.0f / 48.0f;
        float filterAttackMs = 0.0f, filterDecayMs = 0.0f, filterSustain = 1.0f, filterReleaseMs = 0.0f;
    };

    Envelopes envelopes() const
    {
        return Envelopes{ m_ampAttackMs, m_ampDecayMs, m_ampSustainLevel, m_ampReleaseMs,
                          m_filterAttackMs, m_filterDecayMs, m_filterSustainLevel, m_filterReleaseMs };
    }

    void setEnvelopes(const Envelopes &e)
    {
        setAmpAttackMs(e.ampAttackMs);
        setAmpDecayMs(e.ampDecayMs);
        setAmpSustain(e.ampSustain);
        setAmpReleaseMs(e.ampReleaseMs);
        setFilterAttackMs(e.filterAttackMs);
        setFilterDecayMs(e.filterDecayMs);
        setFilterSustain(e.filterSustain);
        setFilterReleaseMs(e.filterReleaseMs);
    }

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

    void setDrumLevel(float level) { m_drumLevel.aimAt(level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level); }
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
        GrainWindow window;
        for (int i = 0; i < Grain::kWindowLutSize; i++) {
            float winPhase = (float)i / (float)(Grain::kWindowLutSize - 1);
            window.at[i] = _grainWindow(winPhase, m_envShape);
        }
        m_grainWindow.writeExclusive(window);
    }

    void captureBlock(const int *in, int n)
    {
        if (!m_recActive.load(std::memory_order_relaxed)) return;
        Clip *clip = _take();
        if (!clip) return;
        const int storable = clip->track.maxSamples();
        int16_t converted[kCaptureRun];
        for (int i = 0; i < n;) {
            if (m_recPos >= storable) { m_recActive.store(false, std::memory_order_relaxed); break; }
            int run = n - i;
            const int chunkRoom = ClipTrack::kChunkSamples - (m_recPos & ClipTrack::kChunkMask);
            if (run > chunkRoom) run = chunkRoom;
            if (run > storable - m_recPos) run = storable - m_recPos;
            if (run > kCaptureRun) run = kCaptureRun;
            for (int k = 0; k < run; k++) converted[k] = _clip16(in[i + k]);
            if (clip->track.writeRange(m_recPos, converted, run) != 0) {
                int stored = 0;
                while (converted[stored] == 0) stored++;
                m_recPos += stored;
                m_recActive.store(false, std::memory_order_relaxed);
                break;
            }
            m_recPos += run;
            i += run;
        }
        clip->len = m_recPos;
    }

    void renderInto(float *mixInto, int n, const TimedNote *notes = nullptr, int noteCount = 0)
    {
        _drainEvents();
        int next = 0;
        _renderTimed(mixInto, 0, n, true, notes, noteCount, next);
        _afterBlock();
    }

    void renderInto(int *inout, int n, const TimedNote *notes = nullptr, int noteCount = 0)
    {
        _drainEvents();
        int next = 0;
        int base = 0;
        do {
            const int end = n - base > kIntBridgeFrames ? base + kIntBridgeFrames : n;
            float mix[kIntBridgeFrames];
            for (int i = 0; i < end - base; i++) mix[i] = 0.0f;
            _renderTimed(mix, base, end, end == n, notes, noteCount, next);
            for (int i = 0; i < end - base; i++) inout[base + i] += (int)lrintf(mix[i] * 32768.0f);
            base = end;
        } while (base < n);
        _afterBlock();
    }

    bool playsNote(int note) const
    {
        const int k = keyIndex(note);
        const Bank &bank = _live();
        return (k >= 0 && bank.drum[k].loaded) || bank.chrom.loaded || m_granOn;
    }

    bool recording() const   { return m_recActive.load(std::memory_order_relaxed); }
    int  recLen() const      { return m_recPos; }
    int  drumLoadedCount() const
    {
        int c = 0; for (const Clip &d : _live().drum) if (d.loaded) c++;
        return c;
    }
    int  activeVoices() const
    {
        int c = 0; for (int v = 0; v < VOICE_SLOTS; v++) if (m_voice[v].active) c++;
        if (m_coded && m_coded->sounding()) c++;
        return c;
    }

private:
    static constexpr float kFullScalePerInt = 1.0f / 32768.0f;
    static const int kIntBridgeFrames = 256;
    static constexpr int kDrumSpan = 64;
    static constexpr float kDrumShortestSeconds = 0.02f, kDrumMiddleSeconds = 0.25f;
    static constexpr float kDrumFallDone = 1.0e-4f;

    void _renderTimed(float *mix, int base, int end, bool lastSpan, const TimedNote *notes, int noteCount, int &next)
    {
        int from = base;
        for (; next < noteCount; next++) {
            const TimedNote &tn = notes[next];
            if (!lastSpan && tn.offset >= end) break;
            const int at = tn.offset < from ? from : tn.offset > end ? end : tn.offset;
            if (at > from) _renderVoices(mix + (from - base), at - from);
            from = at;
            if (tn.on) _noteOn(tn.note, tn.velocity);
            else _noteOff(tn.note);
        }
        if (from < end) _renderVoices(mix + (from - base), end - from);
    }

    void _afterBlock()
    {
        if (m_fadingBanks) _releaseSilentBanks();
        if (m_anyRetiredHeld) _releaseUnreadRetiredClips();
    }

    void _renderVoices(float *mix, int n)
    {
        _recomputePerVoiceGrainBudget();
        const bool coded = m_coded && m_coded->working();
        const bool bus = m_drumBus && !m_drumBus->resting();
        if (!bus && m_drumLevel.restsAt(1.0f)) {
            _renderVoicesOf([](const Voice &) { return true; }, mix, n);
            if (coded) m_coded->addTo(mix, n);
            return;
        }
        _renderVoicesOf([](const Voice &vo) { return vo.isChrom; }, mix, n);
        for (int done = 0; done < n; done += kDrumSpan) {
            const int span = n - done < kDrumSpan ? n - done : kDrumSpan;
            float drums[kDrumSpan] = {};
            _renderVoicesOf([](const Voice &vo) { return !vo.isChrom; }, drums, span);
            if (coded) m_coded->addTo(drums, span);
            if (bus) {
                float level[kDrumSpan];
                for (int i = 0; i < span; i++) level[i] = m_drumLevel.next();
                m_drumBus->process(drums, level, span);
                for (int i = 0; i < span; i++) mix[done + i] += drums[i];
            } else {
                for (int i = 0; i < span; i++) mix[done + i] += drums[i] * m_drumLevel.next();
            }
        }
    }

    template <class Wanted>
    void _renderVoicesOf(Wanted wanted, float *mix, int n)
    {
        for (int v = 0; v < VOICE_SLOTS; v++) {
            Voice &vo = m_voice[v];
            if (!vo.active || !wanted(vo)) continue;

            if (vo.granular) {
                _renderGranularVoice(v, mix, n);
                continue;
            }

            if (vo.isChrom) {
                _renderChromaticVoice(vo, mix, n);
                continue;
            }

            if (m_drumRatio == 1.0 && m_drumFall == 1.0f && vo.fall == 1.0f) _renderOneShotVoice(vo, mix, n);
            else _renderShapedOneShot(vo, mix, n);
        }
    }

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
        int    bank;
        int    len;
        double pos;
        double rate;
        bool   sustain;
        bool   pedalHeld;
        int    note;
        int    drumKey = -1;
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
        float  fall;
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
        const ClipTrack *track;
        int origin;
        int len;
        int slot = -1;
        const PooledInt16 *chunk = nullptr;

        SourceReader(const SampleSrc &src, int length) : flat(src.flat), track(src.track), origin(src.origin), len(length) {}

        float at(int i) { return flat ? (float)flat[i] : track->read(origin + i); }

        bool chunkTaps(int first, float *out)
        {
            const int phys = origin + first;
            const int sl = phys >> ClipTrack::kChunkShift;
            if (sl != ((phys + 3) >> ClipTrack::kChunkShift)) return false;
            if (sl != slot) { slot = sl; chunk = track->chunkAt(sl); }
            if (!chunk) { out[0] = out[1] = out[2] = out[3] = 0.0f; return true; }
            const PooledInt16 *p = chunk + (phys & ClipTrack::kChunkMask);
            out[0] = (float)p[0]; out[1] = (float)p[1]; out[2] = (float)p[2]; out[3] = (float)p[3];
            return true;
        }

        bool chunkPair(int first, float &a, float &b)
        {
            const int phys = origin + first;
            const int sl = phys >> ClipTrack::kChunkShift;
            if (sl != ((phys + 1) >> ClipTrack::kChunkShift)) return false;
            if (sl != slot) { slot = sl; chunk = track->chunkAt(sl); }
            if (!chunk) { a = b = 0.0f; return true; }
            const PooledInt16 *p = chunk + (phys & ClipTrack::kChunkMask);
            a = (float)p[0]; b = (float)p[1];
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
            const float slope = 0.5f * (s[2] - s[0]);
            const float curve = s[0] - 2.5f * s[1] + 2.0f * s[2] - 0.5f * s[3];
            const float twist = 0.5f * (s[3] - s[0]) + 1.5f * (s[1] - s[2]);
            return ((twist * frac + curve) * frac + slope) * frac + s[1];
        }
    };

    void _renderChromaticVoice(Voice &vo, float *mix, int n)
    {
        SourceReader reader(vo.M, vo.len);
        const double last = (double)(vo.len - 1);
        const bool unitRate = vo.rate == 1.0;
        const float outScale = vo.velGain * kFullScalePerInt;
        const bool filtered = m_filterEngaged;
        for (int i = 0; i < n; i++) {
            if (vo.pos >= last && vo.ampPhase != kAdsrRelease && vo.ampPhase != kAdsrIdle) {
                vo.ampPhase = kAdsrRelease;
                vo.filterPhase = kAdsrRelease;
            }

            float sm = unitRate ? reader.linear(vo.pos) : reader.cubic(vo.pos);

            _advanceEnv(vo.ampPhase, vo.ampLevel, vo.ampAttackStep, vo.ampDecayStep, vo.ampSustainLevel, vo.ampReleaseStep);
            if (filtered) {
                _advanceEnv(vo.filterPhase, vo.filterLevel, vo.filterAttackStep, vo.filterDecayStep, vo.filterSustainLevel, vo.filterReleaseStep);
                if (vo.filterLevel != vo.filterAlphaLevel) {
                    vo.filterAlpha = _filterAlphaAt(vo.filterLevel);
                    vo.filterAlphaLevel = vo.filterLevel;
                }
                vo.lpState += vo.filterAlpha * (sm - vo.lpState);
                sm = vo.lpState;
            }

            mix[i] += sm * vo.ampLevel * outScale;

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
        const int chunkLeft = ClipTrack::kChunkSamples - (phys & ClipTrack::kChunkMask);
        return run < chunkLeft ? run : chunkLeft;
    }

    void _renderOneShotVoice(Voice &vo, float *mix, int n)
    {
        SourceReader reader(vo.M, vo.len);
        const bool unitRate = vo.rate == 1.0;
        for (int i = 0; i < n;) {
            const int run = _steadyOneShotRun(vo, n - i);
            if (run > 0) {
                const int phys = vo.M.origin + (int)vo.pos;
                const PooledInt16 *chunk = vo.M.track->chunkAt(phys >> ClipTrack::kChunkShift);
                if (chunk) {
                    const PooledInt16 *src = chunk + (phys & ClipTrack::kChunkMask);
                    const float g = vo.gain * kFullScalePerInt;
                    float *out = mix + i;
                    for (int k = 0; k < run; k++) out[k] += (float)src[k] * g;
                }
                vo.pos += (double)run;
                i += run;
                continue;
            }

            if (vo.pos >= (double)(vo.len - 1)) { vo.target = 0.0f; }

            float sm = unitRate ? reader.linear(vo.pos) : reader.cubic(vo.pos);

            if (vo.gain < vo.target)      { vo.gain += vo.attackStep;  if (vo.gain > vo.target) vo.gain = vo.target; }
            else if (vo.gain > vo.target) { vo.gain -= vo.releaseStep; if (vo.gain < vo.target) vo.gain = vo.target; }

            mix[i] += sm * (vo.gain * kFullScalePerInt);

            vo.pos += vo.rate;
            if (vo.gain <= 0.0f && vo.target == 0.0f) { vo.active = false; return; }
            i++;
        }
    }

    __attribute__((noinline)) void _renderShapedOneShot(Voice &vo, float *mix, int n)
    {
        SourceReader reader(vo.M, vo.len);
        const double rate = vo.rate * m_drumRatio;
        const bool unitRate = rate == 1.0;
        for (int i = 0; i < n; i++) {
            if (vo.pos >= (double)(vo.len - 1)) { vo.target = 0.0f; }

            const float sm = unitRate ? reader.linear(vo.pos) : reader.cubic(vo.pos);

            if (vo.gain < vo.target)      { vo.gain += vo.attackStep;  if (vo.gain > vo.target) vo.gain = vo.target; }
            else if (vo.gain > vo.target) { vo.gain -= vo.releaseStep; if (vo.gain < vo.target) vo.gain = vo.target; }

            vo.fall *= m_drumFall;
            mix[i] += sm * (vo.gain * vo.fall * kFullScalePerInt);
            if (vo.fall < kDrumFallDone) { vo.active = false; return; }

            vo.pos += rate;
            if (vo.gain <= 0.0f && vo.target == 0.0f) { vo.active = false; return; }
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
        for (int v = 0; v < VOICE_SLOTS; v++)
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
        const uint32_t version = m_grainWindow.publishedWrites();
        if (version == m_grainWinSeen) return m_grainWinCurrent;
        int slot = 0;
        while (slot < kGrainWindowSnapshots - 1 && m_grainWinRefs[slot] > 0) slot++;
        if (!m_grainWindow.tryRead(m_grainWinSnapshots[slot])) return m_grainWinCurrent;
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

    void _silence(int vSlot)
    {
        m_voice[vSlot].active = false;
        _killGrainsOwnedByVoice(vSlot);
    }

    bool _trackRead(const ClipTrack *track) const
    {
        for (const Voice &vo : m_voice) if (vo.active && vo.M.track == track) return true;
        for (const Grain &gr : m_grains) if (gr.active && gr.M.track == track) return true;
        return false;
    }

    void _silenceReadersOf(const ClipTrack *track)
    {
        for (int v = 0; v < VOICE_SLOTS; v++) if (m_voice[v].active && m_voice[v].M.track == track) _silence(v);
        for (int g = 0; g < MAX_GRAINS; g++) {
            Grain &gr = m_grains[g];
            if (!gr.active || gr.M.track != track) continue;
            _retireGrain(gr);
            _removeGrainIdxFromVoice(gr.voiceSlot, g);
        }
    }

    int _freeRetiredClip(int maxSamples) const
    {
        for (int h = 0; h < kRetiredClips; h++)
            if (!m_retiredHeld[h] && m_retired[h].track.maxSamples() == maxSamples) return h;
        return -1;
    }

    void _retire(Clip &clip)
    {
        if (!_trackRead(&clip.track)) { clip.clear(); return; }
        const int h = _freeRetiredClip(clip.track.maxSamples());
        if (h < 0) {
            _silenceReadersOf(&clip.track);
            _bump(m_voiceCuts);
            clip.clear();
            return;
        }
        Clip &holder = m_retired[h];
        holder.swap(clip);
        m_retiredHeld[h] = true;
        m_anyRetiredHeld = true;
        for (Voice &vo : m_voice) {
            if (!vo.active || vo.M.track != &clip.track) continue;
            vo.M.track = &holder.track;
            vo.bank = kNoBank;
            _fadeOutForSwitch(vo);
        }
        for (Grain &gr : m_grains) if (gr.active && gr.M.track == &clip.track) gr.M.track = &holder.track;
    }

    void _releaseUnreadRetiredClips()
    {
        bool held = false;
        for (int h = 0; h < kRetiredClips; h++) {
            if (!m_retiredHeld[h]) continue;
            if (_trackRead(&m_retired[h].track)) { held = true; continue; }
            m_retired[h].clear();
            m_retiredHeld[h] = false;
        }
        m_anyRetiredHeld = held;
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

        gr.lifeSamples = gr.wrap ? nominalLifeSamples : _clipGrainLifeToBuffer(gr.pos, gr.rate, gr.len, nominalLifeSamples);
        gr.lifePos = 0;

        gr.winSlot = _currentGrainWindowSlot();
        m_grainWinRefs[gr.winSlot]++;
    }

    static const int kGranularSpan = 256;

    void _renderGranularVoice(int vSlot, float *mix, int n)
    {
        for (int done = 0; done < n && m_voice[vSlot].active; done += kGranularSpan) {
            const int span = n - done < kGranularSpan ? n - done : kGranularSpan;
            _renderGranularSpan(vSlot, mix + done, span);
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
        const float *win = m_grainWinSnapshots[gr.winSlot].at;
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

    void _renderGranularSpan(int vSlot, float *mix, int n)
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
        const double scanStep = vo.rate * (double)m_scanRate;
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
            vo.pos += scanStep;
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

        const float outGain = (chrom ? vo.velGain * grainGainComp : grainGainComp) * kFullScalePerInt;
        for (int k = 0; k < end; k++) mix[k] += acc[k] * envLevel[k] * outGain;

        if (finished) {
            _killGrainsOwnedByVoice(vSlot);
            vo.active = false;
        }
    }

    Clip *_takeTarget()
    {
        if (m_recTarget == -1) return &_live().chrom;
        if (m_recTarget >= 0 && m_recTarget < NUM_DRUM) return &_live().drum[m_recTarget];
        return nullptr;
    }

    Clip *_take()
    {
        if (m_recTarget == -1) return &m_takeKeys;
        if (m_recTarget >= 0 && m_recTarget < NUM_DRUM) return &m_takeDrum;
        return nullptr;
    }

    void _startRecord(int target)
    {
        _stopRecord();
        m_recTarget = target;
        Clip *take = _take();
        if (!take) { m_recTarget = -2; return; }
        take->clear();
        m_recPos = 0;
        m_takeOnTrial = false;
        m_recActive.store(true, std::memory_order_relaxed);
    }

    void _startKeysTrial()
    {
        if (m_recTarget != -2) return;
        _startRecord(-1);
        m_takeOnTrial = m_recTarget == -1;
    }

    void _stopRecord()
    {
        if (m_recTarget == -2) return;
        m_recActive.store(false, std::memory_order_relaxed);
        Clip *take = _take();
        Clip *target = _takeTarget();
        if (take && m_takeOnTrial) {
            take->clear();
        } else if (take && target) {
            take->len = _autoTrim(take->track, take->len, take->origin);
            if (take->len > 0) {
                take->loaded = true;
                if (m_recTarget >= 0) _chokeCodedKey(m_recTarget);
                _retire(*target);
                target->swap(*take);
            }
            take->clear();
        }
        m_takeOnTrial = false;
        m_recTarget = -2;
    }

    static constexpr int kCaptureRun = 256;
    static constexpr int kTrimLoudMagnitude = TRIM_THRESH + 1;
    static constexpr int kTrimNonzeroMagnitude = 1;

    static int _autoTrim(ClipTrack &M, int len, int &origin)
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
            M.write(start + i, (int16_t)(M.read(start + i) * g));
        }
        int fout = newLen < EDGE_FADE ? newLen : EDGE_FADE;
        for (int i = 0; i < fout; i++) {
            float g = (float)i / (float)fout;
            int j = start + newLen - 1 - i;
            M.write(j, (int16_t)(M.read(j) * g));
        }
        return newLen;
    }

    static bool _fading(const Voice &vo)
    {
        return vo.isChrom ? vo.ampPhase >= kAdsrRelease : vo.target <= 0.0f;
    }

    static float _loudness(const Voice &vo)
    {
        return vo.isChrom ? vo.ampLevel * vo.velGain : vo.gain;
    }

    int _stealCandidate() const
    {
        int fading = -1, oneShot = -1;
        for (int v = 0; v < VOICES; v++) {
            const Voice &vo = m_voice[v];
            if (_fading(vo)) {
                const bool quieter = fading < 0 || _loudness(vo) < _loudness(m_voice[fading])
                                  || (_loudness(vo) == _loudness(m_voice[fading]) && vo.age < m_voice[fading].age);
                if (quieter) fading = v;
            } else if (!vo.sustain && (oneShot < 0 || vo.age < m_voice[oneShot].age)) {
                oneShot = v;
            }
        }
        return fading >= 0 ? fading : oneShot;
    }

    void _moveToTail(int vSlot)
    {
        int tail = VOICES;
        for (int t = VOICES; t < VOICE_SLOTS; t++) {
            if (!m_voice[t].active) { tail = t; break; }
            if (_loudness(m_voice[t]) < _loudness(m_voice[tail])) tail = t;
        }
        if (m_voice[tail].active) {
            _silence(tail);
            _bump(m_voiceCuts);
        }
        m_voice[tail] = m_voice[vSlot];
        for (Grain &gr : m_grains) if (gr.active && gr.voiceSlot == vSlot) gr.voiceSlot = tail;
        m_voice[vSlot].active = false;
        m_voice[vSlot].grainCount = 0;
        _fadeWithin(m_voice[tail], RETRIGGER_FADE);
        _bump(m_voiceSteals);
    }

    int _slotForNewVoice()
    {
        for (int v = 0; v < VOICES; v++) if (!m_voice[v].active) return v;
        const int victim = _stealCandidate();
        if (victim >= 0) _moveToTail(victim);
        return victim;
    }

    int _spawnVoice(SampleSrc M, int len, double rate, bool sustain, int note, bool isChrom, float velGain, int drumKey = -1)
    {
        if (len <= 0) return -1;
        const int slot = _slotForNewVoice();
        if (slot < 0) { _bump(m_refusedNotes); return -1; }
        Voice &vo = m_voice[slot];
        vo.active = true; vo.M = M; vo.bank = m_live.load(std::memory_order_relaxed); vo.len = len;
        vo.pos = 0.0; vo.rate = rate; vo.sustain = sustain; vo.pedalHeld = false; vo.note = note;
        vo.drumKey = drumKey;
        vo.fall = 1.0f;
        vo.gain = isChrom ? 0.0f : velGain; vo.target = velGain; vo.age = ++m_ageCtr;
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
        for (int v = 0; v < VOICE_SLOTS; v++)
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
            vo.gain = 0.0f;
            vo.attackStep = atk * vo.velGain;
            vo.releaseStep = rel * vo.velGain;
        }
    }

    void _quietKey(int key, bool codedToo)
    {
        const bool rings = key < NUM_DRUM && (m_ringingKeys.load(std::memory_order_relaxed) >> key & 1u);
        const uint32_t choke = m_chokeKeys.load(std::memory_order_relaxed);
        const bool chokes = key < NUM_DRUM && (choke >> key & 1u);
        const auto stopped = [&](int other) {
            return (other == key && !rings) || (chokes && other != key && other < NUM_DRUM && (choke >> other & 1u));
        };
        for (Voice &vo : m_voice) {
            if (!vo.active || vo.granular || vo.drumKey < 0) continue;
            if (stopped(vo.drumKey)) _fadeWithin(vo, RETRIGGER_FADE);
        }
        if (!codedToo || !m_coded) return;
        for (unsigned d = 0; d < kCodedDrums; d++)
            if (m_codedKey[d] >= 0 && stopped(m_codedKey[d])) m_coded->choke(d);
    }

    void _chokeCodedKey(int key)
    {
        if (!m_coded) return;
        for (unsigned d = 0; d < kCodedDrums; d++)
            if (m_codedKey[d] == key) m_coded->choke(d);
    }

    void _quietCoded()
    {
        if (!m_coded) return;
        for (unsigned d = 0; d < kCodedDrums; d++) {
            m_coded->choke(d);
            m_codedKey[d] = -1;
        }
    }

    void _prepareCoded()
    {
        if (!m_coded) return;
        for (const Clip &d : _live().drum)
            if (d.loaded && d.coded.present()) {
                m_coded->prepare(d.coded.kit);
                return;
            }
    }

    int _strike(int key, const Clip &clip, int strength, float velGain)
    {
        const bool coded = m_coded && clip.coded.present();
        _quietKey(key, !coded);
        if (!coded) return _spawnVoice(clip.source(), clip.len, 1.0, false, -1, false, velGain, key);
        m_coded->hit(clip.coded, strength);
        m_codedKey[clip.coded.drum % kCodedDrums] = key;
        return -1;
    }

    void _noteOn(int note, int vel)
    {
        float velGain = (float)(vel < 1 ? 1 : (vel > 127 ? 127 : vel)) / 127.0f;
        int k = keyIndex(note);
        const Bank &bank = _live();
        if (k >= 0 && bank.drum[k].loaded) {
            if (!m_granOn) {
                _strike(k, bank.drum[k], vel, velGain);
                return;
            }
            _releaseNote(note);
            _makeGranular(_spawnVoice(bank.drum[k].source(), bank.drum[k].len, 1.0, false, -1, false, velGain, k), note);
            return;
        }
        if (bank.chrom.loaded) {
            _releaseNote(note);
            double rate = pow(2.0, (double)(note - ROOT_NOTE) / 12.0);
            int slot = _spawnVoice(bank.chrom.source(), bank.chrom.len, rate, true, note, true, velGain);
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
        for (int v = 0; v < VOICE_SLOTS; v++) {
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
        for (int v = 0; v < VOICE_SLOTS; v++)
            if (m_voice[v].active && m_voice[v].pedalHeld) _releaseVoice(m_voice[v]);
    }

    static bool _validPresetSlot(int slot) { return slot >= 0 && slot < PRESET_COPIES; }

    static bool _validStateSlot(int slot) { return slot >= 0 && slot < STATE_SLOTS; }

    const Bank &_live() const { return m_bank[m_live.load(std::memory_order_acquire)]; }
    Bank &_live() { return m_bank[m_live.load(std::memory_order_relaxed)]; }

    template <typename Work>
    static uint32_t _microsecondsOf(Work &&work)
    {
        const auto t0 = std::chrono::steady_clock::now();
        work();
        return (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    }

    static void _raiseTo(std::atomic<uint32_t> &peak, uint32_t value)
    {
        if (value > peak.load(std::memory_order_relaxed)) peak.store(value, std::memory_order_relaxed);
    }

    void _storePreset(int slot, int key)
    {
        if (!_validPresetSlot(slot)) return;
        if (key < 0 || key >= NUM_DRUM || !_live().drum[key].loaded) {
            m_presetStoreFailures.fetch_add(1, std::memory_order_relaxed);
            m_presetStoreResult[slot].store(-1, std::memory_order_release);
            return;
        }
        const uint32_t us = _microsecondsOf([&] {
            _retire(m_preset[slot]);
            m_preset[slot].shareFrom(_live().drum[key]);
        });
        m_presetStoreLastUs.store(us, std::memory_order_relaxed);
        _raiseTo(m_presetStoreMaxBlockUs, us);
        m_presetStoreCount.fetch_add(1, std::memory_order_relaxed);
        m_presetStoreResult[slot].store(1, std::memory_order_release);
    }

    void _playPreset(int slot)
    {
        if (!_validPresetSlot(slot) || !m_preset[slot].loaded) return;
        const int v = _strike(kPresetKeyBase + slot, m_preset[slot], kCodedFirmStrength, 1.0f);
        if (v >= 0) m_voice[v].bank = kNoBank;
    }

    void _clearPreset(int slot)
    {
        if (!_validPresetSlot(slot)) return;
        _chokeCodedKey(kPresetKeyBase + slot);
        _retire(m_preset[slot]);
        m_preset[slot].clear();
    }

    void _storeState(int slot)
    {
        if (!_validStateSlot(slot)) return;
        _raiseTo(m_stateMaxUs, _microsecondsOf([&] { m_state[slot].shareFrom(_live()); }));
        m_stateFilled.fetch_or(1u << slot, std::memory_order_release);
    }

    void _adoptState(int slot)
    {
        if (!_validStateSlot(slot)) return;
        Bank *offered = m_offered[slot].exchange(nullptr, std::memory_order_acquire);
        if (!offered) return;
        m_state[slot].swap(*offered);
        m_stateFilled.fetch_or(1u << slot, std::memory_order_release);
    }

    void _clearState(int slot)
    {
        if (!_validStateSlot(slot)) return;
        m_stateFilled.fetch_and(~(1u << slot), std::memory_order_release);
        m_state[slot].clear();
    }

    bool _bankSounds(int bank) const
    {
        for (const Voice &vo : m_voice) if (vo.active && vo.bank == bank) return true;
        return false;
    }

    int _bankToSwitchTo()
    {
        const int live = m_live.load(std::memory_order_relaxed);
        for (int b = 0; b < BANKS; b++) if (b != live && !_bankSounds(b)) return b;
        const int oldest = (live + 1) % BANKS;
        _retireBank(oldest);
        return oldest;
    }

    Clip *_clipReadAs(Bank &bank, const ClipTrack *track)
    {
        if (track == &bank.chrom.track) return &bank.chrom;
        for (Clip &d : bank.drum) if (track == &d.track) return &d;
        return nullptr;
    }

    void _retireBank(int b)
    {
        for (Voice &vo : m_voice) {
            if (!vo.active || vo.bank != b) continue;
            if (Clip *clip = _clipReadAs(m_bank[b], vo.M.track)) {
                _retire(*clip);
            } else {
                vo.bank = kNoBank;
                _fadeOutForSwitch(vo);
            }
        }
    }

    void _fadeWithin(Voice &vo, float samples)
    {
        const float step = samples > 1.0f ? 1.0f / samples : 1.0f;
        vo.sustain = false;
        vo.pedalHeld = false;
        if (vo.isChrom) {
            const float wanted = vo.ampLevel * step > 0.0f ? vo.ampLevel * step : 1.0f;
            const bool slower = vo.ampPhase != kAdsrRelease || vo.ampReleaseStep < wanted;
            if (vo.ampPhase != kAdsrIdle) vo.ampPhase = kAdsrRelease;
            if (slower) vo.ampReleaseStep = wanted;
        } else {
            const float wanted = vo.gain * step > 0.0f ? vo.gain * step : 1.0f;
            if (vo.target > 0.0f || vo.releaseStep < wanted) vo.releaseStep = wanted;
            vo.target = 0.0f;
        }
    }

    void _fadeOutForSwitch(Voice &vo)
    {
        _fadeWithin(vo, SWITCH_FADE_MS * 0.001f * m_sr);
    }

    bool _playsAsKeys(int note) const
    {
        const int k = keyIndex(note);
        const Bank &bank = _live();
        return !(k >= 0 && bank.drum[k].loaded) && (bank.chrom.loaded || m_granOn);
    }

    void _applyState(int slot)
    {
        if (stateFilled(slot)) _switchTo(m_state[slot]);
    }

    void _switchTo(const Bank &wanted)
    {
        const uint32_t us = _microsecondsOf([&] {
            _stopRecord();
            struct HeldKey { int note; int vel; };
            HeldKey held[VOICE_SLOTS];
            int heldCount = 0;
            for (Voice &vo : m_voice) {
                if (!vo.active || vo.bank != m_live.load(std::memory_order_relaxed)) continue;
                const bool keyDown = vo.isChrom && vo.sustain && !vo.pedalHeld && vo.ampPhase < kAdsrRelease;
                if (keyDown) held[heldCount++] = HeldKey{ vo.note, (int)lroundf(vo.velGain * 127.0f) };
                _fadeOutForSwitch(vo);
            }
            const int bank = _bankToSwitchTo();
            m_bank[bank].shareFrom(wanted);
            m_live.store(bank, std::memory_order_release);
            m_fadingBanks = true;
            _quietCoded();
            _prepareCoded();
            for (int h = 0; h < heldCount; h++)
                if (_playsAsKeys(held[h].note)) _noteOn(held[h].note, held[h].vel);
        });
        _raiseTo(m_stateMaxUs, us);
        m_stateSwitches.fetch_add(1, std::memory_order_relaxed);
    }

    void _clearDrums()
    {
        _stopRecord();
        const int live = m_live.load(std::memory_order_relaxed);
        for (Voice &vo : m_voice) if (vo.active && vo.bank == live && !vo.isChrom) _fadeOutForSwitch(vo);
        const int bank = _bankToSwitchTo();
        m_bank[bank].clear();
        m_bank[bank].chrom.shareFrom(m_bank[live].chrom);
        for (Voice &vo : m_voice) {
            if (!vo.active || vo.bank != live || vo.M.track != &m_bank[live].chrom.track) continue;
            vo.M = m_bank[bank].chrom.source();
            vo.bank = bank;
        }
        for (Grain &gr : m_grains)
            if (gr.active && gr.M.track == &m_bank[live].chrom.track) gr.M = m_bank[bank].chrom.source();
        m_live.store(bank, std::memory_order_release);
        m_fadingBanks = true;
        _quietCoded();
    }

    void _releaseSilentBanks()
    {
        const int live = m_live.load(std::memory_order_relaxed);
        bool fading = false;
        for (int b = 0; b < BANKS; b++) {
            if (b == live) continue;
            if (_bankSounds(b)) fading = true;
            else m_bank[b].clear();
        }
        m_fadingBanks = fading;
    }

    static void _bump(std::atomic<uint32_t> &counter)
    {
        counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    }

    void _drainEvents()
    {
        Ev ev{};
        for (int handled = 0; handled < EVENT_RING && m_events.pop(ev); handled++) {
            _bump(m_handledEvents);
            const int note = ev.note;
            const int vel = ev.vel;
            noteHeard(FlightKind::NoteTaken, (int)NoteTaker::Sampler, ev.type, (uint32_t)(uint16_t)ev.note | (uint32_t)(uint16_t)ev.vel << 16);
            switch (ev.type) {
                case EV_NOTE_ON:      _noteOn(note, vel);  break;
                case EV_NOTE_OFF:     _noteOff(note);      break;
                case EV_REC_START:    _startRecord(note);  break;
                case EV_REC_STOP:     _stopRecord();       break;
                case EV_SUSTAIN:      _sustain(note != 0); break;
                case EV_PRESET_STORE: _storePreset(note, vel); break;
                case EV_PRESET_PLAY:  _playPreset(note);   break;
                case EV_PRESET_CLEAR: _clearPreset(note);  break;
                case EV_STATE_STORE:  _storeState(note);   break;
                case EV_STATE_APPLY:  _applyState(note);   break;
                case EV_STATE_CLEAR:  _clearState(note);   break;
                case EV_STATE_ADOPT:  _adoptState(note);   break;
                case EV_CLEAR_DRUMS:  _clearDrums();       break;
                case EV_KEYS_TRIAL:   _startKeysTrial();   break;
                case EV_KEYS_KEEP:    m_takeOnTrial = false; break;
                default: break;
            }
        }
    }

    float m_sr = (float)SR;
    Bank     m_bank[BANKS];
    std::atomic<int> m_live{0};
    bool     m_fadingBanks = false;
    Bank     m_state[STATE_SLOTS];
    std::atomic<uint32_t> m_stateFilled{0};
    std::atomic<Bank *> m_offered[STATE_SLOTS] = {};
    std::atomic<uint32_t> m_stateSwitches{0};
    std::atomic<uint32_t> m_stateMaxUs{0};

    Clip     m_preset[PRESET_COPIES];
    std::atomic<int> m_presetStoreResult[PRESET_COPIES];
    std::atomic<uint32_t> m_presetStoreCount{0};
    std::atomic<uint32_t> m_presetStoreFailures{0};
    std::atomic<uint32_t> m_presetStoreLastUs{0};
    std::atomic<uint32_t> m_presetStoreMaxBlockUs{0};

    Voice    m_voice[VOICE_SLOTS];
    unsigned m_ageCtr;
    CodedPlayer *m_coded = nullptr;
    int m_codedKey[kCodedDrums];
    static const int kPresetKeyBase = NUM_DRUM;
    std::atomic<uint32_t> m_chokeKeys{HAT_CHOKE_KEYS};
    std::atomic<uint32_t> m_ringingKeys{0};
    std::atomic<uint32_t> m_voiceSteals{0};
    std::atomic<uint32_t> m_voiceCuts{0};
    std::atomic<uint32_t> m_refusedNotes{0};

    static const int kRetiredDrumClips = VOICE_SLOTS;
    static const int kRetiredClips = kRetiredDrumClips + BANKS + 1;
    Clip     m_retired[kRetiredClips];
    bool     m_retiredHeld[kRetiredClips];
    bool     m_anyRetiredHeld = false;

    std::atomic<bool> m_recActive{false};
    int  m_recTarget;
    int  m_recPos;
    bool m_takeOnTrial = false;
    Clip m_takeKeys;
    Clip m_takeDrum;

    EventRing m_events;
    std::atomic<uint32_t> m_droppedEvents{0};
    std::atomic<uint32_t> m_handledEvents{0};

    RelaxedCell<float> m_ampAttackMs;
    RelaxedCell<float> m_ampDecayMs;
    RelaxedCell<float> m_ampSustainLevel;
    RelaxedCell<float> m_ampReleaseMs;
    RelaxedCell<float> m_filterAttackMs;
    RelaxedCell<float> m_filterDecayMs;
    RelaxedCell<float> m_filterSustainLevel;
    RelaxedCell<float> m_filterReleaseMs;
    RelaxedCell<bool> m_filterEngaged{true};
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
    RelaxedCell<bool> m_granOn;
    bool     m_sustainDown = false;
    RelaxedCell<float> m_grainMs;
    RelaxedCell<float> m_grainRateHz;
    RelaxedCell<float> m_pitchSprayCents;
    RelaxedCell<float> m_grainTransposeCents{0.0f};
    RelaxedCell<float> m_posJitterMs;
    RelaxedCell<float> m_scanRate;
    RelaxedCell<float> m_reverseProb{0.0f};
    RelaxedCell<float> m_envShape{0.0f};
    struct GrainWindow { float at[Grain::kWindowLutSize] = {}; };
    SeqlockCell<GrainWindow> m_grainWindow;
    static const int kGrainWindowSnapshots = MAX_GRAINS + 1;
    GrainWindow m_grainWinSnapshots[kGrainWindowSnapshots];
    int      m_grainWinRefs[kGrainWindowSnapshots] = {};
    int      m_grainWinCurrent = 0;
    uint32_t m_grainWinSeen = 0;
    float    m_grainToneAlphaNorm = -1.0f;
    float    m_grainToneAlphaSr = 0.0f;
    float    m_grainToneAlpha = 1.0f;
    bool     m_grainRatiosValid = false;
    float    m_grainRatiosTranspose = 0.0f;
    double   m_grainTransposeRatio = 1.0;
    double   m_grainDegreeRatio[kGrainPitchQuantizeCount][kMaxGrainPitchDegrees] = {};
    RelaxedCell<float> m_grainGainComp{1.0f};
    std::atomic<int> m_grainPitchQuantize{kGrainPitchContinuousSpray};
    int      m_perVoiceGrainBudget = MAX_GRAINS;
    uint32_t m_grainRngState = 2463534242u;
    RelaxedCell<float> m_grainLiveMix{0.5f};
    RelaxedCell<float> m_grainToneNorm{1.0f};
    aloop::LevelLine m_drumLevel{1.0f};
    RelaxedCell<float> m_grainFreeze{0.0f};
    int      m_grainLiveWrite = 0;
    short    m_grainLiveRing[kGrainLiveRingLen] = {0};
    DrumBus *m_drumBus = nullptr;
    int m_drumSemitones = 0;
    float m_drumDecay = 0.0f;
    double m_drumRatio = 1.0;
    float m_drumFall = 1.0f;
};

}
#endif

#include "surge_synth.h"
#include "flight_heard.h"
#include "rt_arena.h"
#include "seam_correction.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <optional>
#include <sched.h>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

#include "SurgeSynthesizer.h"
#include "dsp/oscillators/TwistOscillator.h"

static_assert(BLOCK_SIZE <= 64, "surge block larger than the render buffer");

namespace aloop {

namespace {

enum EventType : uint8_t { EvNoteOn, EvNoteOff, EvAllOff, EvDial, EvPatch, EvEngage, EvBend, EvCC };

struct NullLayer : SurgeSynthesizer::PluginLayer {
    void surgeParameterUpdated(const SurgeSynthesizer::ID&, float) override {}
    void surgeMacroUpdated(long, float) override {}
};

constexpr int kFilterModelTypes[SurgeSynth::kFilterModels] = {
    sst::filters::fut_vintageladder, sst::filters::fut_obxd_4pole, sst::filters::fut_diode,
    sst::filters::fut_k35_lp, sst::filters::fut_bp24, sst::filters::fut_k35_hp,
    sst::filters::fut_notch24, sst::filters::fut_comb_pos,
};

constexpr int kFilterModelSubtypes[SurgeSynth::kFilterModels] = {
    sst::filters::st_vintage_type3, 0, 0, 0, 0, 0, 0, 0,
};

const char* const kNames[SurgeSynth::kLayers][SurgeSynth::kDials] = {
    {"engine", "harmonics", "timbre", "morph", "cutoff", "resonance", "contour", "space"},
    {"filter", "filter_env", "drive", "motion_rate", "motion_depth", "aux", "voice", "octave"},
};

constexpr float kOutputGain = 2.0f;
constexpr float kMonoSumGain = 0.5f * kOutputGain;
constexpr double kThreadedLoadLimit = 0.8;
constexpr double kInlineLoadLimit = 0.3;
constexpr int kOverBlocksToShed = 3;
constexpr double kRestoreSeconds = 2.0;
constexpr double kShedCooldownSeconds = 0.05;
constexpr float kQuietSkipSeconds = 1.0f;
constexpr float kQuietPeak = 1e-5f;
constexpr float kSendTailSeconds = 12.0f;
constexpr double kLateGraceFraction = 0.15;
constexpr double kHeldBackMargin = 0.5;
constexpr double kTightBelowBlocks = 0.3;
constexpr double kDearestNoteFades = 0.9;
constexpr double kDearestNoteOnAPiNs = 330000.0;
constexpr double kInlineLimitMargin = 0.9;
constexpr double kInlineLimitFloor = 0.05;
constexpr double kP999 = 0.999;
constexpr int kProbeChord[SurgeSynth::kProbeVoices] = {48, 55, 60, 64, 67, 71, 74, 79};

int64_t monotonicNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

double threadCpuNs() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

constexpr float kGlideShare = 0.12f;
constexpr float kGlideSettled = 2e-4f;
constexpr float kFadeStep = 0.05f;
constexpr float kSecondVoiceDetune = 0.08f;
constexpr float kMotionPitchSemitones = 12.0f;
constexpr float kEnvelopePitchSemitones = 48.0f;
constexpr float kVelocityLoudnessDb = 24.0f;
constexpr float kVelocityCutoff = 0.25f;
constexpr float kMotionBite = 0.5f;
constexpr size_t kModulationRoutes = 64;
constexpr float kPitchParameterSemitones = 12.0f;

struct WidthVoices {
    static constexpr int kCopies = synthpatch::kWidthVoices - 1;
    static constexpr int kLine = 2048;
    static constexpr float kWindow = 1024.0f;
    static constexpr float kCents[kCopies] = {7.0f, -9.0f, 13.0f, -15.0f, 21.0f, -23.0f};
    float line[kLine] = {};
    float place[kCopies] = {0.11f, 0.67f, 0.34f, 0.89f, 0.5f, 0.23f};
    float gain[kCopies] = {};
    float dryGain = 1.0f;
    int at = 0;
    bool sounding = false;

    float read(float delay) const {
        const int whole = (int)delay;
        const float part = delay - (float)whole;
        const float a = line[(at - whole) & (kLine - 1)];
        const float b = line[(at - whole - 1) & (kLine - 1)];
        return a + part * (b - a);
    }

    void process(float* x, int n, float width) {
        if (width <= 0.0f && !sounding) return;
        float gainStep[kCopies], placeStep[kCopies], power = 1.0f;
        const float spread = 0.4f + 0.6f * width;
        for (int k = 0; k < kCopies; k++) {
            const float target = std::clamp((float)kCopies * width - (float)k, 0.0f, 1.0f);
            power += target * target;
            gainStep[k] = target;
            placeStep[k] = (1.0f - std::exp2(kCents[k] * spread / 1200.0f)) / kWindow;
        }
        const float dryTarget = 1.0f / std::sqrt(power);
        const float perSample = 1.0f / (float)n;
        const float dryStep = (dryTarget - dryGain) * perSample;
        for (int k = 0; k < kCopies; k++) gainStep[k] = (gainStep[k] * dryTarget - gain[k]) * perSample;
        for (int i = 0; i < n; i++) {
            line[at] = x[i];
            dryGain += dryStep;
            float sum = x[i] * dryGain;
            for (int k = 0; k < kCopies; k++) {
                gain[k] += gainStep[k];
                place[k] += placeStep[k];
                place[k] -= std::floor(place[k]);
                if (gain[k] < 1e-6f) continue;
                const float other = place[k] < 0.5f ? place[k] + 0.5f : place[k] - 0.5f;
                const float share = 1.0f - std::fabs(2.0f * place[k] - 1.0f);
                sum += gain[k] * (share * read(1.0f + place[k] * kWindow) + (1.0f - share) * read(1.0f + other * kWindow));
            }
            x[i] = sum;
            at = (at + 1) & (kLine - 1);
        }
        sounding = width > 0.0f;
        if (!sounding) {
            dryGain = 1.0f;
            std::fill(gain, gain + kCopies, 0.0f);
            std::fill(line, line + kLine, 0.0f);
        }
    }
};

}

struct SurgeSynth::Impl {
    NullLayer layer;
    std::unique_ptr<SurgeSynthesizer> surge;
    Parameter* spaceDecay = nullptr;
    Parameter* delayTimes[2] = {};
    float freeDelaySeconds = 0.25f;
    float dial[kLayers][kDials] = {};
    synthpatch::State now;
    float sendAmount[2] = {};
    float lengthScale = 1.0f;
    float bpm = 120.0f;
    float motionPhase = 0.0f;
    float motionHeld = 0.0f;
    uint32_t motionDice = 0x9e3779b9u;
    float motionHz = 1.0f;
    WidthVoices width;

    struct Glide { bool legacy; uint8_t layer; uint8_t dial; float at; float target; bool moving; };
    Glide glides[14] = {
        {true, 0, 1, 0, 0, false}, {true, 0, 2, 0, 0, false}, {true, 0, 3, 0, 0, false}, {true, 0, 4, 0, 0, false}, {true, 0, 5, 0, 0, false},
        {true, 1, 1, 0, 0, false}, {true, 1, 2, 0, 0, false}, {true, 1, 4, 0, 0, false}, {true, 1, 5, 0, 0, false},
        {false, 0, synthpatch::Width, 0, 0, false}, {false, 0, synthpatch::Level, 0, 0, false}, {false, 0, synthpatch::Reverb, 0, 0, false},
        {false, 0, synthpatch::Delay, 0, 0, false}, {false, 0, synthpatch::PitchEnvelope, 0, 0, false},
    };
    bool gliding = false;

    struct Fade { Parameter* level = nullptr; Parameter* mute = nullptr; float at = 0.0f; float target = 0.0f; };
    Fade second, subVoice, noiseVoice, ring;
    bool fading = false;
    int sendSilentSamples[2] = {0, 0};

    void gateSends(int n, float sampleRate) {
        const bool silent[2] = {sendAmount[0] <= 0.0f, sendAmount[1] <= 0.0f};
        const int slots[2] = {fxslot_send1, fxslot_send2};
        const int tail = (int)(kSendTailSeconds * sampleRate);
        int mask = patch().fx_disable.val.i;
        for (int k = 0; k < 2; k++) {
            const int bit = 1 << slots[k];
            if (!silent[k]) {
                sendSilentSamples[k] = 0;
                mask &= ~bit;
                continue;
            }
            if (sendSilentSamples[k] < tail) sendSilentSamples[k] += n;
            if (sendSilentSamples[k] >= tail) mask |= bit;
        }
        patch().fx_disable.val.i = mask;
    }

    SurgePatch& patch() { return surge->storage.getPatch(); }
    SurgeSceneStorage& scene() { return patch().scene[0]; }

    void set01(Parameter& p, float v01) {
        surge->setParameter01(surge->idForParameter(&p), std::clamp(v01, 0.0f, 1.0f));
    }
    void setPlain(Parameter& p, float plain) {
        float lo = p.val_min.f, hi = p.val_max.f;
        set01(p, hi > lo ? (plain - lo) / (hi - lo) : 0.0f);
    }
    void setInt(Parameter& p, int v) {
        surge->setParameter01(surge->idForParameter(&p), Parameter::intScaledToFloat(v, p.val_max.i, p.val_min.i));
    }
    void setSeconds(Parameter& p, float seconds) { setPlain(p, std::log2(std::max(seconds, 1e-4f))); }
    void modDepth(Parameter& p, modsources src, float v) {
        float d = std::fabs(v) < 1e-4f ? 1e-4f : v;
        surge->setModDepth01(p.id, src, 0, 0, d);
    }
    void modDepthOrNone(Parameter& p, modsources src, float v) {
        surge->setModDepth01(p.id, src, 0, 0, std::fabs(v) < 1e-4f ? 0.0f : v);
    }
    void setBool(Parameter& p, bool on) { surge->setParameter01(surge->idForParameter(&p), on ? 1.0f : 0.0f); }
    float value(int n) const { return now.values[n]; }
    bool targets(int n) const { return now.values[n] > 0.5f; }
    Parameter* fxParam(int slot, const char* name) {
        for (auto& p : patch().fx[slot].p)
            if (std::strcmp(p.get_name(), name) == 0) return &p;
        return nullptr;
    }

    void applyDial(int layer, int d) {
        float v = dial[layer][d];
        auto& sc = scene();
        auto& osc = sc.osc[0];
        auto& twin = sc.osc[1];
        auto& f = sc.filterunit[0];
        if (layer == 0) {
            switch (d) {
            case 0:
                setInt(osc.p[TwistOscillator::twist_engine], SurgeSynth::engineAt(v));
                setInt(twin.p[TwistOscillator::twist_engine], SurgeSynth::engineAt(v));
                break;
            case 1: setBoth(TwistOscillator::twist_harmonics, v); break;
            case 2: setBoth(TwistOscillator::twist_timbre, v); break;
            case 3: setBoth(TwistOscillator::twist_morph, v); break;
            case 4:
                set01(f.cutoff, 0.15f + 0.85f * v);
                cutoffAtRest = f.cutoff.val.f;
                f.cutoff.val.f = cutoffAtRest - closedBySlide;
                break;
            case 5: set01(f.resonance, 0.95f * std::min(v, highestAllowed())); break;
            case 6: applyContour(v); break;
            case 7: applySpace(v); break;
            }
            return;
        }
        switch (d) {
        case 0: {
            const int z = synthpatch::zoneOf(v, kFilterModels);
            setInt(f.type, kFilterModelTypes[z]);
            setInt(f.subtype, kFilterModelSubtypes[z]);
            break;
        }
        case 1: set01(f.envmod, v); break;
        case 2: setPlain(sc.wsunit.drive, v * sc.wsunit.drive.val_max.f); break;
        case 3: applyMotionRate(); break;
        case 4: applyMotion(); break;
        case 5: setBoth(TwistOscillator::twist_aux_mix, v); break;
        case 6: applyGlideMode(); break;
        case 7: setInt(sc.octave, synthpatch::zoneOf(v, synthpatch::kOctaves) - 2); break;
        }
    }

    float highestAllowed() const { return 1.0f - value(synthpatch::HeldBack); }
    float movement() const { return std::min(dial[1][4], highestAllowed()); }

    void applyGlideMode() {
        auto& sc = scene();
        const float v = dial[1][6];
        if (v < 0.5f) {
            setInt(sc.polymode, pm_poly);
            set01(sc.portamento, 0.0f);
            return;
        }
        setInt(sc.polymode, targets(synthpatch::TiedGlide) ? pm_mono_st_fp : pm_mono_st);
        set01(sc.portamento, (v - 0.5f) * 1.4f);
    }

    void applySinking() {
        auto& lfo = scene().lfo[1];
        auto& cutoff = scene().filterunit[0].cutoff;
        const float depth = value(synthpatch::Sinks);
        if (depth > 0.0f) {
            setInt(lfo.shape, lt_envelope);
            setInt(lfo.trigmode, lm_keytrigger);
            setSeconds(lfo.delay, synthpatch::kSinksWaitSeconds);
            setSeconds(lfo.attack, synthpatch::kSinksSeconds);
            set01(lfo.sustain, 1.0f);
            set01(lfo.release, 1.0f);
        }
        modDepthOrNone(cutoff, ms_lfo2, -depth * synthpatch::kSinksSemitones / (cutoff.val_max.f - cutoff.val_min.f));
    }

    void applyStrikeShape() {
        for (int o = 0; o < 2; o++) modDepthOrNone(scene().osc[o].p[TwistOscillator::twist_timbre], ms_filtereg, value(synthpatch::StrikeShape));
    }

    void applyStrikePuff() {
        modDepthOrNone(scene().level_noise, ms_filtereg, value(synthpatch::StrikePuff));
    }

    void setBoth(int p, float v) {
        for (int o = 0; o < 2; o++) set01(scene().osc[o].p[p], v);
    }

    void strengthMovesBoth(int p, float v) {
        for (int o = 0; o < 2; o++) modDepthOrNone(scene().osc[o].p[p], ms_velocity, 2.0f * v - 1.0f);
    }

    void applyMotionRate() {
        const int step = synthpatch::zoneOf(value(synthpatch::MotionSpeed), synthpatch::kMotionStepCount);
        motionHz = step == 0 ? synthpatch::logBetween(0.05f, 20.0f, dial[1][3]) : bpm / 60.0f / synthpatch::kMotionSteps[step].beats;
        setPlain(scene().lfo[0].rate, std::log2(motionHz));
    }

    void applyMotionCourse() {
        using namespace synthpatch;
        auto& lfo = scene().lfo[0];
        setInt(lfo.trigmode, targets(MotionAnyStart) ? lm_random : lm_keytrigger);
        const float late = value(MotionLate), dies = value(MotionDies);
        if (late > 0.0f) {
            const float wait = logBetween(kMotionWaitLow, kMotionWaitHigh, late);
            setSeconds(lfo.delay, wait);
            setSeconds(lfo.attack, wait * kMotionGrowsForPartOfItsWait);
        } else {
            set01(lfo.delay, 0.0f);
            set01(lfo.attack, 0.0f);
        }
        if (dies > 0.0f) setSeconds(lfo.decay, logBetween(kMotionDiesLow, kMotionDiesHigh, dies));
        set01(lfo.sustain, dies > 0.0f ? 0.0f : 1.0f);
    }

    void applyMotion() {
        auto& sc = scene();
        const float turned = movement();
        const float d = targets(synthpatch::WaveSawUp) ? -turned : turned;
        const float shaped = targets(synthpatch::ToShape) ? d : 0.0f;
        for (int o = 0; o < 2; o++) {
            modDepth(sc.osc[o].p[TwistOscillator::twist_morph], ms_lfo1, 0.5f * shaped);
            modDepth(sc.osc[o].p[TwistOscillator::twist_timbre], ms_lfo1, 0.3f * shaped);
        }
        modDepth(sc.filterunit[0].cutoff, ms_lfo1, targets(synthpatch::ToFilter) ? 0.25f * d : 0.0f);
        const float pitchSpan = (sc.pitch.val_max.f - sc.pitch.val_min.f) * kPitchParameterSemitones;
        modDepthOrNone(sc.pitch, ms_lfo1, targets(synthpatch::ToPitch) ? d * kMotionPitchSemitones / pitchSpan : 0.0f);
        modDepthOrNone(sc.level_ring_12, ms_lfo1, targets(synthpatch::ToBite) ? kMotionBite * d : 0.0f);
        applyLevel();
        applyBite();
    }

    void applyLevel() {
        const float level = value(synthpatch::Level);
        const float dip = targets(synthpatch::ToLevel) ? 0.5f * movement() * level : 0.0f;
        set01(scene().volume, level - dip);
        modDepthOrNone(scene().volume, ms_lfo1, targets(synthpatch::WaveSawUp) ? -dip : dip);
    }

    void applyBite() {
        const bool moves = targets(synthpatch::ToBite) && movement() > 0.0f;
        fadeTo(ring, std::max(value(synthpatch::Bite), moves ? kMotionBite * movement() : 0.0f));
    }

    void applyInterval() {
        const float v = value(synthpatch::Interval);
        const int semitones = synthpatch::semitonesAt(v);
        auto& twin = scene().osc[1];
        setPlain(twin.pitch, (semitones == 0 ? kSecondVoiceDetune : (float)semitones) / kPitchParameterSemitones);
        fadeTo(second, synthpatch::offAtCentre(v) ? 0.0f : 1.0f);
    }

    void applySubNoise() {
        const float v = value(synthpatch::SubNoise);
        const bool off = synthpatch::offAtCentre(v);
        fadeTo(subVoice, off || v > 0.5f ? 0.0f : 2.0f * (0.5f - v));
        fadeTo(noiseVoice, off || v < 0.5f ? 0.0f : 2.0f * (v - 0.5f));
    }

    void fadeTo(Fade& f, float target) {
        f.target = target;
        if (surge->voices[0].empty()) settleFade(f);
        else if (f.at != target) fading = true;
    }

    void placeFade(Fade& f, float level) {
        if (f.at <= 0.0f && level > 0.0f) setBool(*f.mute, false);
        if (f.at > 0.0f && level <= 0.0f) setBool(*f.mute, true);
        f.at = level;
        set01(*f.level, level);
    }

    void settleFade(Fade& f) {
        if (f.at != f.target) placeFade(f, f.target);
    }

    void applyEnvelope(int envelope, int part, float v) {
        auto& env = scene().adsr[envelope];
        switch (part) {
        case 0: setSeconds(env.a, synthpatch::logBetween(synthpatch::kAttackLow, synthpatch::kAttackHigh, v)); break;
        case 1: setFall(env.d, synthpatch::logBetween(synthpatch::kFallLow, synthpatch::kFallHigh, v), fallSeconds[envelope][0]); break;
        case 2: set01(env.s, v); break;
        case 3: setFall(env.r, synthpatch::logBetween(synthpatch::kFallLow, synthpatch::kFallHigh, v), fallSeconds[envelope][1]); break;
        }
    }

    float fallSeconds[2][2] = {};
    void setFall(Parameter& p, float seconds, float& kept) {
        kept = seconds;
        setSeconds(p, seconds * lengthScale);
    }
    void applyLength(float v) {
        lengthScale = synthpatch::lengthScale(v);
        for (int e = 0; e < 2; e++) {
            setSeconds(scene().adsr[e].d, fallSeconds[e][0] * lengthScale);
            setSeconds(scene().adsr[e].r, fallSeconds[e][1] * lengthScale);
        }
    }

    void applyContour(float t) {
        auto& sc = scene();
        const synthpatch::Envelope4 c = synthpatch::contourAt(t);
        for (int e = 0; e < 2; e++) {
            auto& env = sc.adsr[e];
            setSeconds(env.a, c.attack);
            setFall(env.d, c.decay, fallSeconds[e][0]);
            set01(env.s, e == 0 ? c.sustain : synthpatch::kFilterSustainOfContour * c.sustain);
            setFall(env.r, c.release, fallSeconds[e][1]);
        }
    }

    void setSend(int k, float level) {
        sendAmount[k] = level;
        set01(scene().send_level[k], level);
    }

    void applyReverb(float v) {
        setSend(0, synthpatch::spaceReverb(v));
        if (spaceDecay) set01(*spaceDecay, 0.35f + 0.5f * v);
    }

    void applySpace(float v) {
        applyReverb(v);
        setSend(1, synthpatch::spaceDelay(v));
        now.values[synthpatch::Reverb] = v;
        now.values[synthpatch::Delay] = synthpatch::spaceDelay(v);
        for (Glide& g : glides)
            if (!g.legacy && (g.dial == synthpatch::Reverb || g.dial == synthpatch::Delay)) {
                g.at = g.target = now.values[g.dial];
                g.moving = false;
            }
    }

    void applyDelayTime() {
        const int step = synthpatch::zoneOf(value(synthpatch::DelayTime), synthpatch::kDelayStepCount);
        const float seconds = step == 0 ? freeDelaySeconds : synthpatch::kDelaySteps[step].beats * 60.0f / bpm;
        for (Parameter* p : delayTimes) if (p) setSeconds(*p, seconds);
    }

    void followTempo(float heard) {
        if (heard <= 20.0f || std::fabs(heard - bpm) < 0.01f) return;
        bpm = heard;
        if (synthpatch::zoneOf(value(synthpatch::MotionSpeed), synthpatch::kMotionStepCount) > 0) applyMotionRate();
        if (synthpatch::zoneOf(value(synthpatch::DelayTime), synthpatch::kDelayStepCount) > 0) applyDelayTime();
    }

    void applyPatch(int n) {
        using namespace synthpatch;
        auto& sc = scene();
        const float v = value(n);
        if (isWave(n)) {
            for (int w = WaveSine; w <= WaveRandom; w++) now.values[w] = w == n ? 1.0f : 0.0f;
            setInt(sc.lfo[0].shape, n == WaveSine ? lt_sine : n == WaveSquare ? lt_square : n == WaveRandom ? lt_snh : lt_ramp);
            applyMotion();
            return;
        }
        if (isTarget(n)) {
            applyMotion();
            return;
        }
        if (n >= Attack && n <= Release) return applyEnvelope(0, n - Attack, v);
        if (n >= FilterAttack && n <= FilterRelease) return applyEnvelope(1, n - FilterAttack, v);
        switch (n) {
        case MotionSpeed: applyMotionRate(); break;
        case Bite: applyBite(); break;
        case SubNoise: applySubNoise(); break;
        case Interval: applyInterval(); break;
        case Level: applyLevel(); break;
        case Pitch: setPlain(sc.pitch, (float)semitonesAt(v) / kPitchParameterSemitones); break;
        case Reverb: applyReverb(v); break;
        case Delay: setSend(1, v); break;
        case DelayTime: applyDelayTime(); break;
        case KeyFollow: setPlain(sc.filterunit[0].keytrack, v); break;
        case Velocity:
            setPlain(sc.vca_velsense, -kVelocityLoudnessDb * v);
            modDepthOrNone(sc.filterunit[0].cutoff, ms_velocity, kVelocityCutoff * v);
            break;
        case PitchEnvelope: {
            const float bent = 2.0f * (v - 0.5f);
            const float pitchSpan = (sc.pitch.val_max.f - sc.pitch.val_min.f) * kPitchParameterSemitones;
            modDepthOrNone(sc.pitch, ms_filtereg, bent * std::fabs(bent) * kEnvelopePitchSemitones / pitchSpan);
            break;
        }
        case Length: applyLength(v); break;
        case StrengthToShape: strengthMovesBoth(TwistOscillator::twist_timbre, v); break;
        case StrengthToMorph: strengthMovesBoth(TwistOscillator::twist_morph, v); break;
        case StrengthToDrive: modDepthOrNone(sc.wsunit.drive, ms_velocity, v - 0.5f); break;
        case MotionAnyStart: case MotionLate: case MotionDies: applyMotionCourse(); break;
        case TiedGlide: applyGlideMode(); break;
        case HeldBack: applyMotion(); applyDial(0, 5); break;
        case Sinks: applySinking(); break;
        case StrikeShape: applyStrikeShape(); break;
        case StrikePuff: applyStrikePuff(); break;
        default: break;
        }
    }

    void placeGlide(const Glide& g) {
        if (g.legacy) {
            dial[g.layer][g.dial] = g.at;
            applyDial(g.layer, g.dial);
        } else {
            now.values[g.dial] = g.at;
            applyPatch(g.dial);
        }
    }

    void turn(bool legacy, int layer, int d, float v) {
        for (Glide& g : glides) {
            if (g.legacy != legacy || g.layer != layer || g.dial != d) continue;
            g.target = v;
            if (surge->voices[0].empty()) {
                g.at = v;
                g.moving = false;
                placeGlide(g);
            } else {
                g.moving = gliding = true;
            }
            return;
        }
        if (legacy) {
            dial[layer][d] = v;
            applyDial(layer, d);
        } else {
            now.values[d] = v;
            applyPatch(d);
        }
    }

    void turnPatch(int n, float v) {
        for (int l = 0; l < kLayers; l++)
            for (int d = 0; d < kDials; d++)
                if (synthpatch::kDialOfLayer[l][d] == n) return turn(true, l, d, synthpatch::Patch::toLayer(n, v));
        turn(false, 0, n, v);
    }

    void settle() {
        if (!surge->voices[0].empty()) return;
        if (gliding) {
            for (Glide& g : glides) {
                if (!g.moving) continue;
                g.at = g.target;
                g.moving = false;
                placeGlide(g);
            }
            gliding = false;
        }
        if (fading) {
            for (Fade* f : { &second, &subVoice, &noiseVoice, &ring }) settleFade(*f);
            fading = false;
        }
    }

    float cutoffAtRest = 0.0f;
    float closedBySlide = 0.0f;

    void followSlide(float blockSeconds) {
        using namespace synthpatch;
        const float amount = value(SlideCloses);
        if (amount <= 0.0f && closedBySlide <= 0.0f) return;
        float left = 0.0f;
        for (SurgeVoice* const v : surge->voices[0]) left = std::max(left, std::fabs(v->state.getPitch(&surge->storage) - v->state.pkey));
        const float wanted = amount * kSlideClosesSemitones * std::min(1.0f, left / kSlideOfFullEffect);
        const float seconds = wanted > closedBySlide ? kSlideClosesSeconds : kSlideOpensSeconds;
        closedBySlide += (wanted - closedBySlide) * (1.0f - std::exp(-blockSeconds / seconds));
        if (surge->voices[0].empty() || (wanted <= 0.0f && closedBySlide < 0.01f)) closedBySlide = 0.0f;
        scene().filterunit[0].cutoff.val.f = cutoffAtRest - closedBySlide;
    }

    void moveOneBlock() {
        settle();
        if (gliding) {
            gliding = false;
            for (Glide& g : glides) {
                if (!g.moving) continue;
                g.at += kGlideShare * (g.target - g.at);
                if (std::fabs(g.target - g.at) < kGlideSettled) {
                    g.at = g.target;
                    g.moving = false;
                }
                gliding = gliding || g.moving;
                placeGlide(g);
            }
        }
        if (!fading) return;
        fading = false;
        for (Fade* f : { &second, &subVoice, &noiseVoice, &ring }) {
            if (f->at == f->target) continue;
            placeFade(*f, f->at < f->target ? std::min(f->target, f->at + kFadeStep) : std::max(f->target, f->at - kFadeStep));
            fading = fading || f->at != f->target;
        }
    }

    float motionNow(int n, float sampleRate) {
        motionPhase += motionHz * (float)n / sampleRate;
        if (motionPhase >= 1.0f) {
            motionPhase -= std::floor(motionPhase);
            motionDice = motionDice * 1664525u + 1013904223u;
            motionHeld = (float)(motionDice >> 8) / 8388608.0f - 1.0f;
        }
        if (targets(synthpatch::WaveSawDown)) return 1.0f - 2.0f * motionPhase;
        if (targets(synthpatch::WaveSawUp)) return 2.0f * motionPhase - 1.0f;
        if (targets(synthpatch::WaveSquare)) return motionPhase < 0.5f ? 1.0f : -1.0f;
        if (targets(synthpatch::WaveRandom)) return motionHeld;
        return std::sin(6.2831853f * motionPhase);
    }

    void widen(float* x, int n, float sampleRate) {
        float wide = value(synthpatch::Width);
        if (targets(synthpatch::ToWidth) && movement() > 0.0f) wide = std::clamp(wide + 0.5f * movement() * (1.0f + motionNow(n, sampleRate)), 0.0f, 1.0f);
        width.process(x, n, wide);
    }

    void setFxType(int slot, int type) {
        Parameter& t = patch().fx[slot].type;
        surge->setParameter01(surge->idForParameter(&t), Parameter::intScaledToFloat(type, t.val_max.i, t.val_min.i));
    }

    void buildPatch(int maxVoices) {
        auto& p = patch();
        auto& sc = scene();
        p.scenemode.val.i = sm_single;
        sc.osc[0].type.val.i = ot_twist;
        p.update_controls(false, &sc.osc[0], false);
        sc.osc[0].p[TwistOscillator::twist_lpg_response].deactivated = true;
        sc.osc[1].type.val.i = ot_twist;
        p.update_controls(false, &sc.osc[1], false);
        sc.osc[1].p[TwistOscillator::twist_lpg_response].deactivated = true;
        sc.osc[1].pitch.set_extend_range(true);
        sc.osc[2].type.val.i = ot_sine;
        p.update_controls(false, &sc.osc[2], false);
        sc.osc[2].octave.val.i = -1;
        sc.pitch.set_extend_range(true);
        sc.modulation_voice.reserve(kModulationRoutes);
        sc.modulation_scene.reserve(kModulationRoutes);
        second = { &sc.level_o2, &sc.mute_o2 };
        subVoice = { &sc.level_o3, &sc.mute_o3 };
        noiseVoice = { &sc.level_noise, &sc.mute_noise };
        ring = { &sc.level_ring_12, &sc.mute_ring_12 };
        sc.mute_o2.val.b = true;
        sc.mute_o3.val.b = true;
        sc.mute_noise.val.b = true;
        sc.mute_ring_12.val.b = true;
        surge->storage.sceneHardclipMode[1] = SurgeStorage::BYPASS_HARDCLIP;
        sc.filterblock_configuration.val.i = fc_serial1;
        setInt(sc.wsunit.type, (int)sst::waveshapers::WaveshaperType::wst_soft);
        setInt(sc.lfo[0].shape, lt_sine);
        setInt(p.polylimit, std::clamp(maxVoices, 1, 64));
        set01(sc.volume, 0.8f);
        setFxType(fxslot_send1, fxt_reverb2);
        setFxType(fxslot_send2, fxt_delay);
        for (int i = 0; i < 8; i++) surge->process();
        if (Parameter* m = fxParam(fxslot_send1, "Mix")) set01(*m, 1.0f);
        if (Parameter* m = fxParam(fxslot_send2, "Mix")) set01(*m, 1.0f);
        if (Parameter* fb = fxParam(fxslot_send2, "Feedback")) set01(*fb, 0.55f);
        spaceDecay = fxParam(fxslot_send1, "Decay Time");
        delayTimes[0] = fxParam(fxslot_send2, "Left");
        delayTimes[1] = fxParam(fxslot_send2, "Right");
        if (delayTimes[0]) freeDelaySeconds = std::exp2(delayTimes[0]->val.f);
        now = synthpatch::Patch::baseOf(synthpatch::Patch::kStartSound);
        modDepth(sc.filterunit[0].cutoff, ms_modwheel, 0.3f);
        modDepth(sc.osc[0].p[TwistOscillator::twist_timbre], ms_modwheel, 0.4f);
        for (int l = 0; l < kLayers; l++)
            for (int d = 0; d < kDials; d++) {
                dial[l][d] = synthpatch::layerDefaults[l][d];
                applyDial(l, d);
            }
        synthpatch::Patch().recall(now, [this](int n, float v) { turnPatch(n, v); });
        for (Glide& g : glides) g.at = g.target = g.legacy ? dial[g.layer][g.dial] : now.values[g.dial];
        for (int i = 0; i < 8; i++) surge->process();
    }
};

SurgeSynth::SurgeSynth() = default;

SurgeSynth::~SurgeSynth() {
    m_stop.store(true, std::memory_order_release);
    if (m_probe.joinable()) m_probe.join();
    if (m_threaded) {
        sem_post(&m_go);
        pthread_join(m_thread, nullptr);
        sem_destroy(&m_go);
        sem_destroy(&m_done);
    }
}

static void flushDenormals() {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ULL << 24);
    __asm__ volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__SSE2__)
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
}

void* SurgeSynth::workerMain(void* self) {
    SurgeSynth* s = (SurgeSynth*)self;
    flushDenormals();
    if (s->m_workerCore >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(s->m_workerCore, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
    for (;;) {
        while (sem_wait(&s->m_go) != 0) {}
        if (s->m_stop.load(std::memory_order_acquire)) break;
        const uint32_t job = s->m_workSeq++;
        const int slot = (int)(job % (uint32_t)kMaxDepth);
        const long stall = s->m_stallNs.load(std::memory_order_relaxed);
        if (stall > 0 && job == s->m_stallJob.load(std::memory_order_relaxed)) {
            timespec ts{stall / 1000000000L, stall % 1000000000L};
            nanosleep(&ts, nullptr);
        }
        const Job& todo = s->m_job[slot];
        s->m_mustEndNs = todo.dueNs - (int64_t)(kHeldBackMargin * s->workBlockNs());
        s->renderDirect(s->m_work[slot].data(), s->m_workFrames, todo.ends, todo.startsAtLeast);
        const float spareUs = (float)(todo.dueNs - monotonicNs()) / 1000.0f;
        if (spareUs < s->m_leastSpareUs.load(std::memory_order_relaxed)) s->m_leastSpareUs.store(spareUs, std::memory_order_relaxed);
        if (!s->m_waitForWorker && spareUs * 1000.0 < kTightBelowBlocks * s->workBlockNs()) s->m_isTight.store(true, std::memory_order_relaxed);
        sem_post(&s->m_done);
    }
    return nullptr;
}

bool SurgeSynth::startWorker(int core, int priority, int blockFrames) {
    if (!m_impl || m_threaded || blockFrames <= 0) return false;
    for (std::vector<float>& work : m_work) work.assign((size_t)blockFrames, 0.0f);
    m_depthPublished.store(m_depth, std::memory_order_relaxed);
    m_delivered.assign((size_t)blockFrames, 0.0f);
    m_workFrames = blockFrames;
    expectTheDearestNote();
    m_leastSpareUs.store((float)(kMaxDepth * workBlockNs() / 1000.0), std::memory_order_relaxed);
    m_graceNs = (long)(kLateGraceFraction * 1e9 * blockFrames / (m_sampleRate > 0.0f ? m_sampleRate : 48000.0f));
    sem_init(&m_go, 0, 0);
    sem_init(&m_done, 0, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    if (priority > 0) {
        sched_param sp{};
        sp.sched_priority = priority;
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
        pthread_attr_setschedparam(&attr, &sp);
    }
    m_workerCore = core;
    int rc = pthread_create(&m_thread, &attr, workerMain, this);
    if (rc != 0) {
        pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
        rc = pthread_create(&m_thread, &attr, workerMain, this);
    }
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        sem_destroy(&m_go);
        sem_destroy(&m_done);
        return false;
    }
    m_threaded = true;
    fprintf(stderr, "[synth] rendering on core %d, %d blocks ahead of %d-sample blocks\n", core, m_depth, blockFrames);
    if (m_inlineProbe) m_probe = std::thread([this, core, blockFrames] { probeInlineHeadroom(core, blockFrames); });
    return true;
}

void SurgeSynth::setDefaultDial(int layer, int dial, float v01) {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return;
    synthpatch::layerDefaults[layer][dial] = std::clamp(v01, 0.0f, 1.0f);
}

float SurgeSynth::defaultDial(int layer, int dial) {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return 0.0f;
    return synthpatch::layerDefaults[layer][dial];
}

const char* SurgeSynth::dialName(int layer, int dial) {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return "";
    return kNames[layer][dial];
}

bool SurgeSynth::init(float sampleRate, int maxVoices) {
    auto impl = std::make_unique<Impl>();
    impl->surge.reset(new SurgeSynthesizer(&impl->layer, SurgeStorage::skipPatchLoadDataPathSentinel));
    if (!impl->surge) return false;
    const auto seedRandom = [this, &impl] {
        if (!m_seed) return;
        impl->surge->storage.rngGen.g.seed(m_seed);
        impl->surge->storage.noiseRng.reseed(m_seed);
    };
    seedRandom();
    impl->surge->setSamplerate(sampleRate);
    impl->surge->time_data.tempo = 120;
    impl->surge->time_data.ppqPos = 0;
    impl->buildPatch(maxVoices);
    seedRandom();
    m_blockSize = BLOCK_SIZE;
    m_sampleRate = sampleRate;
    m_maxVoices = std::clamp(maxVoices, 1, 64);
    m_cap = m_maxVoices;
    m_capPublished.store(m_cap, std::memory_order_relaxed);
    m_pos = m_blockSize;
    m_gainStep = 1.0f / (0.01f * sampleRate);
    m_impl = std::move(impl);
    if (m_announces) fprintf(stderr, "[synth] surge engine ready: %d-sample blocks, %d voices, %.0f Hz\n", m_blockSize, maxVoices, sampleRate);
    return true;
}

bool SurgeSynth::push(const Event& e) {
    uint32_t h = m_head.load(std::memory_order_relaxed);
    uint32_t t = m_tail.load(std::memory_order_acquire);
    if (h - t >= kQueue) return false;
    m_queue[h % kQueue] = e;
    m_head.store(h + 1, std::memory_order_release);
    return true;
}

void SurgeSynth::pushTimed(int offset, const Event& e) {
    const uint32_t h = m_timedHead.load(std::memory_order_relaxed);
    if (h - m_timedTail.load(std::memory_order_acquire) >= kQueue) return;
    m_timedQueue[h % kQueue] = TimedEvent{ offset, e };
    m_timedHead.store(h + 1, std::memory_order_release);
}

void SurgeSynth::scheduleNoteOn(int offset, int note, int velocity) {
    pushTimed(offset, {EvNoteOn, (uint8_t)std::clamp(note, 0, 127), (uint8_t)std::clamp(velocity, 1, 127), 0.0f});
}
void SurgeSynth::scheduleNoteOff(int offset, int note) {
    pushTimed(offset, {EvNoteOff, (uint8_t)std::clamp(note, 0, 127), 0, 0.0f});
}

void SurgeSynth::applyTimedBefore(int offset, uint32_t end) {
    uint32_t t = m_timedTail.load(std::memory_order_relaxed);
    while (t != end && m_timedQueue[t % kQueue].offset < offset) {
        apply(m_timedQueue[t % kQueue].event);
        t++;
    }
    m_timedTail.store(t, std::memory_order_release);
}

void SurgeSynth::applyTimed(uint32_t end) { applyTimedBefore(INT_MAX, end); }

void SurgeSynth::noteOn(int note, int velocity) {
    push({EvNoteOn, (uint8_t)std::clamp(note, 0, 127), (uint8_t)std::clamp(velocity, 1, 127), 0.0f});
}
void SurgeSynth::noteOff(int note) { push({EvNoteOff, (uint8_t)std::clamp(note, 0, 127), 0, 0.0f}); }
void SurgeSynth::allNotesOff() { push({EvAllOff, 0, 0, 0.0f}); }
void SurgeSynth::pitchBend(int value) { push({EvBend, 0, 0, (float)std::clamp(value, -8192, 8191)}); }
void SurgeSynth::modWheel(int value) { push({EvCC, 1, (uint8_t)std::clamp(value, 0, 127), 0.0f}); }
void SurgeSynth::sustain(bool down) { push({EvCC, 64, (uint8_t)(down ? 127 : 0), 0.0f}); }
void SurgeSynth::setDial(int layer, int dial, float v01) {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return;
    const int n = synthpatch::kDialOfLayer[layer][dial];
    const float v = std::clamp(v01, 0.0f, 1.0f);
    m_patch.set(n, synthpatch::Patch::fromLayer(layer, dial, v), [](int, float) {});
    push({EvDial, (uint8_t)layer, (uint8_t)dial, v});
}
float SurgeSynth::dial(int layer, int dial) const {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return 0.0f;
    const int n = synthpatch::kDialOfLayer[layer][dial];
    return synthpatch::Patch::toLayer(n, m_patch.value(n));
}
void SurgeSynth::sendPatchDial(int n, float v01) {
    for (int l = 0; l < kLayers; l++)
        for (int d = 0; d < kDials; d++)
            if (synthpatch::kDialOfLayer[l][d] == n) {
                push({EvDial, (uint8_t)l, (uint8_t)d, synthpatch::Patch::toLayer(n, v01)});
                return;
            }
    push({EvPatch, (uint8_t)n, 0, v01});
}
void SurgeSynth::setPatchDial(int n, float v01) {
    m_patch.set(n, v01, [this](int dial, float v) { sendPatchDial(dial, v); });
}
void SurgeSynth::recallPatch(const synthpatch::State& state) {
    m_patch.recall(state, [this](int dial, float v) { sendPatchDial(dial, v); });
}
void SurgeSynth::setEngaged(bool on) {
    m_engaged.store(on, std::memory_order_relaxed);
    push({EvEngage, (uint8_t)(on ? 1 : 0), 0, 0.0f});
}

void SurgeSynth::apply(const Event& e) {
    SurgeSynthesizer* s = m_impl->surge.get();
    switch (e.type) {
    case EvNoteOn: s->playNote(0, (char)e.a, (char)e.b, 0); break;
    case EvNoteOff: s->releaseNote(0, (char)e.a, 0); break;
    case EvAllOff: s->allNotesOff(); break;
    case EvBend: s->pitchBend(0, (int)e.v); break;
    case EvCC: s->channelController(0, e.a, e.b); break;
    case EvDial: m_impl->turn(true, e.a, e.b, e.v); break;
    case EvPatch: m_impl->turn(false, 0, e.a, e.v); break;
    case EvEngage:
        m_gainTarget = e.a ? 1.0f : 0.0f;
        if (!e.a) {
            s->channelController(0, 64, 0);
            s->pitchBend(0, 0);
            s->allNotesOff();
        }
        break;
    }
}

bool SurgeSynth::hasTimeForANote() const {
    return (double)monotonicNs() + m_noteStartNs + m_blockNs + (m_startedInBlock + 1) * m_noteFirstBlockNs < (double)m_mustEndNs;
}

void SurgeSynth::expectTheDearestNote() {
    m_noteStartNs = 0.0;
    m_noteFirstBlockNs = kDearestNoteOnAPiNs;
}

void SurgeSynth::learnFromBlock(double blockNs) {
    if (m_startedInBlock == 0) m_blockNs = blockNs;
    else m_noteFirstBlockNs = std::max(m_noteFirstBlockNs, (blockNs - m_blockNs) / m_startedInBlock);
}

void SurgeSynth::drain(uint32_t end, uint32_t startsAtLeast) {
    m_impl->settle();
    uint32_t t = m_tail.load(std::memory_order_relaxed);
    m_startedInBlock = 0;
    while (t != end) {
        const Event& e = m_queue[t % kQueue];
        const bool startsANote = e.type == EvNoteOn;
        const bool mayWait = (int32_t)(t - startsAtLeast) >= 0;
        if (startsANote && mayWait && !hasTimeForANote()) {
            m_notesHeldBack.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        const int64_t from = startsANote ? monotonicNs() : 0;
        apply(e);
        if (startsANote) {
            if (m_startedInBlock++ == 0) {
                m_noteStartNs *= kDearestNoteFades;
                m_noteFirstBlockNs *= kDearestNoteFades;
            }
            m_noteStartNs = std::max(m_noteStartNs, (double)(monotonicNs() - from));
        } else if (e.type == EvDial || e.type == EvPatch) {
            expectTheDearestNote();
        }
        t++;
    }
    m_tail.store(t, std::memory_order_release);
}

void SurgeSynth::sayTaken(QueueEnds ends) {
    if (ends.untimed == m_saidTaken.untimed && ends.timed == m_saidTaken.timed) return;
    m_saidTaken = ends;
    noteHeard(FlightKind::NoteTaken, (int)NoteTaker::Synth, ends.untimed, ends.timed);
}

void SurgeSynth::render(float* out, int n) {
    if (!m_impl) {
        for (int i = 0; i < n; i++) out[i] = 0.0f;
        return;
    }
    if (!m_threaded || n != m_workFrames) {
        const QueueEnds all = queueEnds();
        sayTaken(all);
        renderDirect(out, n, all, all.untimed);
        return;
    }
    const QueueEnds now = queueEnds();
    sayTaken(now);
    m_seen[m_renderCalls % (kMaxDepth + 1)] = now;
    m_renderCalls++;
    keepRoomForThisSound(now);
    if (!m_inline && (m_inlineWanted || m_inlineForced) && !m_fallenBack && quiescentForInline(now)) enterInline();
    if (m_inline) {
        renderInline(out, n, dueAt(now, 0));
        return;
    }
    const int slot = m_callSlot;
    if (m_pending[slot]) {
        bool done;
        if (m_waitForWorker) {
            while (sem_wait(&m_done) != 0) {}
            done = true;
        } else {
            done = sem_trywait(&m_done) == 0;
            if (!done && m_graceNs > 0) {
                timespec a, c;
                clock_gettime(CLOCK_MONOTONIC, &a);
                do {
                    done = sem_trywait(&m_done) == 0;
                    if (done) break;
                    clock_gettime(CLOCK_MONOTONIC, &c);
                } while ((c.tv_sec - a.tv_sec) * 1000000000L + (c.tv_nsec - a.tv_nsec) < m_graceNs);
            }
        }
        if (!done) {
            conceal(out, n);
            m_late.fetch_add(1, std::memory_order_relaxed);
            m_wasLate = true;
            return;
        }
        m_pending[slot] = false;
        deliver(out, n, m_work[m_consumeSeq % kMaxDepth].data());
        m_consumeSeq++;
    } else if (m_refilled < m_refillBlocks) {
        refillGap(out, n);
    } else {
        for (int i = 0; i < n; i++) out[i] = m_delivered[(size_t)i] = 0.0f;
    }
    orderWhatIsNext();
}

double SurgeSynth::workBlockNs() const { return 1e9 * m_workFrames / (m_sampleRate > 0.0f ? m_sampleRate : 48000.0f); }

SurgeSynth::QueueEnds SurgeSynth::seenInTimeFor(int blocksAhead) const {
    return m_seen[(m_renderCalls - 1 - (uint32_t)(kMaxDepth - blocksAhead)) % (kMaxDepth + 1)];
}

SurgeSynth::QueueEnds SurgeSynth::dueAt(QueueEnds now, int depth) const {
    const uint32_t seen = seenInTimeFor(depth).timed;
    const uint32_t applied = m_timedTail.load(std::memory_order_acquire);
    return { now.untimed, (int32_t)(seen - applied) < 0 ? applied : seen };
}

bool SurgeSynth::nothingInFlight(QueueEnds due) const {
    for (const bool pending : m_pending) if (pending) return false;
    const bool queued = due.untimed != m_tail.load(std::memory_order_relaxed) || due.timed != m_timedTail.load(std::memory_order_relaxed);
    return !queued && m_workerIdle.load(std::memory_order_acquire);
}

void SurgeSynth::keepRoomForThisSound(QueueEnds now) {
    const bool deeper = m_depth < kMaxDepth && (m_wasLate || m_isTight.load(std::memory_order_relaxed));
    const bool shallower = !deeper && m_deeperForASound && m_patch.sound() != m_tightSound;
    if (m_inline || !(deeper || shallower) || !nothingInFlight(now)) return;
    m_deeperForASound = deeper && !m_wasLate;
    m_tightSound = m_patch.sound();
    m_wasLate = false;
    m_isTight.store(false, std::memory_order_relaxed);
    m_depth += deeper ? 1 : -1;
    m_depthPublished.store(m_depth, std::memory_order_relaxed);
}

void SurgeSynth::orderWhatIsNext() {
    const QueueEnds now = m_seen[(m_renderCalls - 1) % (kMaxDepth + 1)];
    m_orderedAhead = std::max(m_orderedAhead - 1, m_depth - 1);
    if (m_orderedAhead < m_depth) order(now, ++m_orderedAhead);
    while (m_orderedAhead < kMaxDepth && dueAt(now, kMaxDepth).timed != dueAt(now, m_orderedAhead).timed) order(now, ++m_orderedAhead);
    m_callSlot = (m_callSlot + 1) % (kMaxDepth + 1);
}

void SurgeSynth::order(QueueEnds now, int blocksAhead) {
    const QueueEnds ends = dueAt(now, blocksAhead);
    const bool queued = ends.untimed != m_tail.load(std::memory_order_relaxed) || ends.timed != m_timedTail.load(std::memory_order_relaxed);
    if (!queued && m_workerIdle.load(std::memory_order_acquire)) return;
    const bool holdsNotesBack = m_depth < kMaxDepth && (!m_waitForWorker || m_stallNs.load(std::memory_order_relaxed) > 0);
    m_job[m_postSeq % kMaxDepth] = { ends, holdsNotesBack ? seenInTimeFor(blocksAhead).untimed : ends.untimed, monotonicNs() + (int64_t)(blocksAhead * workBlockNs()) };
    m_postSeq++;
    m_pending[(m_callSlot + blocksAhead) % (kMaxDepth + 1)] = true;
    sem_post(&m_go);
}

void SurgeSynth::refillGap(float* out, int n) {
    const int gapSamples = m_refillBlocks * n;
    const bool reversed = m_refilled % 2 == 0;
    for (int i = 0; i < n; i++) {
        const int src = reversed ? n - 1 - i : i;
        const int remaining = gapSamples - 1 - (m_refilled * n + i);
        out[i] = m_delivered[(size_t)src] * (float)remaining / (float)gapSamples;
    }
    m_refilled++;
    m_concealed = true;
}

void SurgeSynth::deliver(float* out, int n, const float* src) {
    for (int i = 0; i < n; i++) m_delivered[(size_t)i] = src[i];
    if (m_concealed) aloop::fadeInCopy(out, src, n, 1);
    else for (int i = 0; i < n; i++) out[i] = src[i];
    m_concealed = false;
}

void SurgeSynth::conceal(float* out, int n) {
    if (m_concealed) std::fill(out, out + n, 0.0f);
    else aloop::concealMirror(out, m_delivered.data(), n, 1);
    m_concealed = true;
}

void SurgeSynth::govern(double seconds, int n) {
    double load = seconds * (double)m_sampleRate / (double)n;
    m_loadAvg += 0.05 * (load - m_loadAvg);
    m_loadFast += 0.25 * (load - m_loadFast);
    m_loadPublished.store((float)m_loadAvg, std::memory_order_relaxed);
    double limit = m_inline ? m_inlineLimit : (m_threaded ? kThreadedLoadLimit : kInlineLoadLimit);
    SurgeSynthesizer* s = m_impl->surge.get();
    if (m_cooldown > 0) {
        m_cooldown--;
        return;
    }
    if (m_loadFast > limit) {
        if (++m_overBlocks >= kOverBlocksToShed) {
            m_overBlocks = 0;
            m_underBlocks = 0;
            m_loadFast = limit * 0.9;
            m_cooldown = (int)(kShedCooldownSeconds * m_sampleRate / n);
            int playing = s->getNonUltrareleaseVoices(0);
            bool shed = false;
            if (playing > 1) for (SurgeVoice* v : s->voices[0]) {
                if (!v->state.uberrelease) {
                    v->uber_release();
                    m_shed.fetch_add(1, std::memory_order_relaxed);
                    shed = true;
                    break;
                }
            }
            int cap = shed ? std::max(1, std::min(m_cap, playing - 1)) : m_cap;
            if (cap != m_cap) {
                m_cap = cap;
                m_impl->setInt(m_impl->patch().polylimit, m_cap);
                m_capPublished.store(m_cap, std::memory_order_relaxed);
            }
        }
        return;
    }
    m_overBlocks = 0;
    if (m_cap < m_maxVoices && m_loadAvg < 0.5 * limit) {
        if (++m_underBlocks >= (int)(kRestoreSeconds * m_sampleRate / n)) {
            m_underBlocks = 0;
            m_cap++;
            m_impl->setInt(m_impl->patch().polylimit, m_cap);
            m_capPublished.store(m_cap, std::memory_order_relaxed);
        }
    } else {
        m_underBlocks = 0;
    }
}

bool SurgeSynth::skipsWithoutRender(QueueEnds ends) const {
    if (m_tail.load(std::memory_order_relaxed) != ends.untimed || m_timedTail.load(std::memory_order_relaxed) != ends.timed) return false;
    if (m_gain == 0.0f && m_gainTarget == 0.0f) return true;
    return m_impl->surge->voices[0].empty() && m_gain == m_gainTarget && m_quietSamples >= (int)(kQuietSkipSeconds * m_sampleRate);
}

void SurgeSynth::renderDirect(float* out, int n, QueueEnds ends, uint32_t startsAtLeast) {
    const bool timed = !skipsWithoutRender(ends);
    m_lastRenderNs = 0.0;
    std::chrono::steady_clock::time_point started{};
    if (timed) started = std::chrono::steady_clock::now();
    std::optional<rtarena::Scope> arenaScope;
    if (m_arenaRender) arenaScope.emplace();
    drain(ends.untimed, startsAtLeast);
    SurgeSynthesizer* s = m_impl->surge.get();
    bool idle = m_gain == 0.0f && m_gainTarget == 0.0f;
    if (idle) {
        applyTimed(ends.timed);
        for (int i = 0; i < n; i++) out[i] = 0.0f;
        m_peak.store(0.0f, std::memory_order_relaxed);
        m_voices.store(0, std::memory_order_relaxed);
        m_workerIdle.store(true, std::memory_order_release);
        return;
    }
    const bool voicesSounding = !s->voices[0].empty();
    const bool notesScheduled = m_timedTail.load(std::memory_order_relaxed) != ends.timed;
    if (!voicesSounding && !notesScheduled && m_gain == m_gainTarget && m_quietSamples >= (int)(kQuietSkipSeconds * m_sampleRate)) {
        for (int i = 0; i < n; i++) out[i] = 0.0f;
        m_pos = m_blockSize;
        m_loadPublished.store(0.0f, std::memory_order_relaxed);
        m_peak.store(0.0f, std::memory_order_relaxed);
        m_voices.store(0, std::memory_order_relaxed);
        m_workerIdle.store(true, std::memory_order_release);
        return;
    }
    m_workerIdle.store(false, std::memory_order_release);
    const int64_t soundsFrom = monotonicNs();
    for (int i = 0; i < n;) {
        if (m_pos >= m_blockSize) {
            applyTimedBefore(i + m_blockSize, ends.timed);
            m_impl->gateSends(m_blockSize, m_sampleRate);
            m_impl->followTempo(m_bpm.load(std::memory_order_relaxed));
            m_impl->moveOneBlock();
            m_impl->followSlide((float)m_blockSize / m_sampleRate);
            s->process();
            const float* left = s->output[0];
            const float* right = s->output[1];
            for (int k = 0; k < m_blockSize; k++) m_block[k] = left[k] + right[k];
            m_impl->widen(m_block, m_blockSize, m_sampleRate);
            m_pos = 0;
        }
        const int run = std::min(n - i, m_blockSize - m_pos);
        const float* src = m_block + m_pos;
        float* dst = out + i;
        if (m_gain == m_gainTarget) {
            const float g = m_gain * kMonoSumGain;
            for (int k = 0; k < run; k++) dst[k] = src[k] * g;
        } else {
            for (int k = 0; k < run; k++) {
                if (m_gain < m_gainTarget) m_gain = std::min(m_gainTarget, m_gain + m_gainStep);
                else if (m_gain > m_gainTarget) m_gain = std::max(m_gainTarget, m_gain - m_gainStep);
                dst[k] = src[k] * (m_gain * kMonoSumGain);
            }
        }
        m_pos += run;
        i += run;
    }
    applyTimed(ends.timed);
    learnFromBlock((double)(monotonicNs() - soundsFrom));
    const float pk = absPeak(out, n);
    m_peak.store(pk, std::memory_order_relaxed);
    if (!voicesSounding && !notesScheduled && pk < kQuietPeak) m_quietSamples += n;
    else m_quietSamples = 0;
    m_voices.store(s->getNonUltrareleaseVoices(0), std::memory_order_relaxed);
    if (!timed) return;
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    m_lastRenderNs = seconds * 1e9;
    if (m_governs && !m_inlinePinned) govern(seconds, n);
}

bool SurgeSynth::quiescentForInline(QueueEnds now) const {
    for (const bool pending : m_pending) if (pending) return false;
    return m_inlineForced || nothingInFlight(now);
}

double SurgeSynth::inlineLoadLimit() const {
    if (m_graphP999Ns < 0.0 || m_periodNs <= 0.0) return kInlineLoadLimit;
    const double share = kInlineLimitMargin * (kInlineShareOfPeriod - m_graphP999Ns / m_periodNs);
    return std::clamp(share, kInlineLimitFloor, kThreadedLoadLimit);
}

void SurgeSynth::enterInline() {
    flushDenormals();
    m_inline = true;
    m_inlineForced = false;
    m_concealed = false;
    m_inlineLimit = inlineLoadLimit();
    m_inlinePublished.store(true, std::memory_order_relaxed);
}

void SurgeSynth::renderInline(float* out, int n, QueueEnds due) {
    renderDirect(out, n, due, due.untimed);
    const double graphNs = m_graphP999Ns > 0.0 ? m_graphP999Ns : 0.0;
    const bool overBudget = m_lastRenderNs > 0.0 && m_periodNs > 0.0 && m_lastRenderNs + graphNs > kInlineShareOfPeriod * m_periodNs;
    if (m_fallbackForced || (overBudget && !m_inlinePinned)) fallBackToWorker(out, n);
}

void SurgeSynth::fallBackToWorker(const float* lastOut, int n) {
    std::copy(lastOut, lastOut + n, m_delivered.begin());
    m_concealed = false;
    m_inline = false;
    m_inlineWanted = false;
    m_fallbackForced = false;
    m_fallenBack = true;
    m_refillBlocks = m_depth - 1;
    m_refilled = 0;
    m_inlinePublished.store(false, std::memory_order_relaxed);
    m_inlineFallbacks.fetch_add(1, std::memory_order_relaxed);
    m_orderedAhead = 0;
    orderWhatIsNext();
}

double SurgeSynth::graphWindowP999Ns() const {
    const uint32_t rank = (uint32_t)std::ceil(kP999 * (double)m_graphCount);
    uint32_t below = 0;
    for (int b = 0; b < kGraphBins; b++) {
        below += m_graphBins[b];
        if (below >= rank) return (double)(b + 1) * m_periodNs / (double)kGraphBins;
    }
    return m_periodNs;
}

void SurgeSynth::noteGraphWork(double graphNs, double periodNs) {
    if (periodNs <= 0.0) return;
    m_periodNs = periodNs;
    const int bin = std::clamp((int)(graphNs / periodNs * (double)kGraphBins), 0, kGraphBins - 1);
    m_graphBins[bin]++;
    if (++m_graphCount < (uint32_t)std::ceil(kGraphWindowSeconds * 1e9 / periodNs)) return;
    const double windowNs = graphWindowP999Ns();
    std::fill(m_graphBins, m_graphBins + kGraphBins, 0u);
    m_graphCount = 0;
    m_graphP999Ns = std::max(windowNs, m_graphPrevWindowNs);
    m_graphPrevWindowNs = windowNs;
    m_graphP999Published.store(m_graphP999Ns, std::memory_order_relaxed);
    if (m_inline) m_inlineLimit = inlineLoadLimit();
    decideInline();
}

void SurgeSynth::decideInline() {
    if (m_inlineDecided || !m_threaded) return;
    const double probeNs = m_probeP999Ns.load(std::memory_order_acquire);
    if (probeNs < 0.0) return;
    m_inlineDecided = true;
    m_inlineWanted = probeNs + m_graphP999Ns < kInlineShareOfPeriod * m_periodNs;
}

void SurgeSynth::probeInlineHeadroom(int core, int blockFrames) {
    sched_param normal{};
    pthread_setschedparam(pthread_self(), SCHED_OTHER, &normal);
    if (core >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(core, &set);
        pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
    flushDenormals();
    auto probe = std::make_unique<SurgeSynth>();
    probe->m_announces = false;
    probe->m_governs = false;
    probe->m_arenaRender = false;
    probe->m_inlineProbe = false;
    probe->setRandomSeed(m_seed);
    if (!probe->init(m_sampleRate, m_maxVoices)) {
        m_probeP999Ns.store(HUGE_VAL, std::memory_order_release);
        return;
    }
    probe->setEngaged(true);
    for (int note : kProbeChord) probe->noteOn(note, 100);
    std::vector<float> block((size_t)blockFrames, 0.0f);
    std::vector<double> blockNs;
    blockNs.reserve(kProbeBlocks);
    for (int b = 0; b < kProbeBlocks; b++) {
        if (m_stop.load(std::memory_order_acquire)) return;
        const double started = threadCpuNs();
        probe->render(block.data(), blockFrames);
        blockNs.push_back(threadCpuNs() - started);
    }
    std::sort(blockNs.begin(), blockNs.end());
    const size_t rank = (size_t)std::ceil(kP999 * (double)blockNs.size());
    const double p999 = blockNs[rank > 0 ? rank - 1 : 0];
    m_probeP999Ns.store(p999, std::memory_order_release);
    fprintf(stderr, "[synth] inline probe: %d-note chord, %d voices, p99.9 %.1f us per %d-sample block on core %d\n",
            kProbeVoices, m_maxVoices, p999 / 1000.0, blockFrames, core);
}

float SurgeSynth::absPeak(const float* x, int n) {
    uint32_t best = 0;
    for (int i = 0; i < n; i++) {
        uint32_t bits;
        std::memcpy(&bits, &x[i], sizeof bits);
        bits &= 0x7fffffffu;
        best = bits > best ? bits : best;
    }
    float peak;
    std::memcpy(&peak, &best, sizeof peak);
    return peak;
}

}

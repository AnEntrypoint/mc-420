#ifndef ALOOP_LOFI_CHAIN_H
#define ALOOP_LOFI_CHAIN_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx_kernels.h"

namespace aloop {

class LofiChain {
public:
    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        m_samplesPerMs = m_sampleRate / 1000.0f;
        const int block = blockSize > 0 ? blockSize : 64;
        m_controlPole = blockRampPole(sampleRate, block, kControlSmoothingSeconds);
        m_flutterTurnsPerSample = kFlutterRateHz / m_sampleRate;
        m_bankSpeedSeen = -1.0f;
        const double vinylLowC = 1.0 / std::tan(kPi * kVinylLowpassHz / (double)sampleRate);
        m_vinylLowB = (float)(1.0 / (1.0 + vinylLowC));
        m_vinylLowA1 = (float)((1.0 - vinylLowC) / (1.0 + vinylLowC));
        const double vinylHighC = 1.0 / std::tan(kPi * kVinylHighpassHz / (double)sampleRate);
        m_vinylHighB = (float)(vinylHighC / (1.0 + vinylHighC));
        m_vinylHighA1 = (float)((1.0 - vinylHighC) / (1.0 + vinylHighC));
        std::memset(m_flangeLine, 0, sizeof m_flangeLine);
        std::memset(m_flutterLine, 0, sizeof m_flutterLine);
        m_ready = true;
    }

    float* controlCell(const char* symbol) {
        const char* name = std::strncmp(symbol, "fx2/", 4) == 0 ? symbol + 4 : symbol;
        for (Control& c : m_controls) {
            if (std::strcmp(c.name, name) == 0) return &c.value;
        }
        return nullptr;
    }

    void setGatePhases(double start01, double nextStart01) {
        m_gateSpan.start = start01;
        m_gateSpan.nextStart = nextStart01;
    }

    bool bypassed() const {
        for (const BlockRamp& r : m_amounts) {
            if (!r.silent()) return false;
        }
        return true;
    }

    void process(float* buf, int n) {
        if (n <= 0 || !m_ready) return;
        for (int k = 0; k < kAmountCount; k++) m_amounts[k].follow(cellValue(m_controls[k].value), m_controlPole);
        const float bankSpeed = cellValue(m_controls[kBankSpeedControl].value);
        if (bankSpeed != m_bankSpeedSeen) {
            m_bankSpeedSeen = bankSpeed;
            m_bankTurnsPerSample = kBankRateMinHz / m_sampleRate * std::pow(10.0f, kBankRateDecades * bankSpeed);
        }
        const bool bankLfoUsed = !silent(kFlanger) || !silent(kTremolo) || !silent(kPhaser);
        const bool flutterLfoUsed = !silent(kFlutter);
        prepareDistortion(n);
        float bankLfo[kChunk];
        float flutterLfo[kChunk];
        for (int done = 0; done < n; done += kChunk) {
            const int len = std::min(kChunk, n - done);
            float* x = buf + done;
            if (bankLfoUsed) m_bankTurn = fillTableStepSine(m_bankTurn, m_bankTurnsPerSample, bankLfo, len);
            if (flutterLfoUsed) m_flutterTurn = fillTableStepSine(m_flutterTurn, m_flutterTurnsPerSample, flutterLfo, len);
            const Span span{done, len, n};
            flanger(x, span, bankLfo);
            tremolo(x, span, bankLfo);
            phaser(x, span, bankLfo);
            distortion(x, span);
            bitcrush(x, len);
            vinyl(x, span);
            flutter(x, span, flutterLfo);
        }
        if (!bankLfoUsed) m_bankTurn = advancedTurn(m_bankTurn, m_bankTurnsPerSample, n);
        if (!flutterLfoUsed) m_flutterTurn = advancedTurn(m_flutterTurn, m_flutterTurnsPerSample, n);
        if (silent(kVinyl)) skipNoise(n);
        if (!silent(kGate)) applyBeatGate(0, m_gateSpan, m_amounts[kGate], buf, n);
    }

private:
    enum Amount { kFlanger, kTremolo, kPhaser, kDistortion, kBitcrush, kVinyl, kFlutter, kGate, kAmountCount };
    static constexpr int kBankSpeedControl = kAmountCount;
    static constexpr int kControlCount = kAmountCount + 1;
    static constexpr int kChunk = 64;
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr float kControlSmoothingSeconds = 0.005f;
    static constexpr float kBankRateMinHz = 0.1f;
    static constexpr float kBankRateDecades = 2.0f;
    static constexpr float kFlutterRateHz = 9.0f;
    static constexpr float kFlangeDepthMinMs = 1.0f;
    static constexpr float kFlangeDepthMaxMsBase = 10.0f;
    static constexpr float kFlangeDepthMaxMsCrazy = 45.0f;
    static constexpr float kFlangeFeedbackMin = 0.5f;
    static constexpr float kFlangeFeedbackMax = 0.93f;
    static constexpr int kFlangeLongestDelay = 4097;
    static constexpr uint32_t kFlangeLineMask = 8191;
    static constexpr float kDriveMax = 24.0f;
    static constexpr float kToneMinHz = 1200.0f;
    static constexpr float kToneMaxHz = 9000.0f;
    static constexpr double kButterworthSecondOrderA1 = 1.41421356237309505;
    static constexpr float kBitsMax = 24.0f;
    static constexpr float kBitsMin = 2.0f;
    static constexpr double kVinylLowpassHz = 3500.0;
    static constexpr double kVinylHighpassHz = 150.0;
    static constexpr float kVinylBedLevel = 0.12f;
    static constexpr uint32_t kNoiseMultiplier = 1103515245u;
    static constexpr uint32_t kNoiseIncrement = 12345u;
    static constexpr float kFlutterCenterMs = 8.0f;
    static constexpr float kFlutterMaxSwingMs = 3.0f;
    static constexpr int kFlutterLongestDelay = 1025;
    static constexpr uint32_t kFlutterLineMask = 2047;
    static constexpr int kPhaserStages = 6;
    static constexpr int kOscTableSteps = 65536;

    struct Control {
        const char* name;
        float value;
    };

    struct Span {
        int offset;
        int len;
        int blockLen;
    };

    struct Ramp {
        float at;
        float step;
        float operator[](int i) const { return at + step * (float)i; }
    };

    static float cellValue(const float& cell) {
        float v;
        __atomic_load(&cell, &v, __ATOMIC_RELAXED);
        return v;
    }

    static float noiseScale() { return (float)(1.0 / 2147483647.0); }

    static float fillTableStepSine(float turn, float turnsPerSample, float* out, int len) {
        const float stepsPerTurn = (float)kOscTableSteps;
        const float turnPerStep = 1.0f / stepsPerTurn;
        for (int i = 0; i < len; i++) {
            out[i] = sineOfTurns((float)(int)(turn * stepsPerTurn) * turnPerStep);
            turn = fractionalPart(turn + turnsPerSample);
        }
        return turn;
    }

    bool silent(Amount a) const { return m_amounts[a].silent(); }

    Ramp rampOver(Amount a, const Span& s) const {
        const BlockRamp& r = m_amounts[a];
        const float step = r.stepPer(s.blockLen);
        return Ramp{r.from() + step * (float)s.offset, step};
    }

    static float splitDelay(float delaySamples, int longest, int& whole) {
        const float clamped = std::max(0.0f, std::min((float)longest, delaySamples));
        whole = (int)clamped;
        return clamped - (float)whole;
    }

    void flanger(float* x, const Span& s, const float* lfo) {
        float* const line = m_flangeLine;
        const uint32_t w = m_flangeWrite;
        m_flangeWrite = w + (uint32_t)s.len;
        if (silent(kFlanger)) {
            for (int i = 0; i < s.len; i++) line[(w + (uint32_t)i) & kFlangeLineMask] = x[i];
            return;
        }
        const Ramp amount = rampOver(kFlanger, s);
        const float samplesPerMs = m_samplesPerMs;
        for (int i = 0; i < s.len; i++) {
            const float a = amount[i];
            const float depthMaxMs = kFlangeDepthMaxMsBase + a * (kFlangeDepthMaxMsCrazy - kFlangeDepthMaxMsBase);
            const float centerMs = (kFlangeDepthMinMs + depthMaxMs) / 2.0f;
            const float swingMs = (depthMaxMs - kFlangeDepthMinMs) / 2.0f;
            int whole = 0;
            const float frac = splitDelay((centerMs + lfo[i] * swingMs) * samplesPerMs, kFlangeLongestDelay, whole);
            const uint32_t at = w + (uint32_t)i;
            const float fedBack = line[(at - 1u - (uint32_t)whole) & kFlangeLineMask] * (1.0f - frac) +
                                  line[(at - 2u - (uint32_t)whole) & kFlangeLineMask] * frac;
            const float feedback = kFlangeFeedbackMin + a * (kFlangeFeedbackMax - kFlangeFeedbackMin);
            const float dry = x[i];
            line[at & kFlangeLineMask] = tanhRational(dry + feedback * fedBack);
            const float wet = line[(at - (uint32_t)whole) & kFlangeLineMask] * (1.0f - frac) +
                              line[(at - 1u - (uint32_t)whole) & kFlangeLineMask] * frac;
            x[i] = dry + a * (wet - dry);
        }
    }

    void tremolo(float* x, const Span& s, const float* lfo) const {
        if (silent(kTremolo)) return;
        const Ramp amount = rampOver(kTremolo, s);
        for (int i = 0; i < s.len; i++) {
            const float lfoUnipolar = (lfo[i] + 1.0f) * 0.5f;
            x[i] = x[i] * (1.0f - amount[i] * (1.0f - lfoUnipolar));
        }
    }

    static float phaserCoefficient(float s) {
        return -0.86546373135f + s * (0.10302622264f + s * (-0.0052522095796f + s * (0.00038691339832f + s * (-2.5984786127e-05f + s * 1.8051996959e-06f))));
    }

    void phaser(float* x, const Span& s, const float* lfo) {
        if (silent(kPhaser)) {
            m_phaserRunning = false;
            return;
        }
        if (!m_phaserRunning) {
            for (int k = 0; k < kPhaserStages; k++) m_phaserIn[k] = m_phaserOut[k] = x[0];
            m_phaserRunning = true;
        }
        float in[kPhaserStages];
        float out[kPhaserStages];
        for (int k = 0; k < kPhaserStages; k++) {
            in[k] = m_phaserIn[k];
            out[k] = m_phaserOut[k];
        }
        const Ramp amount = rampOver(kPhaser, s);
        for (int i = 0; i < s.len; i++) {
            const float c = phaserCoefficient(lfo[i]);
            const float dry = x[i];
            float v = dry;
            for (int k = 0; k < kPhaserStages; k++) {
                const float y = c * v + in[k] - c * out[k];
                in[k] = v;
                out[k] = y;
                v = y;
            }
            x[i] = dry + amount[i] * (v - dry);
        }
        for (int k = 0; k < kPhaserStages; k++) {
            m_phaserIn[k] = in[k];
            m_phaserOut[k] = out[k];
        }
    }

    static float driveOf(float a) { return 1.0f + a * kDriveMax; }

    void prepareDistortion(int n) {
        const BlockRamp& r = m_amounts[kDistortion];
        if (r.silent()) {
            m_distortionRunning = false;
            return;
        }
        m_driveNormFrom = 1.0f / tanhRational(driveOf(r.from()));
        m_driveNormStep = (1.0f / tanhRational(driveOf(r.to())) - m_driveNormFrom) / (float)n;
        const double toneHz = (double)kToneMaxHz - (double)r.to() * (double)(kToneMaxHz - kToneMinHz);
        const double c = 1.0 / std::tan(kPi * toneHz / (double)m_sampleRate);
        const double csq = c * c;
        const double d = 1.0 + kButterworthSecondOrderA1 * c + csq;
        m_toneB0 = (float)(1.0 / d);
        m_toneB1 = (float)(2.0 / d);
        m_toneB2 = (float)(1.0 / d);
        m_toneA1 = (float)(2.0 * (1.0 - csq) / d);
        m_toneA2 = (float)((1.0 - kButterworthSecondOrderA1 * c + csq) / d);
    }

    void distortion(float* x, const Span& s) {
        if (silent(kDistortion)) return;
        const Ramp amount = rampOver(kDistortion, s);
        const Ramp norm{m_driveNormFrom + m_driveNormStep * (float)s.offset, m_driveNormStep};
        if (!m_distortionRunning) {
            const float shaped = tanhRational(x[0] * driveOf(amount[0])) * norm[0];
            const float settled = shaped / (1.0f + m_toneA1 + m_toneA2);
            m_toneW1 = settled;
            m_toneW2 = settled;
            m_distortionRunning = true;
        }
        const float b0 = m_toneB0, b1 = m_toneB1, b2 = m_toneB2, a1 = m_toneA1, a2 = m_toneA2;
        float w1 = m_toneW1;
        float w2 = m_toneW2;
        for (int i = 0; i < s.len; i++) {
            const float a = amount[i];
            const float dry = x[i];
            const float shaped = tanhRational(dry * driveOf(a)) * norm[i];
            const float w = shaped - (a1 * w1 + a2 * w2);
            const float toned = b0 * w + b1 * w1 + b2 * w2;
            w2 = w1;
            w1 = w;
            x[i] = dry + a * (toned - dry);
        }
        m_toneW1 = w1;
        m_toneW2 = w2;
    }

    void bitcrush(float* x, int len) const {
        const BlockRamp& r = m_amounts[kBitcrush];
        if (r.silent()) return;
        const float bits = kBitsMax - r.to() * (kBitsMax - kBitsMin);
        const float levels = std::pow(2.0f, bits - 1.0f);
        for (int i = 0; i < len; i++) x[i] = std::rint(x[i] * levels) / levels;
    }

    void vinyl(float* x, const Span& s) {
        if (silent(kVinyl)) {
            m_noiseLowIn = m_noiseLowOut = m_noiseHighOut = 0.0f;
            return;
        }
        const Ramp amount = rampOver(kVinyl, s);
        const float lowB = m_vinylLowB, lowA1 = m_vinylLowA1, highB = m_vinylHighB, highA1 = m_vinylHighA1;
        const float scale = noiseScale();
        uint32_t state = m_noiseState;
        float lowIn = m_noiseLowIn;
        float lowOut = m_noiseLowOut;
        float highOut = m_noiseHighOut;
        for (int i = 0; i < s.len; i++) {
            state = state * kNoiseMultiplier + kNoiseIncrement;
            const float noise = (float)(int32_t)state * scale;
            const float low = lowB * noise + lowB * lowIn - lowA1 * lowOut;
            const float high = highB * low - highB * lowOut - highA1 * highOut;
            lowIn = noise;
            lowOut = low;
            highOut = high;
            x[i] = x[i] + amount[i] * (high * kVinylBedLevel);
        }
        m_noiseState = state;
        m_noiseLowIn = lowIn;
        m_noiseLowOut = lowOut;
        m_noiseHighOut = highOut;
    }

    void skipNoise(int samples) {
        uint32_t jumpMul = 1u, jumpAdd = 0u;
        uint32_t stepMul = kNoiseMultiplier, stepAdd = kNoiseIncrement;
        for (uint32_t left = (uint32_t)samples; left; left >>= 1) {
            if (left & 1u) {
                jumpMul = stepMul * jumpMul;
                jumpAdd = stepMul * jumpAdd + stepAdd;
            }
            stepAdd = stepMul * stepAdd + stepAdd;
            stepMul = stepMul * stepMul;
        }
        m_noiseState = jumpMul * m_noiseState + jumpAdd;
    }

    void flutter(float* x, const Span& s, const float* lfo) {
        float* const line = m_flutterLine;
        const uint32_t w = m_flutterWrite;
        m_flutterWrite = w + (uint32_t)s.len;
        for (int i = 0; i < s.len; i++) line[(w + (uint32_t)i) & kFlutterLineMask] = x[i];
        if (silent(kFlutter)) return;
        const Ramp amount = rampOver(kFlutter, s);
        const float samplesPerMs = m_samplesPerMs;
        for (int i = 0; i < s.len; i++) {
            const float a = amount[i];
            int whole = 0;
            const float frac = splitDelay((kFlutterCenterMs + lfo[i] * (a * kFlutterMaxSwingMs)) * samplesPerMs, kFlutterLongestDelay, whole);
            const uint32_t at = w + (uint32_t)i;
            const float wet = line[(at - (uint32_t)whole) & kFlutterLineMask] * (1.0f - frac) +
                              line[(at - 1u - (uint32_t)whole) & kFlutterLineMask] * frac;
            x[i] = x[i] + a * (wet - x[i]);
        }
    }

    bool m_ready = false;
    float m_sampleRate = 48000.0f;
    float m_samplesPerMs = 48.0f;
    float m_controlPole = 0.0f;

    Control m_controls[kControlCount] = {
        {"FLANGEAMT", 0.0f}, {"TREMOLOAMT", 0.0f}, {"PHASERAMT", 0.0f}, {"DISTAMT", 0.0f},
        {"BITCRUSHAMT", 0.0f}, {"VINYLAMT", 0.0f}, {"FLUTTERAMT", 0.0f}, {"GATEAMT", 0.0f},
        {"BANKSPEED", 0.5f},
    };
    BlockRamp m_amounts[kAmountCount];
    GateSpan m_gateSpan;

    float m_bankSpeedSeen = -1.0f;
    float m_bankTurnsPerSample = 0.0f;
    float m_bankTurn = 0.0f;
    float m_flutterTurnsPerSample = 0.0f;
    float m_flutterTurn = 0.0f;

    float m_flangeLine[kFlangeLineMask + 1];
    uint32_t m_flangeWrite = 0;

    float m_phaserIn[kPhaserStages] = {};
    float m_phaserOut[kPhaserStages] = {};
    bool m_phaserRunning = false;

    bool m_distortionRunning = false;
    float m_driveNormFrom = 1.0f;
    float m_driveNormStep = 0.0f;
    float m_toneB0 = 1.0f, m_toneB1 = 0.0f, m_toneB2 = 0.0f, m_toneA1 = 0.0f, m_toneA2 = 0.0f;
    float m_toneW1 = 0.0f, m_toneW2 = 0.0f;

    uint32_t m_noiseState = 0;
    float m_vinylLowB = 0.0f, m_vinylLowA1 = 0.0f, m_vinylHighB = 0.0f, m_vinylHighA1 = 0.0f;
    float m_noiseLowIn = 0.0f, m_noiseLowOut = 0.0f, m_noiseHighOut = 0.0f;

    float m_flutterLine[kFlutterLineMask + 1];
    uint32_t m_flutterWrite = 0;
};

}

#endif

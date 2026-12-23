#ifndef ALOOP_POST_STAGE_H
#define ALOOP_POST_STAGE_H

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fx_kernels.h"

namespace aloop {

class PostStage {
public:
    static constexpr int kInputs = 17;
    static constexpr int kOutputs = 4;
    static constexpr int kTransposeVoices = 6;

    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        m_incrementRate = -1.0f;
        const int block = blockSize > 0 ? blockSize : 64;
        m_controlPole = blockRampPole(sampleRate, block, kControlSmoothingSeconds);
        m_smooGain = 44.1f / m_sampleRate;
        m_smooPole = 1.0f - m_smooGain;
        m_squareSlew = 1.0f - (float)std::exp(-1.0 / ((double)sampleRate * kSquareEdgeSeconds));
    }

    template <class UI>
    void buildUserInterface(UI* ui) {
        ui->addHorizontalSlider("fx/dubgate/amt", &m_gateAmountZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dubgate/pattern", &m_gatePatternZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dublfo/rate", &m_lfoRateZone, 0.3f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dublfo/depth", &m_lfoDepthZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dublfo/shape", &m_lfoShapeZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dublfo/target", &m_lfoTargetZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("fx/dublfo/phase", &m_lfoPhaseZone, 0.0f, 0.0f, 1.0f, 0.001f);
        ui->addHorizontalSlider("MONITORFOLD", &m_monitorFoldZone, 0.0f, 0.0f, 1.0f, 1.0f);
        ui->addHorizontalSlider("GLITCHFOLD", &m_glitchFoldZone, 0.0f, 0.0f, 1.0f, 1.0f);
        ui->addHorizontalSlider("SUSTAINGATE", &m_sustainGateZone, 0.0f, 0.0f, 1.0f, 1.0f);
    }

    void setGatePhases(double start01, double nextStart01) {
        m_gateSpan.start = start01;
        m_gateSpan.nextStart = nextStart01;
    }

    void shapeBesideTheMain(float* removed) { m_beside = removed; }

    void compute(int n, float** ins, float** outs) {
        if (n <= 0) return;
        const float* cueWet = ins[0];
        const float* loopSum = ins[2];
        const float* loopHarmonyWet = ins[3];
        float* filtOut = outs[0];
        float* loopSumOut = outs[1];
        float* recordTap = outs[2];
        float* inputFxOut = outs[3];
        const float loopDirectTarget = loopDirectRawOf(ins);
        const float audienceTarget = m_sustainGateZone;
        float* mainOut = recordTap;
        if (mainOut != cueWet) std::memmove(mainOut, cueWet, sizeof(float) * (size_t)n);
        m_gateAmount.follow(m_gateAmountZone, m_controlPole);
        m_lfoDepth.follow(m_lfoDepthZone, m_controlPole);
        m_lfoTarget.follow(m_lfoTargetZone, m_controlPole);
        m_lfoShape.follow(m_lfoShapeZone, m_controlPole);
        if (m_incrementRate != m_lfoRateZone) {
            m_incrementRate = m_lfoRateZone;
            m_lfoIncrement = lfoIncrement();
        }
        if (m_beside) {
            LfoPlace again = m_lfo;
            shape(m_beside, n, again, m_wobbleBeside);
        } else {
            m_wobbleBeside = {};
        }
        shape(mainOut, n, m_lfo, m_wobble);
        if (loopSumOut != loopSum) std::memmove(loopSumOut, loopSum, sizeof(float) * (size_t)n);
        assembleOutputs(n, mainOut, loopSumOut, loopHarmonyWet, loopDirectTarget, audienceTarget, filtOut, inputFxOut);
    }

    bool lfoRunning() const { return m_lfo.running; }

private:
    static constexpr float kControlSmoothingSeconds = 0.005f;
    static constexpr double kSquareEdgeSeconds = 0.001;
    static constexpr int kChunk = 64;
    static constexpr float kLfoRateMinHz = 0.02f;
    static constexpr float kLfoRateDecades = 3.0f;
    static constexpr float kWobbleMinHz = 300.0f;
    static constexpr float kWobbleMaxHz = 6000.0f;
    static constexpr float kButterworthDamping = 1.41421356f;
    static constexpr float kPi = 3.14159265358979323846f;
    static constexpr float kSettledGate = 1.0e-7f;

    struct WobbleCoefficients {
        float a1 = 1.0f;
        float a2 = 0.0f;
        float a3 = 0.0f;
    };

    struct LfoPlace {
        float turn = 0.0f;
        float square = 0.0f;
        float lastUnipolar = 0.5f;
        bool running = false;
        bool wobbling = false;
    };

    struct WobbleMemory {
        float ic1 = 0.0f;
        float ic2 = 0.0f;
    };

    static float signOf(float x) { return (float)((x > 0.0f) - (x < 0.0f)); }
    static float tanBelowQuarterTurn(float w) {
        const float w2 = w * w;
        return w * (1.0f + w2 * (1.0f / 3.0f + w2 * (2.0f / 15.0f + w2 * (17.0f / 315.0f + w2 * (62.0f / 2835.0f + w2 * (1382.0f / 155925.0f + w2 * (21844.0f / 6081075.0f)))))));
    }

    WobbleCoefficients wobbleAt(float unipolar) const {
        const float hz = kWobbleMinHz + unipolar * (kWobbleMaxHz - kWobbleMinHz);
        const float g = tanBelowQuarterTurn(kPi * hz / m_sampleRate);
        WobbleCoefficients c;
        c.a1 = 1.0f / (1.0f + g * (g + kButterworthDamping));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        return c;
    }

    float lfoIncrement() const {
        return kLfoRateMinHz / m_sampleRate * std::pow(10.0f, kLfoRateDecades * m_lfoRateZone);
    }

    float unipolarAtCurrentTurn(const LfoPlace& lfo, float shape) const {
        const float sine = sineOfTurns(fractionalPart(lfo.turn + m_lfoPhaseZone));
        return (sine * (1.0f - shape) + lfo.square * shape + 1.0f) * 0.5f;
    }

    void shape(float* x, int n, LfoPlace& lfo, WobbleMemory& memory) const {
        if (!m_gateAmount.silent()) applyBeatGate(GateSweep::patternOf(m_gatePatternZone), m_gateSpan, m_gateAmount, x, n);
        runLfo(x, n, lfo, memory);
    }

    void runLfo(float* x, int n, LfoPlace& lfo, WobbleMemory& memory) const {
        const float increment = m_lfoIncrement;
        const float phaseOffset = m_lfoPhaseZone;
        if (m_lfoDepth.silent()) {
            lfo.turn = advancedTurn(lfo.turn, increment, n);
            lfo.square = signOf(sineOfTurns(fractionalPart(lfo.turn + phaseOffset)));
            lfo.running = false;
            lfo.wobbling = false;
            return;
        }
        if (!lfo.running) {
            lfo.square = signOf(sineOfTurns(fractionalPart(lfo.turn + phaseOffset)));
            lfo.lastUnipolar = unipolarAtCurrentTurn(lfo, m_lfoShape.from());
            lfo.running = true;
        }
        const bool wobble = !m_lfoTarget.silent();
        if (wobble && !lfo.wobbling) memory = { 0.0f, x[0] };
        lfo.wobbling = wobble;
        const float depthFrom = m_lfoDepth.from();
        const float depthStep = m_lfoDepth.stepPer(n);
        const float targetFrom = m_lfoTarget.from();
        const float targetStep = m_lfoTarget.stepPer(n);
        const float shapeFrom = m_lfoShape.from();
        const float shapeStep = m_lfoShape.stepPer(n);
        const float slew = m_squareSlew;
        float turn = lfo.turn;
        float square = lfo.square;
        float lastUnipolar = lfo.lastUnipolar;
        float ic1 = memory.ic1;
        float ic2 = memory.ic2;
        float unipolar[kChunk];
        for (int done = 0; done < n; done += kChunk) {
            const int len = std::min(kChunk, n - done);
            for (int i = 0; i < len; i++) {
                const float shape = shapeFrom + shapeStep * (float)(done + i);
                turn = fractionalPart(turn + increment);
                const float sine = sineOfTurns(fractionalPart(turn + phaseOffset));
                square += (signOf(sine) - square) * slew;
                unipolar[i] = (sine * (1.0f - shape) + square * shape + 1.0f) * 0.5f;
            }
            float* chunk = x + done;
            if (wobble) {
                const WobbleCoefficients from = wobbleAt(lastUnipolar);
                const WobbleCoefficients to = wobbleAt(unipolar[len - 1]);
                const float perSample = 1.0f / (float)len;
                const float a1Step = (to.a1 - from.a1) * perSample;
                const float a2Step = (to.a2 - from.a2) * perSample;
                const float a3Step = (to.a3 - from.a3) * perSample;
                for (int i = 0; i < len; i++) {
                    const float a1 = from.a1 + a1Step * (float)(i + 1);
                    const float a2 = from.a2 + a2Step * (float)(i + 1);
                    const float a3 = from.a3 + a3Step * (float)(i + 1);
                    const float in = chunk[i];
                    const float v3 = in - ic2;
                    const float v1 = a1 * ic1 + a2 * v3;
                    const float v2 = ic2 + a2 * ic1 + a3 * v3;
                    ic1 = 2.0f * v1 - ic1;
                    ic2 = 2.0f * v2 - ic2;
                    const float depth = depthFrom + depthStep * (float)(done + i);
                    const float target = targetFrom + targetStep * (float)(done + i);
                    const float targeted = in * unipolar[i] * (1.0f - target) + v2 * target;
                    chunk[i] = in + depth * (targeted - in);
                }
            } else {
                for (int i = 0; i < len; i++) {
                    const float in = chunk[i];
                    const float depth = depthFrom + depthStep * (float)(done + i);
                    chunk[i] = in + depth * (in * unipolar[i] - in);
                }
            }
            lastUnipolar = unipolar[len - 1];
        }
        lfo.turn = turn;
        lfo.square = square;
        lfo.lastUnipolar = lastUnipolar;
        memory = { ic1, ic2 };
    }

    float loopDirectRawOf(float** ins) const {
        const float freeXpose = ins[4][0];
        float gates = 0.0f;
        for (int v = 0; v < kTransposeVoices; v++) gates += ins[6 + 2 * v][0];
        const float anyVoiceGated = std::min(1.0f, gates);
        return 1.0f - std::max(std::max(m_monitorFoldZone, m_glitchFoldZone), anyVoiceGated * freeXpose);
    }

    static float snapped(float gain) {
        return gain > 0.999f ? 1.0f : (gain < 0.001f ? 0.0f : gain);
    }

    float smooAudioRateStep(float state, float target) const {
        const float next = (1.0f - m_smooPole) * target + m_smooPole * state;
        return std::fabs(next - target) <= kSettledGate ? target : next;
    }

    float smooControlRateStep(float state, float target, float scaledTarget) const {
        const float next = scaledTarget + m_smooPole * state;
        return std::fabs(next - target) <= kSettledGate ? target : next;
    }

    void assembleOutputs(int n, float* mainOutBecomesRecordTap, const float* loopSum, const float* loopHarmonyWet, float loopDirectTarget,
                         float audienceTarget, float* filtOut, float* inputFxOut) {
        if (m_loopDirect == loopDirectTarget && m_audience == audienceTarget) {
            const float loopDirect = m_loopDirect;
            const float audience = snapped(m_audience);
            for (int i = 0; i < n; i++) {
                const float main = mainOutBecomesRecordTap[i];
                const float harmony = loopHarmonyWet[i];
                filtOut[i] = main + loopSum[i] * loopDirect + harmony;
                inputFxOut[i] = main * audience + harmony;
                mainOutBecomesRecordTap[i] = main + harmony;
            }
            return;
        }
        float loopDirect = m_loopDirect;
        float audience = m_audience;
        const float scaledAudienceTarget = m_smooGain * audienceTarget;
        for (int i = 0; i < n; i++) {
            loopDirect = smooAudioRateStep(loopDirect, loopDirectTarget);
            audience = smooControlRateStep(audience, audienceTarget, scaledAudienceTarget);
            const float main = mainOutBecomesRecordTap[i];
            const float harmony = loopHarmonyWet[i];
            filtOut[i] = main + loopSum[i] * loopDirect + harmony;
            inputFxOut[i] = main * snapped(audience) + harmony;
            mainOutBecomesRecordTap[i] = main + harmony;
        }
        m_loopDirect = loopDirect;
        m_audience = audience;
    }

    float m_sampleRate = 48000.0f;
    float m_controlPole = 0.0f;
    float m_smooGain = 44.1f / 48000.0f;
    float m_smooPole = 1.0f - 44.1f / 48000.0f;
    float m_squareSlew = 1.0f;

    float m_gateAmountZone = 0.0f;
    float m_gatePatternZone = 0.0f;
    float m_lfoRateZone = 0.3f;
    float m_lfoDepthZone = 0.0f;
    float m_lfoShapeZone = 0.0f;
    float m_lfoTargetZone = 0.0f;
    float m_lfoPhaseZone = 0.0f;
    float m_monitorFoldZone = 0.0f;
    float m_glitchFoldZone = 0.0f;
    float m_sustainGateZone = 0.0f;

    GateSpan m_gateSpan;
    BlockRamp m_gateAmount;
    BlockRamp m_lfoDepth;
    BlockRamp m_lfoTarget;
    BlockRamp m_lfoShape;
    LfoPlace m_lfo;
    float m_incrementRate = -1.0f;
    float m_lfoIncrement = 0.0f;
    WobbleMemory m_wobble, m_wobbleBeside;
    float* m_beside = nullptr;
    float m_loopDirect = 0.0f;
    float m_audience = 0.0f;
};

}

#endif

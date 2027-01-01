#ifndef ALOOP_BUILD_STATION_H
#define ALOOP_BUILD_STATION_H

#include <memory>

#include "build_ride.h"
#include "jump_smoother.h"
#include "station_kernels.h"

namespace aloop {

enum BuildControl : int {
    kBuildReverb = 0, kBuildRoll, kBuildTime, kBuildGate, kBuildPump,
    kBuildTail, kBuildRise, kBuildGateRate, kBuildNoise, kBuildTone, kBuildDrive, kBuildGateShape, kBuildPumpShape, kBuildRide, kBuildControls
};

constexpr float kBuildSliceBeats[] = { 0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.5f, 1.0f, 2.0f };
constexpr int kBuildSlices = 7;
constexpr float kBuildRollBeats[] = { 0.5f, 1.0f, 2.0f, 3.0f, 4.0f };
constexpr int kBuildRolls = 5;
constexpr float kBuildGateRates[] = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
constexpr int kBuildGateRateCount = 5;
constexpr float kBuildRollOffBelow = 0.03f;

constexpr StationControl kBuildControlTable[kBuildControls] = {
    { "build/reverb", 0.0f }, { "build/roll", 0.0f }, { "build/time", 2.5f / 7.0f },
    { "build/gate", 0.0f }, { "build/pump", 0.0f },
    { "build/tail", 0.4f }, { "build/rise", 0.0f }, { "build/gaterate", 0.5f }, { "build/noise", 0.0f },
    { "build/tone", 0.5f }, { "build/drive", 0.0f }, { "build/gateshape", 0.5f }, { "build/pumpshape", 0.5f },
    { "build/ride", 0.0f },
};

inline int buildChoice(float v, int count) { return std::min(count - 1, std::max(0, (int)(v * (float)count))); }

class BeatRoll {
public:
    static constexpr int kMostSamples = 1 << 17;

    BeatRoll() : m_taken(new float[kMostSamples]()) {}

    void init(int sampleRate, int blockSize) { m_loudnessPole = blockRampPole(sampleRate, blockSize, 0.25f); }

    bool sounding() const { return m_repeating || m_seam.fading() || m_level != 1.0f; }
    bool idle() const { return !m_armed && !sounding(); }

    void process(float roll, float sliceBeats, float riseSemis, double bar01, double barStep01, float* x, int n) {
        const bool wanted = roll >= kBuildRollOffBelow && barStep01 > 0.0;
        const double region = !wanted ? 0.0
            : std::min(4.0, std::max(2.0 * (double)sliceBeats,
                (double)kBuildRollBeats[buildChoice((roll - kBuildRollOffBelow) / (1.0f - kBuildRollOffBelow), kBuildRolls)]));
        const double beatStep = barStep01 * 4.0;
        double beat = bar01 * 4.0;
        const float levelStep = (m_levelTarget - m_level) / (float)n;
        float livePower = 0.0f, rolledPower = 0.0f;
        for (int i = 0; i < n; i++, beat += beatStep) {
            if (beat >= 4.0) beat -= 4.0;
            const double into = beat - (4.0 - region);
            if (!wanted || into < 0.0) {
                if (m_armed) release();
            } else {
                const double slices = into / (double)sliceBeats;
                const int slice = (int)slices;
                if (!m_armed) {
                    m_armed = true;
                    m_capturing = false;
                    m_slice = slice;
                    m_sliceBeats = sliceBeats;
                    if (slices - (double)slice < beatStep / (double)sliceBeats) startCapture();
                } else if (slice != m_slice || sliceBeats != m_sliceBeats) {
                    const bool barTurned = slice < m_slice && sliceBeats == m_sliceBeats;
                    m_slice = slice;
                    m_sliceBeats = sliceBeats;
                    if (!m_capturing || barTurned) {
                        startCapture();
                    } else {
                        const double inSlice = (slices - (double)slice) * (double)sliceBeats / beatStep;
                        const float climbed = riseSemis * (float)(into / region);
                        startRepeat(inSlice, (double)sliceBeats / beatStep, std::exp2(climbed / 12.0f));
                    }
                }
            }
            const float live = x[i];
            const float rolled = next(live);
            livePower += live * live;
            rolledPower += rolled * rolled;
            x[i] = rolled * (m_level + levelStep * (float)(i + 1));
        }
        m_level = m_levelTarget;
        followLoudness(livePower / (float)n, rolledPower / (float)n);
    }

private:
    struct Head {
        double at = 0.0;
        double speed = 1.0;
        double length = 0.0;
        bool live = true;
    };

    void followLoudness(float livePower, float rolledPower) {
        if (!wasFollowing()) m_livePower = m_rolledPower = livePower;
        m_livePower += (livePower - m_livePower) * (1.0f - m_loudnessPole);
        m_rolledPower += (rolledPower - m_rolledPower) * (1.0f - m_loudnessPole);
        const float wanted = m_repeating ? std::min(1.0f, std::sqrt((m_livePower + 1.0e-9f) / (m_rolledPower + 1.0e-9f))) : 1.0f;
        m_levelTarget = m_level + (wanted - m_level) * (m_repeating ? kLevelMovePerSpan : kLevelReturnPerSpan);
        if (std::fabs(m_levelTarget - 1.0f) < 1.0e-4f && !m_repeating) m_levelTarget = m_level = 1.0f;
    }
    bool wasFollowing() const { return m_livePower > 0.0f; }

    void startCapture() {
        jumpTo(Head{});
        m_repeating = false;
        m_capturing = true;
        m_takenCount = 0;
    }

    void startRepeat(double inSlice, double sliceSamples, float speed) {
        if (sliceSamples + JumpSmoother::kFade > (double)m_takenCount + 1.0 && inSlice * (double)speed >= (double)m_takenCount) return;
        Head h;
        h.live = false;
        h.speed = (double)speed;
        h.length = sliceSamples;
        h.at = std::fmod(inSlice * (double)speed, sliceSamples);
        jumpTo(h);
        m_repeating = true;
    }

    void release() {
        m_armed = false;
        m_capturing = false;
        if (m_repeating) jumpTo(Head{});
        m_repeating = false;
    }

    void jumpTo(const Head& h) {
        if (m_now.live && h.live) return;
        m_now = h;
        m_seam.jump();
    }

    float read(Head& h, float live) {
        if (h.live) return live;
        const int whole = (int)h.at;
        const int last = std::max(0, m_takenCount - 1);
        const float a = m_taken[(size_t)std::min(whole, last)];
        const float b = m_taken[(size_t)std::min(whole + 1, last)];
        const float value = a + (float)(h.at - (double)whole) * (b - a);
        h.at += h.speed;
        return value;
    }

    float next(float live) {
        if (m_capturing && m_takenCount < kMostSamples) m_taken[(size_t)m_takenCount++] = live;
        if (!m_repeating && m_seam.resting()) return m_seam.pass(live);
        if (!m_now.live && m_now.at >= m_now.length) {
            Head again = m_now;
            again.at = std::fmod(again.at, again.length);
            jumpTo(again);
        }
        return m_seam.next(read(m_now, live));
    }

    std::unique_ptr<float[]> m_taken;
    int m_takenCount = 0;
    int m_slice = -1;
    float m_sliceBeats = 0.0f;
    bool m_armed = false;
    bool m_capturing = false;
    bool m_repeating = false;
    Head m_now;
    JumpSmoother m_seam;
    float m_loudnessPole = 0.0f;
    float m_livePower = 0.0f;
    float m_rolledPower = 0.0f;
    float m_level = 1.0f;
    float m_levelTarget = 1.0f;
    static constexpr float kLevelMovePerSpan = 0.08f;
    static constexpr float kLevelReturnPerSpan = 0.3f;
};

class SteadyDrive {
public:
    void init(int sampleRate, int blockSize) {
        m_pole = blockRampPole(sampleRate, blockSize, 0.005f);
        m_loudnessPole = blockRampPole(sampleRate, blockSize, 0.15f);
        m_shelfPole = 1.0f - std::exp(-6.2831853f * 900.0f / (float)sampleRate);
        m_amount.follow(0.0f, 0.0f);
        m_tone.follow(0.0f, 0.0f);
    }

    bool silent() const { return m_amount.silent(); }

    void process(float drive, float tone, float* x, int n) {
        m_amount.follow(clamp01(drive), m_pole);
        m_tone.follow((clamp01(tone) - 0.5f) * 1.1f, m_pole);
        if (m_amount.silent()) {
            m_beforePower = m_afterPower = 0.0f;
            m_makeup = 1.0f;
            return;
        }
        const float gainFrom = gainAt(m_amount.from()), gainStep = (gainAt(m_amount.to()) - gainFrom) / (float)n;
        const float mixFrom = clamp01(m_amount.from() * 8.0f), mixStep = (clamp01(m_amount.to() * 8.0f) - mixFrom) / (float)n;
        const float toneFrom = m_tone.from(), toneStep = m_tone.stepPer(n);
        float before = 0.0f, after = 0.0f;
        float shaped[kStationSpan];
        for (int i = 0; i < n; i++) {
            const float dry = x[i];
            const float hot = dry * (gainFrom + gainStep * (float)i);
            const float bent = averagedCurve(hot);
            m_low += m_shelfPole * (bent - m_low);
            const float tilt = toneFrom + toneStep * (float)i;
            const float wet = bent + tilt * (bent - 2.0f * m_low);
            before += dry * dry;
            after += wet * wet;
            shaped[i] = wet;
        }
        const float per = 1.0f / (float)n;
        if (m_beforePower == 0.0f && m_afterPower == 0.0f) {
            m_beforePower = before * per;
            m_afterPower = after * per;
            m_makeup = makeupNow();
        } else {
            m_beforePower += (before * per - m_beforePower) * (1.0f - m_loudnessPole);
            m_afterPower += (after * per - m_afterPower) * (1.0f - m_loudnessPole);
        }
        const float makeup = makeupNow();
        const float makeupStep = (makeup - m_makeup) * per;
        for (int i = 0; i < n; i++) {
            const float wet = shaped[i] * (m_makeup + makeupStep * (float)i);
            x[i] += (mixFrom + mixStep * (float)i) * (wet - x[i]);
        }
        m_makeup = makeup;
        if (std::fabs(m_low) < 1.0e-15f) m_low = 0.0f;
    }

private:
    static float gainAt(float amount) { return 1.0f + 23.0f * amount * amount; }

    float makeupNow() const { return std::min(1.5f, std::sqrt((m_beforePower + 1.0e-9f) / (m_afterPower + 1.0e-9f))); }

    static float curveIntegral(float x) {
        const float a = std::fabs(x);
        if (a >= 1.5f) return a - 0.5625f;
        const float sq = x * x;
        return sq * (0.5f - sq * (1.0f / 27.0f));
    }
    static float curve(float x) {
        if (x >= 1.5f) return 1.0f;
        if (x <= -1.5f) return -1.0f;
        return x * (1.0f - x * x * (4.0f / 27.0f));
    }
    float averagedCurve(float x) {
        const float integral = curveIntegral(x);
        const float moved = x - m_previous;
        const float y = std::fabs(moved) > 1.0e-2f ? (integral - m_previousIntegral) / moved : curve(0.5f * (x + m_previous));
        m_previous = x;
        m_previousIntegral = integral;
        return y;
    }

    float m_pole = 0.0f;
    float m_loudnessPole = 0.0f;
    float m_shelfPole = 0.1f;
    BlockRamp m_amount;
    BlockRamp m_tone;
    float m_beforePower = 0.0f;
    float m_afterPower = 0.0f;
    float m_makeup = 1.0f;
    float m_low = 0.0f;
    float m_previous = 0.0f;
    float m_previousIntegral = 0.0f;
};

class WashReverb {
public:
    static constexpr int kLines = 8;
    static constexpr int kLineSpan = 8192;

    WashReverb() : m_ring(new float[(size_t)kLines * kLineSpan]()), m_diffuse(new float[(size_t)kDiffusers * kDiffuserSpan]()) {}

    void init(int sampleRate) {
        m_scale = (float)sampleRate / 48000.0f;
        for (int l = 0; l < kLines; l++) m_length[l] = std::min(kLineSpan - 1, (int)((float)kLengths[l] * m_scale));
        for (int d = 0; d < kDiffusers; d++) m_diffuseLength[d] = std::min(kDiffuserSpan - 1, std::max(kStationSpan, (int)((float)kDiffuserLengths[d] * m_scale)));
        m_lowCut = 1.0f - std::exp(-6.2831853f * 220.0f / (float)sampleRate);
        m_damp = 1.0f - std::exp(-6.2831853f * 6500.0f / (float)sampleRate);
        m_sampleRate = (float)sampleRate;
    }

    bool ringing() const { return m_ringing; }

    void process(const float* send, float tailSeconds, float* wetAdded, int n) {
        float in[kStationSpan];
        float energy = 0.0f;
        for (int i = 0; i < n; i++) {
            m_low += m_lowCut * (send[i] - m_low);
            in[i] = send[i] - m_low;
            energy = std::max(energy, std::fabs(in[i]));
        }
        for (int d = 0; d < kDiffusers; d++) diffuse(d, in, n);
        if (tailSeconds != m_tailSeconds) {
            m_tailSeconds = tailSeconds;
            for (int l = 0; l < kLines; l++) m_decay[l] = std::pow(10.0f, -3.0f * (float)m_length[l] / (tailSeconds * m_sampleRate));
        }
        float tap[kLines][kStationSpan];
        float sum[kStationSpan] = {};
        for (int l = 0; l < kLines; l++) {
            const float* ring = m_ring.get() + (size_t)l * kLineSpan;
            const int from = (m_write - m_length[l]) & (kLineSpan - 1);
            for (int i = 0; i < n; i++) tap[l][i] = ring[(from + i) & (kLineSpan - 1)];
            float state = m_dampState[l];
            const float decay = m_decay[l];
            for (int i = 0; i < n; i++) {
                state += m_damp * (tap[l][i] - state);
                tap[l][i] = state * decay;
            }
            m_dampState[l] = std::fabs(state) < 1.0e-15f ? 0.0f : state;
            for (int i = 0; i < n; i++) sum[i] += tap[l][i];
        }
        for (int l = 0; l < kLines; l++) {
            float* ring = m_ring.get() + (size_t)l * kLineSpan;
            const float sign = (l & 1) ? -1.0f : 1.0f;
            for (int i = 0; i < n; i++) ring[(m_write + i) & (kLineSpan - 1)] = tap[l][i] - sum[i] * (2.0f / (float)kLines) + sign * in[i];
        }
        m_write = (m_write + n) & (kLineSpan - 1);
        for (int i = 0; i < n; i++) {
            const float out = kReturn * (tap[0][i] - tap[1][i] + tap[2][i] - tap[3][i] + tap[4][i] - tap[5][i] + tap[6][i] - tap[7][i]);
            energy = std::max(energy, std::fabs(out));
            wetAdded[i] += out;
        }
        m_quietBlocks = energy < kSilence ? m_quietBlocks + 1 : 0;
        m_ringing = m_quietBlocks * n < 2 * kLineSpan;
    }

private:
    static constexpr int kDiffusers = 3;
    static constexpr int kDiffuserSpan = 1024;
    static constexpr int kLengths[kLines] = { 1433, 1601, 1867, 2053, 2251, 2399, 2617, 2797 };
    static constexpr int kDiffuserLengths[kDiffusers] = { 113, 337, 557 };
    static constexpr float kReturn = 0.22f;
    static constexpr float kSilence = 1.0e-5f;

    void diffuse(int d, float* x, int n) {
        float* ring = m_diffuse.get() + (size_t)d * kDiffuserSpan;
        const int length = m_diffuseLength[d];
        for (int i = 0; i < n; i++) {
            const int w = (m_write + i) & (kDiffuserSpan - 1);
            const float held = ring[(w - length) & (kDiffuserSpan - 1)];
            const float fed = x[i] + 0.6f * held;
            ring[w] = fed;
            x[i] = held - 0.6f * fed;
        }
    }

    std::unique_ptr<float[]> m_ring;
    std::unique_ptr<float[]> m_diffuse;
    int m_length[kLines] = {};
    int m_diffuseLength[kDiffusers] = {};
    float m_decay[kLines] = {};
    float m_dampState[kLines] = {};
    float m_scale = 1.0f;
    float m_sampleRate = 48000.0f;
    float m_lowCut = 0.03f;
    float m_damp = 0.5f;
    float m_low = 0.0f;
    float m_tailSeconds = -1.0f;
    int m_write = 0;
    int m_quietBlocks = 0;
    bool m_ringing = false;
};

class BuildStation {
public:
    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_pole = blockRampPole(sampleRate, block, 0.005f);
        m_drive.init(sampleRate, block);
        for (BlockRamp* ramp : { &m_noise, &m_gate, &m_pump, &m_send }) ramp->follow(0.0f, 0.0f);
        m_roll.init(sampleRate, block);
        m_reverb.init(sampleRate);
        m_ride.init(sampleRate);
    }

    float rideBarsLeft() const { return m_ride.barsLeftNow(); }

    float* controlCell(const char* name) { return m_cells.cell(name); }

    void setGatePhases(double start01, double nextStart01) {
        m_span.start = start01;
        m_span.nextStart = nextStart01;
    }

    [[gnu::always_inline]] bool atRest() const {
        return m_cells.allZero(kBuildReverb, kBuildDrive, kBuildGate, kBuildPump, kBuildNoise)
            && m_cells[kBuildRoll] < kBuildRollOffBelow;
    }

    bool active() const { return !atRest() || !m_settled || m_ride.wants(m_cells[kBuildRide]); }

    void process(float* x, int n) {
        if (active()) render(x, n);
    }

private:
    [[gnu::noinline]] void render(float* x, int n) {
        const double advance = m_span.advance();
        for (int done = 0; done < n; done += kStationSpan) {
            const int span = std::min(kStationSpan, n - done);
            const double share = (double)done / (double)n;
            processSpan(x + done, span, m_span.start + advance * share, advance / (double)n);
        }
    }

    void processSpan(float* x, int n, double bar01, double barStep01) {
        bar01 -= std::floor(bar01);
        const float sliceBeats = kBuildSliceBeats[buildChoice(m_cells[kBuildTime], kBuildSlices)];
        m_ride.follow(m_cells[kBuildRide], bar01, barStep01, n);
        const RideShape ride = m_ride.shape();
        const float roll = m_cells[kBuildRoll];
        if (roll >= kBuildRollOffBelow || ride.roll > 0.0f || !m_roll.idle())
            m_roll.process(std::max(roll, ride.roll), ride.roll > 0.0f ? ride.sliceBeats : sliceBeats, 12.0f * std::max(m_cells[kBuildRise], ride.rise), bar01, barStep01, x, n);
        m_drive.process(m_cells[kBuildDrive], m_cells[kBuildTone], x, n);
        m_ride.highPass(x, n);
        m_ride.dry(barStep01, x, n);
        addNoise(std::max(m_cells[kBuildNoise], ride.noise), x, n);
        gate(sliceBeats, bar01 * 4.0, barStep01 * 4.0, x, n);
        pump(bar01 * 4.0, barStep01 * 4.0, x, n);
        wash(x, n);
        m_settled = atRest() && m_roll.idle() && m_drive.silent() && m_noise.silent() && m_gate.silent()
                 && m_pump.silent() && m_send.silent() && !m_reverb.ringing() && m_ride.settled();
    }

    void addNoise(float amount, float* x, int n) {
        m_noise.follow(amount, m_pole);
        if (m_noise.silent()) return;
        const float from = m_noise.from(), step = m_noise.stepPer(n);
        const float bright = 1.0f - std::exp(-6.2831853f * kDarkestNoiseHz * std::pow(kBrightestNoiseHz / kDarkestNoiseHz, m_noise.to()) / m_sampleRate);
        const float body = 1.0f - std::exp(-6.2831853f * kNoiseBodyHz / m_sampleRate);
        const float evenLevel = kNoiseLevel * std::sqrt((2.0f - bright) / bright);
        for (int i = 0; i < n; i++) {
            const float level = from + step * (float)i;
            m_noiseBright += bright * (m_random.bipolar() - m_noiseBright);
            m_noiseBody += body * (m_noiseBright - m_noiseBody);
            x[i] += evenLevel * level * level * (m_noiseBright - m_noiseBody);
        }
    }

    static float eased(float v) { const float c = clamp01(v); return c * c * (3.0f - 2.0f * c); }

    static float slewed(float now, float target, float most) { return now + std::min(most, std::max(-most, target - now)); }

    void gate(float sliceBeats, double beat, double beatStep, float* x, int n) {
        m_gate.follow(m_cells[kBuildGate], m_pole);
        if (m_gate.silent()) {
            m_gateOpen = 1.0f;
            return;
        }
        const float rate = kBuildGateRates[buildChoice(m_cells[kBuildGateRate], kBuildGateRateCount)];
        const double cyclesPerBeat = (double)std::min(16.0f, std::max(0.5f, rate / sliceBeats));
        const double step = beatStep * cyclesPerBeat;
        if (step <= 0.0) return;
        const float shape = clamp01(m_cells[kBuildGateShape]);
        const float duty = 0.62f - 0.34f * shape;
        const float quickest = std::min(0.12f, (float)(step * (double)m_sampleRate * kGateEdgeSeconds));
        const float edge = quickest + (0.28f - quickest) * (1.0f - shape) * (1.0f - shape);
        const float perEdge = 1.0f / std::min(edge, 0.5f * duty);
        double cycle = beat * cyclesPerBeat + (double)quickest;
        cycle -= std::floor(cycle);
        const float from = m_gate.from(), amountStep = m_gate.stepPer(n);
        for (int i = 0; i < n; i++) {
            const float c = (float)cycle;
            m_gateOpen = slewed(m_gateOpen, eased(c * perEdge) * eased((duty - c) * perEdge), kGateMostPerSample);
            x[i] *= 1.0f - (from + amountStep * (float)i) * (1.0f - m_gateOpen);
            cycle += step;
            if (cycle >= 1.0) cycle -= 1.0;
        }
    }

    void pump(double beat, double beatStep, float* x, int n) {
        m_pump.follow(m_cells[kBuildPump], m_pole);
        if (m_pump.silent()) {
            m_pumpDown = 0.0f;
            return;
        }
        const float back = 0.45f + 0.5f * clamp01(m_cells[kBuildPumpShape]);
        const float perRise = 1.0f / (back - kPumpBottom);
        const float from = m_pump.from(), amountStep = m_pump.stepPer(n);
        double at = beat - std::floor(beat);
        for (int i = 0; i < n; i++) {
            const float p = (float)at;
            const float down = eased((p - kPumpKickPasses) * (1.0f / (kPumpBottom - kPumpKickPasses)));
            const float up = eased((p - kPumpBottom) * perRise);
            m_pumpDown = slewed(m_pumpDown, down - up, kPumpMostPerSample);
            x[i] *= 1.0f - kPumpDepth * (from + amountStep * (float)i) * m_pumpDown;
            at += beatStep;
            if (at >= 1.0) at -= 1.0;
        }
    }

    void wash(float* x, int n) {
        m_send.follow(std::max(m_cells[kBuildReverb], m_ride.reverb()), m_pole);
        if (m_send.silent() && !m_reverb.ringing()) return;
        float send[kStationSpan];
        const float from = m_send.from(), step = m_send.stepPer(n);
        for (int i = 0; i < n; i++) {
            const float amount = from + step * (float)i;
            const float beyondHalf = std::max(0.0f, 2.0f * amount - 1.0f);
            send[i] = x[i] * amount;
            x[i] *= 1.0f - kDryGivenToWash * beyondHalf * beyondHalf;
        }
        const float tail = m_ride.tailIsShort() && m_cells[kBuildReverb] <= 0.0f ? kTailOverTheDrop : clamp01(m_cells[kBuildTail]);
        m_reverb.process(send, kShortestTailSeconds * std::pow(kLongestTailSeconds / kShortestTailSeconds, tail), x, n);
    }

    static constexpr float kNoiseLevel = 0.2f;
    static constexpr float kDarkestNoiseHz = 500.0f;
    static constexpr float kBrightestNoiseHz = 12000.0f;
    static constexpr float kNoiseBodyHz = 180.0f;
    static constexpr float kGateMostPerSample = 0.013f;
    static constexpr float kPumpMostPerSample = 0.002f;
    static constexpr double kGateEdgeSeconds = 0.0025;
    static constexpr float kPumpKickPasses = 0.1f;
    static constexpr float kPumpBottom = 0.24f;
    static constexpr float kPumpDepth = 0.94f;
    static constexpr float kDryGivenToWash = 0.75f;
    static constexpr float kTailOverTheDrop = 0.25f;
    static constexpr float kShortestTailSeconds = 0.6f;
    static constexpr float kLongestTailSeconds = 14.0f;

    StationCells<kBuildControls> m_cells{ kBuildControlTable };
    GateSpan m_span;
    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    BeatRoll m_roll;
    SteadyDrive m_drive;
    WashReverb m_reverb;
    BuildRide m_ride;
    StationNoise m_random;
    BlockRamp m_noise;
    BlockRamp m_gate;
    BlockRamp m_pump;
    BlockRamp m_send;
    float m_noiseBright = 0.0f;
    float m_noiseBody = 0.0f;
    float m_gateOpen = 1.0f;
    float m_pumpDown = 0.0f;
    bool m_settled = true;
};

}

#endif

#ifndef ALOOP_SWIRL_H
#define ALOOP_SWIRL_H

#include "station_kernels.h"

namespace aloop {

constexpr float kSwirlBars[] = { 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f, 0.0625f };
constexpr int kSwirlRates = 8;
constexpr float kSwirlRateBase = 2.5f / (float)kSwirlRates;

class Swirl {
public:
    static constexpr float kNone = 0.5f;

    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        m_pole = blockRampPole(sampleRate, std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan), 0.008f);
        m_amount.follow(0.0f, m_pole);
    }

    static bool none(float dial) { return std::fabs(dial - kNone) <= 0.015f; }
    bool active(float dial) const { return !none(dial) || !m_amount.silent(); }

    void process(float dial, float rate, double samplesPerBeat, float* x, int n) {
        if (!active(dial)) {
            m_running = false;
            return;
        }
        turn(dial, rate, samplesPerBeat, x, n);
    }

private:
    static constexpr int kStages = 6;
    static constexpr int kLineSpan = 1024;
    static constexpr int kStep = 16;
    static constexpr int kSpansToFill = 5;

    __attribute__((noinline)) void turn(float dial, float rate, double samplesPerBeat, float* x, int n) {
        for (int done = 0; done < n; done += kStationSpan) processSpan(dial, rate, samplesPerBeat, x + done, std::min(kStationSpan, n - done));
    }

    void processSpan(float dial, float rate, double samplesPerBeat, float* x, int n) {
        const float away = none(dial) ? 0.0f : 2.0f * (clamp01(dial) - kNone);
        const bool flanger = away > 0.0f;
        const bool changing = !m_amount.silent() && away != 0.0f && flanger != m_flanger;
        if (m_amount.silent() && (!m_running || flanger != m_flanger)) start(flanger);
        const bool filling = m_spansToFill > 0;
        if (filling) m_spansToFill--;
        m_amount.follow(changing || filling ? 0.0f : std::fabs(away), m_pole);
        const float bars = kSwirlBars[std::min(kSwirlRates - 1, std::max(0, (int)(rate * (float)kSwirlRates)))];
        const double turnStep = 1.0 / (4.0 * samplesPerBeat * (double)bars);
        const float amountStep = m_amount.stepPer(n);
        const bool settled = amountStep == 0.0f;
        float amount = m_amount.from();
        for (int done = 0; done < n; done += kStep) {
            const int span = std::min(kStep, n - done);
            m_turn += turnStep * (double)span;
            m_turn -= std::floor(m_turn);
            const float from = m_reached;
            m_reached = reachedAt(m_turn);
            if (m_flanger) settled ? flange<true>(x + done, span, from, m_reached, amount, amountStep) : flange<false>(x + done, span, from, m_reached, amount, amountStep);
            else settled ? phase<true>(x + done, span, from, m_reached, amount, amountStep) : phase<false>(x + done, span, from, m_reached, amount, amountStep);
            amount += amountStep * (float)span;
        }
    }

    void start(bool flanger) {
        m_flanger = flanger;
        m_running = true;
        m_spansToFill = kSpansToFill;
        m_last = 0.0f;
        m_reached = reachedAt(m_turn);
        std::fill(m_stage, m_stage + kStages, 0.0f);
        std::fill(m_line, m_line + kLineSpan, 0.0f);
    }

    static float place(double turn) { return 0.5f - 0.5f * std::cos(6.28318530717958647692f * (float)turn); }

    float reachedAt(double turn) const { return m_flanger ? place(turn) : coefficientAt(place(turn)); }

    float coefficientAt(float where) const {
        const float g = std::tan(3.14159265358979323846f * 220.0f * std::pow(14.0f, where) / m_sampleRate);
        return (g - 1.0f) / (g + 1.0f);
    }

    float delayAt(float where) const { return m_sampleRate * 0.001f * (0.4f + 5.0f * where * where); }

    template <bool Settled>
    void phase(float* x, int n, float from, float to, float amount, float amountStep) {
        float c = from;
        const float step = (to - from) / (float)n;
        float stage[kStages];
        std::copy(m_stage, m_stage + kStages, stage);
        float last = m_last;
        for (int i = 0; i < n; i++) {
            c += step;
            if (!Settled) amount += amountStep;
            float y = x[i] + 0.45f * amount * last;
            for (float& s : stage) {
                const float passed = c * y + s;
                s = y - c * passed;
                y = passed;
            }
            last = y;
            x[i] += 0.5f * amount * (y - x[i]);
        }
        std::copy(stage, stage + kStages, m_stage);
        m_last = last;
    }

    template <bool Settled>
    void flange(float* x, int n, float from, float to, float amount, float amountStep) {
        float samples = delayAt(from);
        const float step = (delayAt(to) - samples) / (float)n;
        for (int i = 0; i < n; i++) {
            samples += step;
            if (!Settled) amount += amountStep;
            const float length = std::min((float)(kLineSpan - 3), samples);
            const int whole = (int)length;
            const float part = length - (float)whole;
            const float a = m_line[(m_write - whole) & (kLineSpan - 1)], b = m_line[(m_write - whole - 1) & (kLineSpan - 1)];
            const float late = a + part * (b - a);
            m_line[m_write] = x[i] + 0.55f * amount * late;
            m_write = (m_write + 1) & (kLineSpan - 1);
            x[i] = (x[i] + 0.8f * amount * late) / (1.0f + 0.4f * amount);
        }
    }

    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    BlockRamp m_amount;
    double m_turn = 0.0;
    float m_stage[kStages] = {};
    float m_line[kLineSpan] = {};
    float m_last = 0.0f;
    float m_reached = 0.0f;
    int m_write = 0;
    int m_spansToFill = 0;
    bool m_flanger = false;
    bool m_running = false;
};

}

#endif

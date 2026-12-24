#ifndef ALOOP_DUB_SPACE_H
#define ALOOP_DUB_SPACE_H

#include <algorithm>
#include <cmath>
#include <memory>

#include "mix_punch.h"
#include "station_kernels.h"

namespace aloop {

class WetTone {
public:
    static constexpr float kPlain = 0.5f;

    void init(int sampleRate) { m_sampleRate = (float)sampleRate; }

    void follow(float dial, float pole) {
        m_dial.follow(dial, pole);
        const float away = 2.0f * (m_dial.to() - kPlain);
        const float dark = clamp01(-away), bright = clamp01(away);
        m_from = m_to;
        m_to.darkness = dark == 0.0f ? 0.0f : std::min(1.0f, 10.0f * dark) * std::exp(-kTurn * 20000.0f * std::pow(500.0f / 20000.0f, dark) / m_sampleRate);
        m_to.brightness = 0.95f * bright;
        m_bassPole = 1.0f - std::exp(-kTurn * (150.0f + 750.0f * bright) / m_sampleRate);
    }
    bool plain() const { return m_from.none() && m_to.none(); }

    struct State {
        float low = 0.0f, bass = 0.0f;
    };
    struct Colour {
        float darkness = 0.0f, brightness = 0.0f;
        bool none() const { return darkness == 0.0f && brightness == 0.0f; }
    };

    Colour at(int sample, int n) const {
        const float t = (float)(sample + 1) / (float)n;
        return { m_from.darkness + (m_to.darkness - m_from.darkness) * t, m_from.brightness + (m_to.brightness - m_from.brightness) * t };
    }

    float run(float x, State& s, const Colour& c) const {
        s.low = x + (s.low - x) * c.darkness;
        s.bass += m_bassPole * (s.low - s.bass);
        return s.low - c.brightness * s.bass;
    }

private:
    static constexpr float kTurn = 6.28318530717958647692f;

    float m_sampleRate = 48000.0f;
    BlockRamp m_dial;
    Colour m_from, m_to;
    float m_bassPole = 0.0f;
};

class TapeWear {
public:
    void init(int sampleRate) { m_sampleRate = (float)sampleRate; }

    void follow(float dial, float pole, int n) {
        m_depth.follow(clamp01(dial), pole);
        m_from = m_to;
        m_wow = advancedTurn(m_wow, kWowHz / m_sampleRate, n);
        m_flutter = advancedTurn(m_flutter, kFlutterHz / m_sampleRate, n);
        m_to = m_depth.to() * m_sampleRate * (kWowSeconds * sineOfTurns(m_wow) + kFlutterSeconds * sineOfTurns(m_flutter));
    }
    bool none() const { return m_depth.silent() && m_from == 0.0f && m_to == 0.0f; }
    float from() const { return m_from; }
    float stepPer(int n) const { return (m_to - m_from) / (float)n; }

private:
    static constexpr float kWowHz = 0.6f;
    static constexpr float kFlutterHz = 7.0f;
    static constexpr float kWowSeconds = 0.0015f;
    static constexpr float kFlutterSeconds = 0.00012f;

    float m_sampleRate = 48000.0f;
    BlockRamp m_depth;
    float m_wow = 0.0f, m_flutter = 0.0f, m_from = 0.0f, m_to = 0.0f;
};

class EchoTape {
public:
    static constexpr int kSpan = 1 << 16;
    static constexpr float kLoudestHeld = 8.0f;

    struct Move {
        const BlockRamp& input;
        const BlockRamp& send;
        const BlockRamp& feedback;
        const BlockRamp& runaway;
        const WetTone& tone;
        const TapeWear& wear;
        bool plain() const { return runaway.silent() && tone.plain() && wear.none(); }
    };

    EchoTape() : m_heard(new float[(size_t)kSpan]()), m_sent(new float[(size_t)kSpan]()), m_repeats(new float[(size_t)kSpan]()) {}

    void aimAt(float samples) {
        m_away += m_target - samples;
        m_target = samples;
    }
    void arriveAtOnce() { m_away = 0.0f; }

    void listen(const float* x, int n) {
        for (int i = 0; i < n; i++) {
            const size_t w = (size_t)((m_write + i) & kMask);
            m_heard[w] = held(x[i]);
            m_sent[w] = 0.0f;
            m_repeats[w] = 0.0f;
        }
        m_write = (m_write + n) & kMask;
        m_backTone = m_outTone = {};
        m_low = 0.0f;
        m_rumble = 0.0f;
    }

    float play(const float* x, float* added, int n, const Move& move, float darkness) {
        return move.plain() ? run<false>(x, added, n, move, darkness) : run<true>(x, added, n, move, darkness);
    }

private:
    static constexpr int kMask = kSpan - 1;
    static constexpr float kGlide = 1.0f - 0.0001f;
    static constexpr float kArrived = 1.0e-3f;
    static constexpr float kLoudestRunaway = 0.8f;
    static constexpr float kLoopPeakFalls = 1.0f - 0.0002f;
    static constexpr float kRumblePole = 0.0033f;

    static float held(float v) { return std::max(-kLoudestHeld, std::min(kLoudestHeld, v)); }

    float at(int index, float sendNow) const {
        const size_t k = (size_t)(index & kMask);
        return m_heard[k] * std::max(sendNow, m_sent[k]) + m_repeats[k];
    }

    template <bool Coloured>
    float run(const float* x, float* added, int n, const Move& move, float darkness) {
        const float inputStep = move.input.stepPer(n), sendStep = move.send.stepPer(n), feedbackStep = move.feedback.stepPer(n);
        const float runawayStep = move.runaway.stepPer(n), wearStep = move.wear.stepPer(n);
        float input = move.input.from(), send = move.send.from(), feedback = move.feedback.from(), runaway = move.runaway.from(), wear = move.wear.from();
        const float target = m_target;
        float away = m_away, low = m_low, rumble = m_rumble, loopPeak = m_loopPeak;
        WetTone::State backTone = m_backTone, outTone = m_outTone;
        int write = m_write;
        float loudest = 0.0f;
        for (int i = 0; i < n; i++) {
            input += inputStep;
            send += sendStep;
            feedback += feedbackStep;
            away *= kGlide;
            float length = target + away;
            if (Coloured) {
                wear += wearStep;
                runaway += runawayStep;
                length += std::max(-0.4f * length, std::min(0.4f * length, wear));
                length = std::max(1.0f, std::min((float)(kSpan - 4), length));
            }
            const int whole = (int)length;
            const float part = length - (float)whole;
            const int newest = write - whole;
            const float middle = at(newest - 1, send);
            const float returned = middle + (at(newest - 2, send) - middle) * part;
            low += (1.0f - darkness) * (returned - low);
            float back = feedback * low;
            if (Coloured) {
                back = feedback * move.tone.run(low, backTone, move.tone.at(i, n));
                rumble += kRumblePole * (back - rumble);
                back -= runaway * rumble;
                loopPeak = std::max(std::fabs(back), loopPeak * kLoopPeakFalls);
                back *= 1.0f + runaway * (std::min(1.0f, kLoudestRunaway / std::max(kLoudestRunaway, loopPeak)) - 1.0f);
            }
            back = held(back);
            const size_t w = (size_t)(write & kMask);
            m_heard[w] = held(input * x[i]);
            m_sent[w] = send;
            m_repeats[w] = back;
            const float first = at(newest, send);
            const float echo = first + (middle - first) * part;
            added[i] += Coloured ? move.tone.run(echo, outTone, move.tone.at(i, n)) : echo;
            loudest = std::max(loudest, std::max(std::fabs(back), send * std::fabs(m_heard[w])));
            write = (write + 1) & kMask;
        }
        m_away = std::fabs(away) < kArrived ? 0.0f : away;
        m_low = low;
        m_rumble = rumble;
        m_loopPeak = loopPeak;
        m_backTone = backTone;
        m_outTone = outTone;
        m_write = write;
        return loudest;
    }

    std::unique_ptr<float[]> m_heard, m_sent, m_repeats;
    int m_write = 0;
    float m_target = 1.0f;
    float m_away = 0.0f;
    float m_low = 0.0f;
    float m_loopPeak = 0.0f;
    float m_rumble = 0.0f;
    WetTone::State m_backTone, m_outTone;
};

class CombRoom {
public:
    static constexpr int kLines = 4;
    static constexpr int kLineSpan = 4096;

    struct Tone {
        float decay = 0.0f;
        float damp = 0.0f;
    };

    static Tone toneOf(float amount, float time, float tail) {
        const float decay = std::min(0.998f, 0.70f + time * 0.25f + amount * amount * 0.05f);
        return { tail == kTailAsItIs ? decay : std::min(0.999f, std::pow(decay, std::exp2(6.0f * (kTailAsItIs - tail)))), std::max(0.3f, 0.7f - amount * 0.4f) };
    }
    static constexpr float kTailAsItIs = 0.5f;

    CombRoom() : m_ring(new float[(size_t)kLines * kLineSpan]()) {}

    float play(const float* x, float* added, int n, const BlockRamp& send, const Tone& from, const Tone& to) {
        const float per = 1.0f / (float)n;
        float in[kStationSpan], out[kStationSpan] = {};
        for (int i = 0; i < n; i++) in[i] = x[i] * kIntoLines * (send.from() + send.stepPer(n) * (float)(i + 1));
        const float decayStep = (to.decay - from.decay) * per, dampStep = (to.damp - from.damp) * per;
        float loudest = 0.0f;
        for (int l = 0; l < kLines; l++) {
            float* const ring = m_ring.get() + (size_t)l * kLineSpan;
            const int read = m_write - kLengths[l];
            float state = m_state[l], decay = from.decay, damp = from.damp;
            for (int i = 0; i < n; i++) {
                decay += decayStep;
                damp += dampStep;
                const float fed = std::max(-kLoudestHeld, std::min(kLoudestHeld, in[i] + state * decay));
                const float passed = ring[(read + i) & kMask];
                state = passed + (state - passed) * damp;
                ring[(m_write + i) & kMask] = fed;
                out[i] += state;
                loudest = std::max(loudest, std::fabs(fed));
            }
            m_state[l] = state;
        }
        m_write = (m_write + n) & kMask;
        for (int i = 0; i < n; i++) added[i] += out[i] * kHeard;
        return loudest;
    }

private:
    static constexpr int kMask = kLineSpan - 1;
    static constexpr int kLengths[kLines] = { 2473, 2767, 3217, 3571 };
    static constexpr float kIntoLines = 0.15f;
    static constexpr float kHeard = 0.25f;
    static constexpr float kLoudestHeld = 8.0f;

    std::unique_ptr<float[]> m_ring;
    float m_state[kLines] = {};
    int m_write = 0;
};

class QuietWatch {
public:
    static constexpr float kQuiet = 1.0e-5f;

    explicit QuietWatch(int reach) : m_reach(reach), m_quietFor(reach) {}
    void heard(float loudest, int n) { m_quietFor = loudest < kQuiet ? std::min(m_reach, m_quietFor + n) : 0; }
    bool empty() const { return m_quietFor >= m_reach; }

private:
    int m_reach;
    int m_quietFor;
};

class ThrowSend {
public:
    void init(int sampleRate) { m_g = FourPole::gainAt(kLeavesOutBelowHz, (float)sampleRate); }
    void rest() { m_filter.reset(); }
    void process(const float* x, float* out, int n) {
        for (int i = 0; i < n; i++) out[i] = m_filter.run(x[i], m_g, 1.41421356f, FourPole::Side::High);
    }

private:
    static constexpr float kLeavesOutBelowHz = 180.0f;
    float m_g = 0.0f;
    FourPole m_filter;
};

struct DubSpaceDials {
    float delay = 0.0f;
    float reverb = 0.0f;
    float time = 0.5f;
    float throwDelay = 0.0f;
    float throwReverb = 0.0f;
    float throwTail = 0.0f;
    float throwTone = 0.0f;
    float freeze = 0.0f;
    float tail = CombRoom::kTailAsItIs;
    float feedback = 0.5f;
    float tone = WetTone::kPlain;
    float warble = 0.0f;
};

class DubSpace {
public:
    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_pole = blockRampPole(sampleRate, block, 0.005f);
        m_repeatsFadePole = blockRampPole(sampleRate, block, 2.5f);
        m_tone.init(sampleRate);
        m_wear.init(sampleRate);
        m_echoThrowSend.init(sampleRate);
        m_roomThrowSend.init(sampleRate);
    }

    bool process(const float* x, float* out, int n, const DubSpaceDials& dials) {
        bool changed = false;
        for (int done = 0; done < n; done += kStationSpan)
            changed |= processSpan(x + done, out + done, std::min(kStationSpan, n - done), dials);
        return changed;
    }

    static constexpr float kFeedbackPerAmount = 1.05f;
    static constexpr float kFeedbackAsItIs = 0.5f;
    static constexpr float kMostFeedback = 1.1f;

    static float echoSamplesAt(float time, float sampleRate) {
        const float least = 1.0f;
        return std::max(least, std::min((float)(EchoTape::kSpan - 4), time * (sampleRate - least) + least));
    }

    static float feedbackBy(float dial, float asItIs) {
        if (dial == kFeedbackAsItIs) return asItIs;
        const float away = 2.0f * (clamp01(dial) - kFeedbackAsItIs);
        return away < 0.0f ? asItIs * (1.0f + away) : asItIs + (kMostFeedback - asItIs) * away;
    }

private:
    static constexpr float kShortestThrow = 0.6f;
    static constexpr float kLongestThrow = 0.95f;
    static constexpr float kThrownTime = 0.6f;

    bool processSpan(const float* x, float* out, int n, const DubSpaceDials& d) {
        const bool frozen = d.freeze > 0.5f;
        const float feedback = frozen ? 1.0f : d.delay > 0.0f ? feedbackBy(d.feedback, d.delay * kFeedbackPerAmount) : 0.0f;
        const bool repeatsFade = feedback < m_feedback.to() && !m_wasFrozen;
        m_wasFrozen = frozen || (m_wasFrozen && feedback < m_feedback.to());
        m_input.follow(frozen ? 0.0f : 1.0f, m_pole);
        m_feedback.follow(feedback, repeatsFade ? m_repeatsFadePole : m_pole);
        m_echo.follow(frozen ? std::max(1.0f, d.delay) : d.delay, m_pole);
        m_thrown.follow(clamp01(d.throwDelay), m_pole);
        const float thrownFeedback = feedbackBy(d.feedback, kShortestThrow + (kLongestThrow - kShortestThrow) * clamp01(d.throwTail));
        m_throwFeedback.follow(d.throwDelay > 0.0f ? thrownFeedback : std::min(kLongestThrow, thrownFeedback), m_pole);
        m_reverb.follow(d.reverb, m_pole);
        m_time.follow(d.time, m_pole);
        m_tail.follow(d.tail, m_pole);
        m_thrownRoom.follow(clamp01(d.throwReverb), m_pole);
        m_runaway.follow(clamp01(10.0f * (d.feedback - kFeedbackAsItIs)), m_pole);
        m_tone.follow(d.tone, m_pole);
        m_wear.follow(d.warble, m_pole, n);

        const bool echoes = !m_echo.silent() || !m_input.steady() || !m_echoQuiet.empty();
        const bool throws = !m_thrown.silent() || !m_throwQuiet.empty();
        const bool room = !m_reverb.silent() || !m_roomQuiet.empty();
        const bool thrownRoom = !m_thrownRoom.silent() || !m_thrownRoomQuiet.empty();

        const float samples = echoSamplesAt(d.time, m_sampleRate);
        m_tape.aimAt(samples);
        m_throwTape.aimAt(samples);
        if (!m_echoing) m_tape.arriveAtOnce();
        if (!m_throwing) m_throwTape.arriveAtOnce();
        m_echoing = echoes;
        m_throwing = throws;
        if (!echoes) m_tape.listen(x, n);
        if (!throws) m_echoThrowSend.rest();
        if (!thrownRoom) m_roomThrowSend.rest();
        if (!echoes && !throws && !room && !thrownRoom) {
            m_roomTone = {};
            return passed(x, out, n);
        }

        float wet[kStationSpan], sent[kStationSpan];
        std::copy(x, x + n, wet);
        if (echoes) m_echoQuiet.heard(m_tape.play(x, wet, n, { m_input, m_echo, m_feedback, m_runaway, m_tone, m_wear }, 0.0f), n);
        if (throws) {
            m_echoThrowSend.process(x, sent, n);
            m_throwQuiet.heard(m_throwTape.play(sent, wet, n, { m_thrown, m_whole, m_throwFeedback, m_runaway, m_tone, m_wear }, 0.9f * clamp01(d.throwTone)), n);
        }
        std::copy(wet, wet + n, out);
        if (room) {
            const float* into = wet;
            if (!m_tone.plain()) {
                for (int i = 0; i < n; i++) sent[i] = m_tone.run(wet[i], m_roomTone, m_tone.at(i, n));
                into = sent;
            }
            m_roomQuiet.heard(m_room.play(into, out, n, m_reverb, CombRoom::toneOf(m_reverb.from(), m_time.from(), m_tail.from()), CombRoom::toneOf(m_reverb.to(), m_time.to(), m_tail.to())), n);
        }
        if (thrownRoom) {
            m_roomThrowSend.process(wet, sent, n);
            const CombRoom::Tone tone = CombRoom::toneOf(1.0f, kThrownTime + (1.0f - kThrownTime) * clamp01(d.throwTail), d.tail);
            m_thrownRoomQuiet.heard(m_thrownCombs.play(sent, out, n, m_thrownRoom, tone, tone), n);
        }
        return true;
    }

    static bool passed(const float* x, float* out, int n) {
        std::copy(x, x + n, out);
        return false;
    }

    static BlockRamp alwaysWhole() {
        BlockRamp r;
        r.follow(1.0f, 0.0f);
        return r;
    }

    float m_sampleRate = 48000.0f;
    float m_pole = 0.0f;
    float m_repeatsFadePole = 0.0f;
    bool m_echoing = false;
    bool m_throwing = false;
    bool m_wasFrozen = false;
    BlockRamp m_input, m_feedback, m_echo, m_thrown, m_throwFeedback, m_reverb, m_time, m_tail, m_thrownRoom, m_runaway;
    BlockRamp m_whole = alwaysWhole();
    WetTone m_tone;
    WetTone::State m_roomTone;
    TapeWear m_wear;
    ThrowSend m_echoThrowSend, m_roomThrowSend;
    EchoTape m_tape, m_throwTape;
    CombRoom m_room, m_thrownCombs;
    QuietWatch m_echoQuiet{ EchoTape::kSpan };
    QuietWatch m_throwQuiet{ EchoTape::kSpan };
    QuietWatch m_roomQuiet{ 2 * CombRoom::kLineSpan };
    QuietWatch m_thrownRoomQuiet{ 2 * CombRoom::kLineSpan };
};

}

#endif

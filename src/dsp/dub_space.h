#ifndef ALOOP_DUB_SPACE_H
#define ALOOP_DUB_SPACE_H

#include <algorithm>
#include <cmath>
#include <memory>

#include "station_kernels.h"

namespace aloop {

class EchoTape {
public:
    static constexpr int kSpan = 1 << 16;
    static constexpr float kLoudestHeld = 8.0f;

    struct Move {
        const BlockRamp& input;
        const BlockRamp& feedback;
        const BlockRamp& heard;
    };

    EchoTape() : m_ring(new float[(size_t)kSpan]()) {}

    void aimAt(float samples) {
        m_away += m_target - samples;
        m_target = samples;
    }
    void arriveAtOnce() { m_away = 0.0f; }

    void record(const float* x, int n) {
        for (int i = 0; i < n; i++) at(m_write + i) = held(x[i]);
        m_write = (m_write + n) & kMask;
        m_low = 0.0f;
    }

    float play(const float* x, float* added, int n, const Move& move, float darkness) {
        const float inputStep = move.input.stepPer(n), feedbackStep = move.feedback.stepPer(n), heardStep = move.heard.stepPer(n);
        float input = move.input.from(), feedback = move.feedback.from(), heard = move.heard.from();
        float loudest = 0.0f;
        for (int i = 0; i < n; i++) {
            input += inputStep;
            feedback += feedbackStep;
            heard += heardStep;
            m_away *= kGlide;
            const float length = m_target + m_away;
            const int whole = (int)length;
            const float part = length - (float)whole;
            const int newest = m_write - whole;
            const float middle = at(newest - 1);
            const float returned = middle + (at(newest - 2) - middle) * part;
            m_low += (1.0f - darkness) * (returned - m_low);
            const float fed = held(input * x[i] + feedback * m_low);
            at(m_write) = fed;
            const float first = at(newest);
            added[i] += heard * (first + (middle - first) * part);
            loudest = std::max(loudest, std::fabs(fed));
            m_write = (m_write + 1) & kMask;
        }
        if (std::fabs(m_away) < kArrived) m_away = 0.0f;
        return loudest;
    }

private:
    static constexpr int kMask = kSpan - 1;
    static constexpr float kGlide = 1.0f - 0.0001f;
    static constexpr float kArrived = 1.0e-3f;

    static float held(float v) { return std::max(-kLoudestHeld, std::min(kLoudestHeld, v)); }
    float& at(int index) { return m_ring[(size_t)(index & kMask)]; }

    std::unique_ptr<float[]> m_ring;
    int m_write = 0;
    float m_target = 1.0f;
    float m_away = 0.0f;
    float m_low = 0.0f;
};

class CombRoom {
public:
    static constexpr int kLines = 4;
    static constexpr int kLineSpan = 4096;

    struct Tone {
        float decay = 0.0f;
        float damp = 0.0f;
        float heard = 0.0f;
    };

    static Tone toneOf(float amount, float time) {
        return { std::min(0.998f, 0.70f + time * 0.25f + amount * amount * 0.05f), std::max(0.3f, 0.7f - amount * 0.4f), amount * 0.25f };
    }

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
                const float fed = std::max(-4.0f, std::min(4.0f, in[i] + state * decay));
                const float passed = ring[(read + i) & kMask];
                state = passed + (state - passed) * damp;
                ring[(m_write + i) & kMask] = fed;
                out[i] += state;
                loudest = std::max(loudest, std::fabs(fed));
            }
            m_state[l] = state;
        }
        m_write = (m_write + n) & kMask;
        for (int i = 0; i < n; i++) added[i] += out[i] * (from.heard + (to.heard - from.heard) * per * (float)(i + 1));
        return loudest;
    }

private:
    static constexpr int kMask = kLineSpan - 1;
    static constexpr int kLengths[kLines] = { 2473, 2767, 3217, 3571 };
    static constexpr float kIntoLines = 0.15f;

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

struct DubSpaceDials {
    float delay = 0.0f;
    float reverb = 0.0f;
    float time = 0.5f;
    float throwDelay = 0.0f;
    float throwReverb = 0.0f;
    float throwTail = 0.0f;
    float throwTone = 0.0f;
    float freeze = 0.0f;
};

class DubSpace {
public:
    void init(int sampleRate, int blockSize) {
        m_sampleRate = (float)sampleRate;
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_pole = blockRampPole(sampleRate, block, 0.005f);
    }

    bool process(const float* x, float* out, int n, const DubSpaceDials& dials) {
        bool changed = false;
        for (int done = 0; done < n; done += kStationSpan)
            changed |= processSpan(x + done, out + done, std::min(kStationSpan, n - done), dials);
        return changed;
    }

private:
    static constexpr float kFeedbackPerAmount = 1.05f;
    static constexpr float kShortestThrow = 0.6f;
    static constexpr float kLongestThrow = 0.95f;
    static constexpr float kThrownTime = 0.6f;

    float echoSamples(float time) const {
        const float least = 1.0f;
        return std::max(least, std::min((float)(EchoTape::kSpan - 4), time * (m_sampleRate - least) + least));
    }

    bool processSpan(const float* x, float* out, int n, const DubSpaceDials& d) {
        const bool frozen = d.freeze > 0.5f;
        m_input.follow(frozen ? 0.0f : 1.0f, m_pole);
        m_feedback.follow(frozen ? 1.0f : d.delay * kFeedbackPerAmount, m_pole);
        m_echo.follow(frozen ? std::max(1.0f, d.delay) : d.delay, m_pole);
        m_thrown.follow(clamp01(d.throwDelay), m_pole);
        m_throwFeedback.follow(kShortestThrow + (kLongestThrow - kShortestThrow) * clamp01(d.throwTail), m_pole);
        m_reverb.follow(d.reverb, m_pole);
        m_time.follow(d.time, m_pole);
        m_roomSend.follow(d.reverb > 0.0f ? 1.0f : 0.0f, m_pole);
        m_thrownRoom.follow(clamp01(d.throwReverb), m_pole);

        const bool echoes = !(m_echo.silent() && m_feedback.silent() && m_input.steady());
        const bool throws = !m_thrown.silent() || !m_throwQuiet.empty();
        const bool room = !m_roomSend.silent() || !m_reverb.silent() || !m_roomQuiet.empty();
        const bool thrownRoom = !m_thrownRoom.silent() || !m_thrownRoomQuiet.empty();

        const float samples = echoSamples(d.time);
        m_tape.aimAt(samples);
        m_throwTape.aimAt(samples);
        if (!m_echoing) m_tape.arriveAtOnce();
        if (!m_throwing) m_throwTape.arriveAtOnce();
        m_echoing = echoes;
        m_throwing = throws;
        if (!echoes) m_tape.record(x, n);
        if (!echoes && !throws && !room && !thrownRoom) return passed(x, out, n);

        float wet[kStationSpan];
        std::copy(x, x + n, wet);
        if (echoes) m_tape.play(x, wet, n, { m_input, m_feedback, m_echo }, 0.0f);
        if (throws) m_throwQuiet.heard(m_throwTape.play(x, wet, n, { m_thrown, m_throwFeedback, m_whole }, 0.9f * clamp01(d.throwTone)), n);
        std::copy(wet, wet + n, out);
        if (room)
            m_roomQuiet.heard(m_room.play(wet, out, n, m_roomSend, CombRoom::toneOf(m_reverb.from(), m_time.from()), CombRoom::toneOf(m_reverb.to(), m_time.to())), n);
        if (thrownRoom) {
            const CombRoom::Tone tone = CombRoom::toneOf(1.0f, kThrownTime + (1.0f - kThrownTime) * clamp01(d.throwTail));
            m_thrownRoomQuiet.heard(m_thrownCombs.play(wet, out, n, m_thrownRoom, tone, tone), n);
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
    bool m_echoing = false;
    bool m_throwing = false;
    BlockRamp m_input, m_feedback, m_echo, m_thrown, m_throwFeedback, m_reverb, m_time, m_roomSend, m_thrownRoom;
    BlockRamp m_whole = alwaysWhole();
    EchoTape m_tape, m_throwTape;
    CombRoom m_room, m_thrownCombs;
    QuietWatch m_throwQuiet{ EchoTape::kSpan };
    QuietWatch m_roomQuiet{ 2 * CombRoom::kLineSpan };
    QuietWatch m_thrownRoomQuiet{ 2 * CombRoom::kLineSpan };
};

}

#endif

#ifndef ALOOP_LOOP_SPACE_H
#define ALOOP_LOOP_SPACE_H

#include "dub_space.h"

#include <vector>

namespace aloop {

struct LoopSends {
    explicit LoopSends(int blockFrames) : echo((size_t)blockFrames, 0.0f), room((size_t)blockFrames, 0.0f) {}
    std::vector<float> echo, room;
    float mostEcho = 0.0f, mostRoom = 0.0f;
    bool echoFed = false, roomFed = false;

    void begin(int n) {
        if (echoFed) std::fill(echo.begin(), echo.begin() + n, 0.0f);
        if (roomFed) std::fill(room.begin(), room.begin() + n, 0.0f);
        echoFed = roomFed = false;
        mostEcho = mostRoom = 0.0f;
    }
};

class LoopSpace {
public:
    void init(int sampleRate, int blockSize) {
        const int block = std::min(kStationSpan, blockSize > 0 ? blockSize : kStationSpan);
        m_sampleRate = (float)sampleRate;
        m_pole = blockRampPole(sampleRate, block, 0.005f);
        m_fadePole = blockRampPole(sampleRate, block, 2.5f);
        m_tone.init(sampleRate);
        m_wear.init(sampleRate);
    }

    bool resting() const { return m_echoQuiet.empty() && m_roomQuiet.empty(); }

    void addTo(float* loops, const LoopSends& sends, int n, const DubSpaceDials& dials) {
        if (!sends.echoFed && !sends.roomFed && resting()) return;
        for (int done = 0; done < n; done += kStationSpan)
            span(sends.echo.data() + done, sends.room.data() + done, loops + done, std::min(kStationSpan, n - done), sends, dials);
    }

private:
    void span(const float* echo, const float* room, float* loops, int n, const LoopSends& sends, const DubSpaceDials& d) {
        m_echoAmount = sends.echoFed ? sends.mostEcho : 0.0f;
        if (sends.roomFed) m_roomAmount = sends.mostRoom;
        const float feedback = DubSpace::feedbackBy(d.feedback, m_echoAmount * DubSpace::kFeedbackPerAmount);
        m_feedback.follow(feedback, feedback < m_feedback.to() ? m_fadePole : m_pole);
        m_time.follow(d.time, m_pole);
        m_tail.follow(d.tail, m_pole);
        m_size.follow(m_roomAmount, m_pole);
        m_runaway.follow(clamp01(10.0f * (d.feedback - DubSpace::kFeedbackAsItIs)), m_pole);
        m_tone.follow(d.tone, m_pole);
        m_wear.follow(d.warble, m_pole, n);
        const bool echoes = sends.echoFed || !m_echoQuiet.empty();
        m_tape.aimAt(DubSpace::echoSamplesAt(d.time, m_sampleRate));
        if (!m_echoing) m_tape.arriveAtOnce();
        m_echoing = echoes;
        if (echoes) m_echoQuiet.heard(m_tape.play(echo, loops, n, { m_whole, m_whole, m_feedback, m_runaway, m_tone, m_wear }, 0.0f), n);
        if (sends.roomFed || !m_roomQuiet.empty())
            m_roomQuiet.heard(m_room.play(room, loops, n, m_whole, CombRoom::toneOf(m_size.from(), m_time.from(), m_tail.from()), CombRoom::toneOf(m_size.to(), m_time.to(), m_tail.to())), n);
    }

    static BlockRamp alwaysWhole() {
        BlockRamp r;
        r.follow(1.0f, 0.0f);
        r.follow(1.0f, 0.0f);
        return r;
    }

    float m_sampleRate = 48000.0f, m_pole = 0.0f, m_fadePole = 0.0f;
    float m_echoAmount = 0.0f, m_roomAmount = 0.0f;
    bool m_echoing = false;
    BlockRamp m_whole = alwaysWhole();
    BlockRamp m_feedback, m_time, m_tail, m_size, m_runaway;
    WetTone m_tone;
    TapeWear m_wear;
    EchoTape m_tape;
    CombRoom m_room;
    QuietWatch m_echoQuiet{ EchoTape::kSpan };
    QuietWatch m_roomQuiet{ 2 * CombRoom::kLineSpan };
};

}

#endif

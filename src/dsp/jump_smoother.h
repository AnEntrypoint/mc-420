#ifndef ALOOP_JUMP_SMOOTHER_H
#define ALOOP_JUMP_SMOOTHER_H

namespace aloop {

class JumpSmoother {
public:
    static constexpr int kFade = 240;

    void jump() { m_jumped = true; }
    bool fading() const { return m_left > 0; }
    bool resting() const { return !m_jumped && m_left == 0; }
    float pass(float sample) { return m_last = sample; }

    float next(float now) {
        if (m_jumped) {
            m_jumped = false;
            m_step = m_last - now;
            m_left = kFade;
        }
        if (m_left > 0) {
            const float share = (float)m_left * (1.0f / (float)kFade);
            now += m_step * share * share * (3.0f - 2.0f * share);
            m_left--;
        }
        return m_last = now;
    }

    void process(const float* in, float* out, int n) {
        for (int i = 0; i < n; i++) out[i] = next(in[i]);
    }

    void reset() { *this = JumpSmoother(); }

private:
    int m_left = 0;
    bool m_jumped = false;
    float m_last = 0.0f;
    float m_step = 0.0f;
};

}

#endif

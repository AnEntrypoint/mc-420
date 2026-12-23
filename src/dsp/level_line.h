#ifndef ALOOP_LEVEL_LINE_H
#define ALOOP_LEVEL_LINE_H

namespace aloop {

class LevelLine {
public:
    static constexpr int kFade = 240;

    explicit LevelLine(float level) : m_level(level), m_goal(level) {}

    void aimAt(float goal) {
        if (goal == m_goal) return;
        m_goal = goal;
        m_step = (goal - m_level) * (1.0f / (float)kFade);
        m_left = kFade;
    }
    bool restsAt(float level) const { return m_left == 0 && m_level == level; }
    float next() {
        if (m_left > 0) m_level = --m_left == 0 ? m_goal : m_level + m_step;
        return m_level;
    }

private:
    float m_level;
    float m_goal;
    float m_step = 0.0f;
    int m_left = 0;
};

}

#endif

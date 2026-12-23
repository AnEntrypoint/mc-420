#ifndef ALOOP_PITCH_DIAL_H
#define ALOOP_PITCH_DIAL_H

#include <cmath>

namespace aloop {

class PitchDial {
public:
    struct Shift { float semitones; bool runs; };

    void init(double sampleRate, int blockFrames) {
        m_sharePerBlock = 1.0f - (float)std::exp(-(double)blockFrames / (kGlideSeconds * sampleRate));
        m_heard = 0.0f;
    }

    Shift turn(float dialSemitones, bool bending, float bendSemitones) {
        if (m_heard != dialSemitones) {
            m_heard += (dialSemitones - m_heard) * m_sharePerBlock;
            if (std::fabs(dialSemitones - m_heard) < kArrivedWithinSemitones) m_heard = dialSemitones;
        }
        return { bending ? m_heard + bendSemitones : m_heard, bending || m_heard != 0.0f };
    }

private:
    static constexpr double kGlideSeconds = 0.006;
    static constexpr float kArrivedWithinSemitones = 0.01f;

    float m_sharePerBlock = 1.0f;
    float m_heard = 0.0f;
};

}

#endif

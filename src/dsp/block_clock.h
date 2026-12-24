#ifndef ALOOP_BLOCK_CLOCK_H
#define ALOOP_BLOCK_CLOCK_H

#include <cmath>
#include <cstdint>

namespace aloop {

class BlockClock {
public:
    static constexpr double kBandwidthHz = 1.0;
    static constexpr double kRestartErrorMicros = 2000.0;

    void configure(double sampleRate) {
        m_sampleRate = sampleRate;
        m_nominalMicrosPerFrame = 1e6 / sampleRate;
        restart();
    }

    void restart() { m_primed = false; }

    void observe(int64_t frame, double micros) {
        if (!m_primed) {
            adopt(frame, micros);
            return;
        }
        const double elapsedFrames = (double)(frame - m_frame);
        if (elapsedFrames <= 0.0) return;
        const double predicted = m_micros + elapsedFrames * m_microsPerFrame;
        const double error = micros - predicted;
        if (std::fabs(error) > kRestartErrorMicros) {
            adopt(frame, micros);
            return;
        }
        const double omega = 2.0 * 3.14159265358979323846 * kBandwidthHz * elapsedFrames / m_sampleRate;
        m_micros = predicted + 1.41421356237309505 * omega * error;
        m_microsPerFrame += omega * omega * error / elapsedFrames;
        m_frame = frame;
    }

    bool primed() const { return m_primed; }

    double microsAt(int64_t frame) const { return m_micros + (double)(frame - m_frame) * m_microsPerFrame; }

    double microsPerFrame() const { return m_microsPerFrame; }

private:
    void adopt(int64_t frame, double micros) {
        m_frame = frame;
        m_micros = micros;
        m_microsPerFrame = m_nominalMicrosPerFrame;
        m_primed = true;
    }

    double m_sampleRate = 48000.0;
    double m_nominalMicrosPerFrame = 1e6 / 48000.0;
    double m_microsPerFrame = 1e6 / 48000.0;
    double m_micros = 0.0;
    int64_t m_frame = 0;
    bool m_primed = false;
};

}

#endif

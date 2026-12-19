#ifndef ALOOP_DUPLEX_SERVO_H
#define ALOOP_DUPLEX_SERVO_H

namespace aloop {

class DuplexRateServo {
public:
    static constexpr double kRateGain = 0.25;
    static constexpr double kMaxRatio = 0.01;
    static constexpr double kLevelWindows = 8.0;
    static constexpr int kMaxFramesPerBlock = 1;

    DuplexRateServo(int block, int windowBlocks, int setpointFrames)
        : m_block(block), m_windowBlocks(windowBlocks), m_setpoint((double)setpointFrames) {}

    void reset() {
        m_capSum = 0.0;
        m_playSum = 0.0;
        m_blocks = 0;
        m_havePrev = false;
        m_removePerBlock = 0.0;
        m_dropAcc = 0.0;
        m_insertAcc = 0.0;
    }

    void observe(int capDelay, int playDelay) {
        m_capSum += (double)capDelay;
        m_playSum += (double)playDelay;
        if (++m_blocks < m_windowBlocks) return;
        const double roundTrip = (m_capSum + m_playSum) / (double)m_blocks + (double)m_block;
        m_capSum = 0.0;
        m_playSum = 0.0;
        m_blocks = 0;
        if (m_havePrev) {
            const double slopePerBlock = (roundTrip - m_prevRoundTrip) / (double)m_windowBlocks;
            const double observedRatio = (slopePerBlock + m_removePerBlock) / (double)m_block;
            m_ratio += kRateGain * (observedRatio - m_ratio);
            if (m_ratio > kMaxRatio) m_ratio = kMaxRatio;
            if (m_ratio < -kMaxRatio) m_ratio = -kMaxRatio;
        }
        m_havePrev = true;
        m_prevRoundTrip = roundTrip;
        m_removePerBlock = (double)m_block * m_ratio + (roundTrip - m_setpoint) / (kLevelWindows * (double)m_windowBlocks);
    }

    void setSetpoint(int setpointFrames) { m_setpoint = (double)setpointFrames; }
    double roundTripFrames() const { return m_prevRoundTrip; }
    int captureDrop() { return emit(m_dropAcc, m_removePerBlock); }
    int playbackInsert() { return emit(m_insertAcc, -m_removePerBlock); }
    double ratioPpm() const { return m_ratio * 1e6; }

private:
    static int emit(double& acc, double amount) {
        if (amount > 0.0) acc += amount;
        int whole = (int)acc;
        if (whole > kMaxFramesPerBlock) whole = kMaxFramesPerBlock;
        if (whole < 0) whole = 0;
        acc -= (double)whole;
        return whole;
    }

    int m_block;
    int m_windowBlocks;
    double m_setpoint;
    int m_blocks = 0;
    double m_capSum = 0.0;
    double m_playSum = 0.0;
    double m_prevRoundTrip = 0.0;
    double m_ratio = 0.0;
    double m_removePerBlock = 0.0;
    double m_dropAcc = 0.0;
    double m_insertAcc = 0.0;
    bool m_havePrev = false;
};

}

#endif

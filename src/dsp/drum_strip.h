#ifndef ALOOP_DRUM_STRIP_H
#define ALOOP_DRUM_STRIP_H

#include "level_line.h"
#include "loop_colour.h"
#include "loop_space.h"
#include "sampler/drum_bus.h"

#include <algorithm>

namespace aloop {

struct DrumStripDials {
    float filter = WholeMixFilter::kOpen;
    float delay = 0.0f;
    float reverb = 0.0f;
    float pitch = 0.0f;
    float decay = 0.0f;
    float drive = 0.0f;
};

class DrumStrip final : public DrumBus {
public:
    explicit DrumStrip(int blockFrames) : m_sends(blockFrames), m_frames(blockFrames) {}

    void begin(const DrumStripDials &d, int frames) {
        m_dials = d;
        m_sends.begin(frames);
        m_at = 0;
        m_echoLine.aimAt(clamp01(d.delay));
        m_roomLine.aimAt(clamp01(d.reverb));
    }

    bool resting() const override {
        return m_dials.drive == 0.0f && m_drive.resting() && WholeMixFilter::open(m_dials.filter) && m_filter.resting()
            && m_echoLine.restsAt(0.0f) && m_roomLine.restsAt(0.0f);
    }

    void process(float *x, const float *level, int n) override {
        if (m_dials.drive != 0.0f || !m_drive.resting()) m_drive.process(clamp01(m_dials.drive), 1.0f, x, n);
        if (!WholeMixFilter::open(m_dials.filter) || !m_filter.resting()) m_filter.process(m_dials.filter, x, n);
        for (int i = 0; i < n; i++) x[i] *= level[i];
        send(x, n, m_echoLine, m_sends.echo, m_sends.echoFed, m_sends.mostEcho);
        send(x, n, m_roomLine, m_sends.room, m_sends.roomFed, m_sends.mostRoom);
        m_at += n;
    }

    const LoopSends &sends() const { return m_sends; }

private:
    void send(const float *x, int n, LevelLine &line, std::vector<float> &into, bool &fed, float &most) {
        if (line.restsAt(0.0f) || m_at + n > m_frames) return;
        for (int i = 0; i < n; i++) {
            const float amount = line.next();
            into[(size_t)(m_at + i)] = x[i] * amount;
            most = std::max(most, amount);
        }
        fed = true;
    }

    DrumStripDials m_dials;
    LoopDrive m_drive;
    LoopFilter m_filter;
    LevelLine m_echoLine{0.0f}, m_roomLine{0.0f};
    LoopSends m_sends;
    int m_frames;
    int m_at = 0;
};

}

#endif

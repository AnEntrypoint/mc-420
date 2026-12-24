#ifndef ALOOP_BEAT_TIMELINE_H
#define ALOOP_BEAT_TIMELINE_H

#include <cmath>

namespace aloop {

constexpr double kTimelineJumpBeats = 0.25;

struct BeatSource {
    bool haveLoop = false;
    bool loopJustCreated = false;
    double loopPhaseBeats = 0.0;
    double loopBeats = 0.0;
    double loopBeatsPerSample = 0.0;
    bool haveLink = false;
    double linkBeat = 0.0;
    double linkBeatsPerSample = 0.0;
    double freeBeatsPerSample = 0.0;
};

struct BeatSpan {
    double start = 0.0;
    double beatsPerSample = 0.0;
    int frames = 0;
    bool jumped = false;

    double end() const { return start + (double)frames * beatsPerSample; }
    BeatSpan aheadBy(int samples) const {
        BeatSpan s = *this;
        s.start += (double)samples * beatsPerSample;
        return s;
    }
};

class BeatTimeline {
public:
    void forget() { m_valid = false; }

    BeatSpan advance(const BeatSource& src, int frames) {
        BeatSpan span;
        span.frames = frames;
        double at = m_next;
        if (src.haveLoop) {
            span.beatsPerSample = src.loopBeatsPerSample;
            if (src.loopJustCreated) {
                at = src.loopPhaseBeats + src.loopBeats;
            } else {
                const double near = m_valid ? m_next : src.haveLink ? src.linkBeat : src.loopPhaseBeats;
                at = src.loopPhaseBeats + std::round((near - src.loopPhaseBeats) / src.loopBeats) * src.loopBeats;
            }
        } else if (src.haveLink) {
            span.beatsPerSample = src.linkBeatsPerSample;
            const double error = src.linkBeat - m_next;
            const double blockBeats = (double)frames * src.linkBeatsPerSample;
            const bool pulledIn = m_valid && std::fabs(error) < blockBeats;
            at = pulledIn ? m_next + error * kLinkPull : src.linkBeat;
        } else {
            span.beatsPerSample = src.freeBeatsPerSample;
            if (!m_valid) at = 0.0;
        }
        span.jumped = !m_valid || std::fabs(at - m_next) >= kTimelineJumpBeats;
        span.start = at;
        m_next = span.end();
        m_valid = true;
        return span;
    }

private:
    static constexpr double kLinkPull = 0.01;
    double m_next = 0.0;
    bool m_valid = false;
};

}
#endif

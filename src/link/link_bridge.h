#ifndef ALOOP_LINK_BRIDGE_H
#define ALOOP_LINK_BRIDGE_H

#include "link_snapshot.h"

#include <atomic>
#include <cstdint>

namespace aloop {

constexpr double kLinkQuantum = 16.0;
constexpr double kLinkPhaseQuantumBeats = 128.0;

class LinkBridge {
public:
    LinkBridge();
    ~LinkBridge();
    LinkBridge(const LinkBridge&) = delete;
    LinkBridge& operator=(const LinkBridge&) = delete;

    void start(double sampleRate, bool enabled);
    void joinNetwork(bool join);
    void stop();

    void controlTick();
    void applyPending();
    int wakeFd() const { return wakeFd_; }

    void setLoopPhaseQuantumBeats(double beats);

    LinkSnapshot audioRead() const;
    LinkSnapshot clockRead() const;
    void wakeOnANewGrid(int eventFd) { gridWakeFd_.store(eventFd, std::memory_order_release); }

    void imposeTempo(double bpm);
    void resetTempoAuthority();
    void republish();

    void requestPhaseImpose(double beat, int64_t atMonotonicMicros, double quantum);

    void publishLoopPhase(int64_t atMicros, double phaseBeats, double loopBeats);

    void setLocalTransportPlaying(bool playing);

    struct BeatNow {
        bool    valid     = false;
        bool    isPlaying = false;
        double  beat      = 0.0;
        double  bpm       = 120.0;
        int     peerCount = 0;
        int64_t nowMicros = 0;
    };
    BeatNow beatNow() const;
    int64_t microsAtBeat(double beat) const;

    struct BeatMark {
        bool    valid          = false;
        int     index          = -1;
        double  bpm            = 120.0;
        double  beat           = 0.0;
        int64_t nowMicros      = 0;
        int64_t curBeatMicros  = 0;
        int64_t nextBeatMicros = 0;
    };
    BeatMark beatMarkNow() const;

private:
    void publishSnapshot();
    void followLoops();
    void signalWake() const;
    void drainWake() const;

    std::atomic<void*> link_{nullptr};
    SeqlockCell<LinkSnapshot> snapshot_;
    SeqlockCell<LinkSnapshot> askedGrid_;
    std::atomic<int> gridWakeFd_{-1};
    int wakeFd_ = -1;
};

}
#endif

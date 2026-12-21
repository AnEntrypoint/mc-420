#ifndef ALOOP_PLAYBACK_PACING_H
#define ALOOP_PLAYBACK_PACING_H

#include <algorithm>

namespace aloop {

constexpr int kPlaybackGateFrames = 192;

constexpr int kPlaybackPaceAttempts = 8;

inline int playbackGateFrames(int ringFrames, int blockFrames, int gateFrames) {
    return std::max(0, std::min(gateFrames, ringFrames - blockFrames));
}

inline int pacedSetpointFrames(int gateFrames, int blockFrames) {
    return gateFrames + blockFrames;
}

inline int playbackWaitFrames(int fillFrames, int gateFrames, int periodFrames) {
    const int over = fillFrames - gateFrames;
    if (over <= 0) return 0;
    if (periodFrames <= 0) return over;
    return ((over + periodFrames - 1) / periodFrames) * periodFrames;
}

inline int playbackRoomFrames(int fillFrames, int gateFrames) {
    return std::max(0, gateFrames - fillFrames);
}

inline int captureDiscardFrames(int backlogFrames, int blockFrames, int periodFrames, int playbackRoomFrames) {
    if (periodFrames <= 0) return 0;
    return std::max(0, backlogFrames - playbackRoomFrames - blockFrames - (periodFrames - 1));
}

}

#endif

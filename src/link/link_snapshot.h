#ifndef ALOOP_LINK_SNAPSHOT_H
#define ALOOP_LINK_SNAPSHOT_H

#include "../dsp/seqlock_cell.h"

#include <cstdint>

namespace aloop {

struct LinkSnapshot {
    double  bpm          = 120.0;
    double  beat         = 0.0;
    bool    synced       = false;
    bool    phaseValid   = false;
    int64_t beatPhaseMicroBeats = 0;
    int64_t quantumMicroBeats   = 0;
    int64_t loopPhaseMicroBeats = 0;
    double  loopQuantumBeats    = 0.0;
    int64_t captureMicros       = 0;
    bool    isPlaying    = false;
    int     peerCount    = 0;
    bool    weOwnTempo   = false;
    int     rebaseSeq    = 0;
    double  playedLoopBeats = 0.0;
};

}

#endif

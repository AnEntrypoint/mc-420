#ifndef ALOOP_PEER_GRID_H
#define ALOOP_PEER_GRID_H

#include "../dsp/seqlock_cell.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

constexpr uint16_t kGridNoticePort = 20814;
constexpr size_t kGridNoticeBytes = 24;
constexpr int64_t kPeerGridFreshMicros = 2500000;

struct GridNotice {
    uint64_t sender = 0;
    bool     holding = false;
    double   bpm = 0.0;
    double   beats = 0.0;
};

struct PeerGrid {
    double  bpm = 0.0;
    double  beats = 0.0;
    int64_t untilMicros = 0;
};

inline int64_t peerGridNowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline SeqlockCell<PeerGrid>& peerGridCell() {
    static SeqlockCell<PeerGrid> cell;
    return cell;
}

inline void putLittleEndian(uint8_t* to, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; i++) to[i] = (uint8_t)(value >> (8 * i));
}

inline uint64_t takeLittleEndian(const uint8_t* from, int bytes) {
    uint64_t value = 0;
    for (int i = 0; i < bytes; i++) value |= (uint64_t)from[i] << (8 * i);
    return value;
}

inline void encodeGridNotice(const GridNotice& notice, uint8_t (&out)[kGridNoticeBytes]) {
    std::memcpy(out, "ALGR", 4);
    out[4] = 1;
    out[5] = notice.holding ? 1 : 0;
    out[6] = out[7] = 0;
    putLittleEndian(out + 8, notice.sender, 8);
    putLittleEndian(out + 16, (uint64_t)std::llround(notice.bpm * 1000.0), 4);
    putLittleEndian(out + 20, (uint64_t)std::llround(notice.beats * 1000.0), 4);
}

inline bool decodeGridNotice(const uint8_t* in, size_t bytes, GridNotice& out) {
    if (bytes != kGridNoticeBytes || std::memcmp(in, "ALGR", 4) != 0 || in[4] != 1) return false;
    out.holding = (in[5] & 1) != 0;
    out.sender = takeLittleEndian(in + 8, 8);
    out.bpm = (double)takeLittleEndian(in + 16, 4) / 1000.0;
    out.beats = (double)takeLittleEndian(in + 20, 4) / 1000.0;
    if (!out.holding) return true;
    return out.bpm >= 20.0 && out.bpm <= 999.0 && out.beats >= 1.0 && out.beats <= 128.0;
}

}

#endif

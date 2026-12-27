#ifndef ALOOP_GRID_SHARE_H
#define ALOOP_GRID_SHARE_H

#include "peer_grid.h"

#include <netinet/in.h>

namespace aloop {

class GridShare {
public:
    static constexpr int kPeers = 8;
    static constexpr int kDestinations = 8;
    static constexpr int64_t kRepeatMicros = 500000;
    static constexpr int64_t kInterfacesAgeMicros = 2000000;
    static constexpr int kReleaseRepeats = 3;

    GridShare() = default;
    GridShare(const GridShare&) = delete;
    GridShare& operator=(const GridShare&) = delete;
    ~GridShare();

    bool open(uint16_t port = kGridNoticePort);
    void sendOnlyTo(uint32_t address, uint16_t port);
    int fd() const { return m_fd; }
    bool receive(int64_t nowMicros);
    void tell(bool holding, double bpm, double beats, int64_t nowMicros);
    PeerGrid current(int64_t nowMicros) const;

private:
    struct Heard {
        uint64_t sender = 0;
        double   bpm = 0.0;
        double   beats = 0.0;
        int64_t  untilMicros = 0;
    };

    void hear(const GridNotice& notice, int64_t nowMicros);
    void findDestinations(int64_t nowMicros);
    void publish(int64_t nowMicros) const;

    int         m_fd = -1;
    uint64_t    m_self = 0;
    Heard       m_heard[kPeers];
    sockaddr_in m_destinations[kDestinations] = {};
    int         m_destinationCount = 0;
    int64_t     m_destinationsFoundMicros = -1;
    bool        m_fixedDestination = false;
    uint16_t    m_port = kGridNoticePort;
    bool        m_wasHolding = false;
    int         m_releasesLeft = 0;
    double      m_toldBpm = 0.0;
    double      m_toldBeats = 0.0;
    int64_t     m_toldMicros = -1;
};

}

#endif

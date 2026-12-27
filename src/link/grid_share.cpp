#include "grid_share.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>

namespace aloop {

namespace {
uint64_t identityOfThisRun() {
    uint64_t id = 0;
    if (FILE* f = fopen("/dev/urandom", "rb")) {
        if (fread(&id, sizeof id, 1, f) != 1) id = 0;
        fclose(f);
    }
    if (id == 0) id = (uint64_t)peerGridNowMicros() ^ ((uint64_t)getpid() << 40);
    return id;
}
}

GridShare::~GridShare() {
    if (m_fd >= 0) close(m_fd);
}

bool GridShare::open(uint16_t port) {
    m_fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (m_fd < 0) return false;
    const int one = 1;
    setsockopt(m_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(m_fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    sockaddr_in here = {};
    here.sin_family = AF_INET;
    here.sin_port = htons(port);
    here.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(m_fd, (const sockaddr*)&here, sizeof here) != 0) {
        close(m_fd);
        m_fd = -1;
        return false;
    }
    m_port = port;
    m_self = identityOfThisRun();
    return true;
}

void GridShare::sendOnlyTo(uint32_t address, uint16_t port) {
    m_destinations[0] = {};
    m_destinations[0].sin_family = AF_INET;
    m_destinations[0].sin_port = htons(port);
    m_destinations[0].sin_addr.s_addr = address;
    m_destinationCount = 1;
    m_fixedDestination = true;
}

void GridShare::findDestinations(int64_t nowMicros) {
    if (m_fixedDestination) return;
    if (m_destinationsFoundMicros >= 0 && nowMicros - m_destinationsFoundMicros < kInterfacesAgeMicros) return;
    m_destinationsFoundMicros = nowMicros;
    m_destinationCount = 0;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return;
    for (const ifaddrs* i = list; i && m_destinationCount < kDestinations; i = i->ifa_next) {
        const unsigned flags = i->ifa_flags;
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_broadaddr) continue;
        if (!(flags & IFF_UP) || !(flags & IFF_BROADCAST) || (flags & IFF_LOOPBACK)) continue;
        sockaddr_in to = *(const sockaddr_in*)i->ifa_broadaddr;
        to.sin_port = htons(m_port);
        m_destinations[m_destinationCount++] = to;
    }
    freeifaddrs(list);
}

void GridShare::tell(bool holding, double bpm, double beats, int64_t nowMicros) {
    if (m_fd < 0) return;
    publish(nowMicros);
    if (m_wasHolding && !holding) m_releasesLeft = kReleaseRepeats;
    const bool changed = holding != m_wasHolding || (holding && (bpm != m_toldBpm || beats != m_toldBeats));
    m_wasHolding = holding;
    if (!holding && m_releasesLeft == 0) return;
    if (!changed && m_toldMicros >= 0 && nowMicros - m_toldMicros < kRepeatMicros) return;
    if (!holding) m_releasesLeft--;
    m_toldMicros = nowMicros;
    m_toldBpm = bpm;
    m_toldBeats = beats;
    uint8_t wire[kGridNoticeBytes];
    encodeGridNotice({ m_self, holding, holding ? bpm : 0.0, holding ? beats : 0.0 }, wire);
    findDestinations(nowMicros);
    for (int i = 0; i < m_destinationCount; i++)
        sendto(m_fd, wire, sizeof wire, MSG_DONTWAIT, (const sockaddr*)&m_destinations[i], sizeof m_destinations[i]);
}

void GridShare::hear(const GridNotice& notice, int64_t nowMicros) {
    if (notice.sender == m_self) return;
    Heard* slot = nullptr;
    for (Heard& h : m_heard)
        if (h.sender == notice.sender) slot = &h;
    if (!notice.holding) {
        if (slot) *slot = {};
        return;
    }
    for (Heard& h : m_heard)
        if (!slot && h.untilMicros < nowMicros) slot = &h;
    if (!slot) return;
    *slot = { notice.sender, notice.bpm, notice.beats, nowMicros + kPeerGridFreshMicros };
}

PeerGrid GridShare::current(int64_t nowMicros) const {
    const Heard* chosen = nullptr;
    for (const Heard& h : m_heard)
        if (h.untilMicros >= nowMicros && (!chosen || h.sender < chosen->sender)) chosen = &h;
    if (!chosen) return {};
    return { chosen->bpm, chosen->beats, chosen->untilMicros };
}

void GridShare::publish(int64_t nowMicros) const {
    peerGridCell().writeExclusive(current(nowMicros));
}

bool GridShare::receive(int64_t nowMicros) {
    if (m_fd < 0) return false;
    bool heard = false;
    for (int drained = 0; drained < 32; drained++) {
        uint8_t wire[kGridNoticeBytes + 1];
        const ssize_t got = recv(m_fd, wire, sizeof wire, MSG_DONTWAIT);
        if (got < 0) break;
        GridNotice notice;
        if (!decodeGridNotice(wire, (size_t)got, notice)) continue;
        hear(notice, nowMicros);
        heard = true;
    }
    if (heard) publish(nowMicros);
    return heard;
}

}

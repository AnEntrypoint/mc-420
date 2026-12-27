#include "../../src/link/grid_share.h"

#include <arpa/inet.h>
#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

using namespace aloop;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

bool heardWithin(GridShare& share, int64_t now) {
    for (int i = 0; i < 100; i++) {
        if (share.receive(now)) return true;
        usleep(2000);
    }
    return false;
}

void sendRaw(uint16_t port, const void* bytes, size_t n) {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = inet_addr("127.0.0.1");
    sendto(fd, bytes, n, 0, (const sockaddr*)&to, sizeof to);
    close(fd);
}
}

int main() {
    const uint32_t here = inet_addr("127.0.0.1");
    const uint16_t base = (uint16_t)(30000 + getpid() % 20000);
    GridShare a, b;
    check(a.open(base) && b.open((uint16_t)(base + 1)), "both ends open");
    a.sendOnlyTo(here, (uint16_t)(base + 1));
    b.sendOnlyTo(here, base);

    int64_t now = 1000000;
    a.tell(false, 120.0, 0.0, now);
    check(!heardWithin(b, now), "a device that never held a grid says nothing");
    a.tell(true, 128.5, 12.0, now);
    check(heardWithin(b, now), "a held grid is announced at once");
    PeerGrid peer = b.current(now);
    check(peer.beats == 12.0 && peer.bpm == 128.5, "and arrives with its beats and tempo");
    PeerGrid published;
    check(peerGridCell().tryRead(published) && published.beats == 12.0, "the grid the take path reads is the heard one");
    check(b.current(now + kPeerGridFreshMicros + 1).beats == 0.0, "a silent peer's grid is forgotten");

    a.tell(true, 128.5, 12.0, now + 100000);
    check(!heardWithin(b, now), "an unchanged grid is not repeated within half a second");
    a.tell(true, 128.5, 12.0, now + GridShare::kRepeatMicros);
    check(heardWithin(b, now), "and is repeated after it");

    now += 1000000;
    a.tell(false, 128.5, 0.0, now);
    check(heardWithin(b, now) && b.current(now).beats == 0.0, "letting go of the grid is said and clears it at once");

    uint8_t junk[kGridNoticeBytes] = { 'A', 'L', 'G', 'R', 1, 1 };
    sendRaw((uint16_t)(base + 1), junk, sizeof junk);
    sendRaw((uint16_t)(base + 1), "_asdp_v", 7);
    heardWithin(b, now);
    check(b.current(now).beats == 0.0, "a datagram that is not a sound grid is ignored");

    GridShare own;
    check(own.open((uint16_t)(base + 2)), "a third end opens");
    own.sendOnlyTo(here, (uint16_t)(base + 2));
    own.tell(true, 100.0, 4.0, now);
    heardWithin(own, now);
    check(own.current(now).beats == 0.0, "a device does not adopt its own announcement");

    std::printf("%s grid share: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

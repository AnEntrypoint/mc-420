#include "../../src/control/remote_control.h"
#include "../../src/control/remote_midi.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int kListenPort = 44461;
constexpr const char* kToken = "witness-token";
int g_failures = 0;

void check(bool ok, const char* label) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) g_failures++;
}

int openClient() {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    timeval tv{0, 200000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

std::string exchange(aloop::RemoteControl& rc, int fd, const std::string& datagram) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(kListenPort);
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    sendto(fd, datagram.data(), datagram.size(), 0, (const sockaddr*)&to, sizeof to);
    rc.poll();
    char buf[256];
    const ssize_t n = recv(fd, buf, sizeof buf, 0);
    return n > 0 ? std::string(buf, (size_t)n) : std::string();
}

std::vector<uint8_t> drainQueue() { return aloop::remoteMidiQueue().drain(); }

}

int main() {
    aloop::RemoteControl rc;
    rc.start(kListenPort, kToken);
    const int fd = openClient();

    std::string reply = exchange(rc, fd, "MIDI:witness-token:90 3C 7F");
    check(reply == "OK 3", "note-on datagram accepted, reply OK 3");
    check(drainQueue() == std::vector<uint8_t>({0x90, 0x3C, 0x7F}), "note-on bytes reach the MIDI queue unchanged");

    reply = exchange(rc, fd, "MIDI:witness-token:80 3C 00 90 40 7F");
    check(reply == "OK 6", "two messages in one datagram accepted, reply OK 6");
    check(drainQueue() == std::vector<uint8_t>({0x80, 0x3C, 0x00, 0x90, 0x40, 0x7F}), "two messages keep their order");

    reply = exchange(rc, fd, "MIDI:wrong-token:90 3C 7F");
    check(reply.empty(), "wrong token gets no reply");
    check(drainQueue().empty(), "wrong token queues nothing");

    reply = exchange(rc, fd, "MIDI:witness-tokenX:90 3C 7F");
    check(reply.empty() && drainQueue().empty(), "token prefix with trailing text is rejected");

    reply = exchange(rc, fd, "MIDI:witness-token:90 3G");
    check(reply == "ERR hex" && drainQueue().empty(), "non-hex byte: ERR hex, nothing queued");

    reply = exchange(rc, fd, "MIDI:witness-token:40 3C 7F");
    check(reply == "ERR status" && drainQueue().empty(), "data byte first: ERR status, nothing queued");

    reply = exchange(rc, fd, "MIDI:witness-token:");
    check(reply == "ERR empty" && drainQueue().empty(), "no bytes: ERR empty");

    std::string tooMany = "MIDI:witness-token:";
    for (int i = 0; i < 129; i++) tooMany += (i ? " 90" : "90");
    reply = exchange(rc, fd, tooMany);
    check(reply == "ERR size" && drainQueue().empty(), "129 bytes: ERR size, nothing queued");

    std::string atLimit = "MIDI:witness-token:";
    for (int i = 0; i < 128; i++) atLimit += (i ? " 90" : "90");
    reply = exchange(rc, fd, atLimit);
    check(reply == "OK 128" && drainQueue().size() == 128, "128 bytes (the limit) accepted");

    close(fd);
    rc.stop();
    std::printf("%s: %d check(s) failed\n", g_failures ? "FAIL" : "PASS", g_failures);
    return g_failures ? 1 : 0;
}

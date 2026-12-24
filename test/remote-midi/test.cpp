#include "../../src/control/remote_control.h"
#include "../../src/control/remote_midi.h"
#include "../../src/control/control_loop.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <time.h>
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

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

std::string sendAndWait(int fd, const std::string& datagram) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(kListenPort);
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    sendto(fd, datagram.data(), datagram.size(), 0, (const sockaddr*)&to, sizeof to);
    char buf[256];
    const ssize_t n = recv(fd, buf, sizeof buf, 0);
    return n > 0 ? std::string(buf, (size_t)n) : std::string();
}

constexpr int64_t kControlTickMicros = 200000;
constexpr int kTimedPresses = 40;
constexpr int64_t kWorstAnswerMicros = 20000;

}

int main() {
    aloop::RemoteControl rc;
    std::string token;
    int restarts = 0;
    rc.start(kListenPort, [&token] { return token; }, [&restarts] { restarts++; });
    const int fd = openClient();

    std::string reply = exchange(rc, fd, "MIDI::90 3C 7F");
    check(reply.empty() && drainQueue().empty(), "while the device has no token, an empty one opens nothing");
    token = "older-token";
    check(exchange(rc, fd, "MIDI:older-token:90 3C 7F") == "OK 3" && drainQueue().size() == 3, "the token of the moment is accepted");
    token = kToken;
    check(exchange(rc, fd, "MIDI:older-token:90 3C 7F").empty() && drainQueue().empty(), "a replaced token stops working at once");

    reply = exchange(rc, fd, "MIDI:witness-token:90 3C 7F");
    check(reply == "OK 3", "note-on datagram accepted, reply OK 3");
    check(drainQueue() == std::vector<uint8_t>({0x90, 0x3C, 0x7F}), "note-on bytes reach the MIDI queue unchanged");

    reply = exchange(rc, fd, "MIDI:witness-token:80 3C 00 90 40 7F");
    check(reply == "OK 6", "two messages in one datagram accepted, reply OK 6");
    check(drainQueue() == std::vector<uint8_t>({0x80, 0x3C, 0x00, 0x90, 0x40, 0x7F}), "two messages keep their order");

    exchange(rc, fd, "REBOOT:wrong-token");
    check(restarts == 0, "a restart needs the token");
    exchange(rc, fd, "REBOOT:witness-token");
    check(restarts == 1, "a restart with the token is asked for once");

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

    {
        aloop::ControlLoop control(kControlTickMicros);
        std::atomic<bool> running{true};
        control.onReadable(rc.fd(), [&rc] { rc.poll(); });
        std::thread loop([&] { control.runWhile(running); });
        int answered = 0;
        size_t queued = 0;
        int64_t worst = 0, total = 0;
        for (int i = 0; i < kTimedPresses; i++) {
            std::this_thread::sleep_for(std::chrono::microseconds(7000 + (i * 37813) % 190000));
            const int64_t sent = monotonicMicros();
            const std::string answer = sendAndWait(fd, "MIDI:witness-token:90 3C 7F");
            const int64_t took = monotonicMicros() - sent;
            if (answer == "OK 3") {
                answered++;
                worst = std::max(worst, took);
                total += took;
            }
            queued += drainQueue().size();
        }
        running.store(false);
        loop.join();
        char label[200];
        snprintf(label, sizeof label, "remote MIDI on the event-driven control loop: %d of %d answered, mean %lld us, worst %lld us (the control tick is %lld us)",
                 answered, kTimedPresses, answered ? (long long)(total / answered) : -1LL, (long long)worst, (long long)kControlTickMicros);
        check(answered == kTimedPresses && queued == (size_t)kTimedPresses * 3 && worst < kWorstAnswerMicros, label);
    }

    close(fd);
    rc.stop();
    std::printf("%s: %d check(s) failed\n", g_failures ? "FAIL" : "PASS", g_failures);
    return g_failures ? 1 : 0;
}

#include "../../src/control/telemetry.h"
#include "../../src/control/control_loop.h"
#include "../../src/control/midi.h"
#include "../../src/control/midi_clock.h"
#include "../../src/dsp/audio_thread.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <time.h>
#include <vector>

namespace aloop {
MidiStats midiStats() { return {}; }
BleMidiStatus bleMidiStatus() { return {}; }
MidiClockStats midiClockStats() { return {}; }
AudioThread::Telemetry AudioThread::snapshotTelemetry() const { return {}; }
}

namespace {

constexpr int kPort = 44451;
constexpr int64_t kControlTickMicros = 200000;
constexpr int64_t kRunMicros = 6200000;
constexpr int64_t kWorstAnswerMicros = 20000;
constexpr int64_t kSameWriteMicros = 100000;
constexpr int kQueryBurst = 5;

int failures = 0;
void check(bool ok, const char* label) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) failures++;
}

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

bool looksLikeStatus(const std::string& reply) {
    return reply.size() > 100 && reply.front() == '{' && reply.back() == '}' && reply.find("\"link\":{") != std::string::npos;
}

std::string receive(int fd) {
    static char buf[16384];
    const ssize_t n = recv(fd, buf, sizeof buf, 0);
    return n > 0 ? std::string(buf, (size_t)n) : std::string();
}

}

int main() {
    char tmpl[] = "/tmp/telemetry-query-XXXXXX";
    const std::string runDir = mkdtemp(tmpl);
    const std::string statusPath = runDir + "/status.json";

    const int watch = inotify_init1(IN_CLOEXEC);
    inotify_add_watch(watch, runDir.c_str(), IN_MODIFY);
    std::vector<int64_t> statusWrites;
    std::atomic<bool> watching{true};
    std::thread watcher([&] {
        alignas(inotify_event) char events[4096];
        while (watching.load()) {
            pollfd p{watch, POLLIN, 0};
            if (poll(&p, 1, 50) <= 0) continue;
            const ssize_t got = read(watch, events, sizeof events);
            const int64_t at = monotonicMicros();
            for (ssize_t off = 0; off + (ssize_t)sizeof(inotify_event) <= got;) {
                const inotify_event* e = (const inotify_event*)(events + off);
                if (e->len && !strcmp(e->name, "status.json") && (statusWrites.empty() || at - statusWrites.back() > kSameWriteMicros))
                    statusWrites.push_back(at);
                off += (ssize_t)(sizeof(inotify_event) + e->len);
            }
        }
    });

    aloop::Telemetry telem;
    telem.start(kPort, nullptr, runDir);
    aloop::ControlLoop control(kControlTickMicros);
    control.onTick([&telem](uint64_t) { telem.refreshStatusFile(); });
    control.onReadable(telem.queryFd(), [&telem] { telem.answerQueries(); });
    std::atomic<bool> running{true};
    const int64_t began = monotonicMicros();
    std::thread loop([&] { control.runWhile(running); });

    const int client = socket(AF_INET, SOCK_DGRAM, 0);
    timeval tv{0, 300000};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(kPort);
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);

    int asked = 0, answered = 0, wellFormed = 0;
    int64_t worst = 0, total = 0;
    while (monotonicMicros() - began < kRunMicros - 400000) {
        std::this_thread::sleep_for(std::chrono::microseconds(23000 + (asked * 41077) % 150000));
        const int64_t sent = monotonicMicros();
        sendto(client, "?", 1, 0, (const sockaddr*)&to, sizeof to);
        asked++;
        const std::string reply = receive(client);
        const int64_t took = monotonicMicros() - sent;
        if (reply.empty()) continue;
        answered++;
        wellFormed += looksLikeStatus(reply);
        worst = std::max(worst, took);
        total += took;
    }
    for (int i = 0; i < kQueryBurst; i++) sendto(client, "?", 1, 0, (const sockaddr*)&to, sizeof to);
    int burstAnswered = 0;
    for (int i = 0; i < kQueryBurst; i++) burstAnswered += !receive(client).empty();
    while (monotonicMicros() - began < kRunMicros) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    running.store(false);
    loop.join();
    const int64_t ran = monotonicMicros() - began;
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    watching.store(false);
    watcher.join();
    telem.stop();
    close(client);

    char label[256];
    snprintf(label, sizeof label, "each query answered when it arrives: %d of %d, %d well formed, mean %lld us, worst %lld us (the control tick is %lld us)",
             answered, asked, wellFormed, answered ? (long long)(total / answered) : -1LL, (long long)worst, (long long)kControlTickMicros);
    check(asked > 20 && answered == asked && wellFormed == answered && worst < kWorstAnswerMicros, label);

    snprintf(label, sizeof label, "a burst of %d queries in one wake: %d answered", kQueryBurst, burstAnswered);
    check(burstAnswered == kQueryBurst, label);

    int64_t closest = INT64_MAX;
    for (size_t i = 1; i < statusWrites.size(); i++) closest = std::min(closest, statusWrites[i] - statusWrites[i - 1]);
    const int allowed = (int)(ran / 1000000) + 1;
    snprintf(label, sizeof label, "status.json written %zu times in %.1f s (at most %d), closest two %.3f s apart",
             statusWrites.size(), ran * 1e-6, allowed, statusWrites.size() > 1 ? closest * 1e-6 : 0.0);
    check(statusWrites.size() >= (size_t)allowed - 2 && statusWrites.size() <= (size_t)allowed && (statusWrites.size() < 2 || closest > 900000), label);

    FILE* f = fopen(statusPath.c_str(), "r");
    std::string written;
    if (f) {
        char buf[16384];
        const size_t n = fread(buf, 1, sizeof buf, f);
        written.assign(buf, n);
        fclose(f);
    }
    check(looksLikeStatus(written), "status.json holds one status object");

    const std::string cleanup = "rm -rf " + runDir;
    if (system(cleanup.c_str()) != 0) return 2;
    printf("telemetry-query: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

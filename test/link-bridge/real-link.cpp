#include "link/link_bridge.h"

#include <poll.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <thread>

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

bool readable(int fd) {
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, 0) == 1 && (p.revents & POLLIN);
}

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
}

int main() {
    aloop::LinkBridge bridge;
    check(bridge.wakeFd() >= 0, "the bridge owns a wake fd before Link starts");
    bridge.start(48000.0, true);
    bridge.applyPending();
    bridge.controlTick();
    check(bridge.beatNow().valid, "Ableton Link 3.1.3 runs behind the bridge");

    std::thread midi([&bridge] { bridge.imposeTempo(93.0); });
    midi.join();
    check(readable(bridge.wakeFd()), "imposeTempo wakes the control loop");
    const aloop::LinkSnapshot published = bridge.audioRead();
    check(std::fabs(published.bpm - 93.0) < 1e-6 && published.weOwnTempo, "the snapshot reads 93 bpm as imposeTempo returns");
    bridge.applyPending();
    check(!readable(bridge.wakeFd()), "applyPending drains the wake fd");
    check(std::fabs(bridge.beatNow().bpm - 93.0) < 1e-6, "Link's session tempo is 93 bpm once applied");

    const int before = bridge.audioRead().rebaseSeq;
    std::thread audio([&bridge] { bridge.requestPhaseImpose(0.0, monotonicMicros(), 4.0); });
    audio.join();
    check(readable(bridge.wakeFd()), "requestPhaseImpose wakes the control loop");
    bridge.applyPending();
    check(bridge.audioRead().rebaseSeq == before + 1, "the phase impose is applied on that wake");
    const double beat = bridge.beatNow().beat;
    const double phase = beat - 4.0 * std::floor(beat / 4.0);
    check(phase >= 0.0 && phase < 0.1, "Link's phase in a 4-beat quantum starts again from the imposed beat 0");

    bridge.stop();
    std::printf("%s\n", failures == 0 ? "real-link: PASS" : "real-link: FAIL");
    return failures == 0 ? 0 : 1;
}

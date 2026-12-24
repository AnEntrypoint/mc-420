#include "link/link_bridge.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <initializer_list>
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
void theClockReadsAnAskedGridBeforeItIsApplied(aloop::LinkBridge& bridge) {
    const int clockFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    bridge.wakeOnANewGrid(clockFd);
    for (const double loopBeats : {1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0}) {
        bridge.imposeTempo(80.0 + loopBeats);
        bridge.applyPending();
        const int before = bridge.audioRead().rebaseSeq;
        const int64_t top = monotonicMicros() - 3000;
        std::thread audio([&bridge, top, loopBeats] { bridge.requestPhaseImpose(0.0, top, loopBeats); });
        audio.join();
        const aloop::LinkSnapshot asked = bridge.clockRead();
        const bool woken = readable(clockFd);
        uint64_t count = 0;
        const bool drained = read(clockFd, &count, sizeof count) == (ssize_t)sizeof count;
        const bool audioWaits = bridge.audioRead().rebaseSeq == before;
        bridge.applyPending();
        const aloop::LinkSnapshot applied = bridge.clockRead();
        const double askedBeatThen = asked.beat + (double)(applied.captureMicros - asked.captureMicros) * 1e-6 * asked.bpm / 60.0;
        const double apart = std::remainder(applied.beat - askedBeatThen, loopBeats);
        std::printf("%.0f-beat loop: the asked and the applied grid are %.6f beats apart\n", loopBeats, apart);
        check(woken && drained && audioWaits && asked.rebaseSeq == before + 1 && asked.playedLoopBeats == loopBeats, "the clock is woken and reads the asked grid before the control thread runs");
        check(applied.rebaseSeq == asked.rebaseSeq && std::fabs(applied.bpm - asked.bpm) < 1e-6 && std::fabs(apart) < 0.0005, "the applied grid is the asked one: the clock does not move when it takes over");
    }
    bridge.wakeOnANewGrid(-1);
    close(clockFd);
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

    theClockReadsAnAskedGridBeforeItIsApplied(bridge);
    bridge.stop();
    std::printf("%s\n", failures == 0 ? "real-link: PASS" : "real-link: FAIL");
    return failures == 0 ? 0 : 1;
}

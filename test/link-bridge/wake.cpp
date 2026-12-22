#include "control/control_loop.h"
#include "link/link_bridge.h"

#include <ableton/Link.hpp>

#include <poll.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace fake = ableton::fake;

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

bool near(double a, double b, double tolerance) { return std::fabs(a - b) < tolerance; }

void anImposeRequestedBeforeLinkStartsIsAppliedWhenItStarts(aloop::LinkBridge& bridge) {
    check(bridge.wakeFd() >= 0, "the bridge owns its wake fd from construction, before Link starts");
    check(!readable(bridge.wakeFd()), "the wake fd is quiet until there is work");
    bridge.requestPhaseImpose(0.0, fake::monotonicMicros(), 4.0);
    check(readable(bridge.wakeFd()), "a phase impose requested before Link starts makes the wake fd readable");
    bridge.applyPending();
    check(!readable(bridge.wakeFd()), "applyPending drains the wake fd even while Link is not started");
    bridge.start(48000.0, true);
    check(readable(bridge.wakeFd()), "starting Link wakes the control loop for the held impose");
    const int before = bridge.audioRead().rebaseSeq;
    bridge.applyPending();
    check(bridge.audioRead().rebaseSeq == before + 1, "the held phase impose is applied on that wake");
    check(!readable(bridge.wakeFd()), "the wake fd is drained after applying");
}

void aPhaseImposeFromTheAudioThreadWakesAndIsApplied(aloop::LinkBridge& bridge) {
    const int before = bridge.audioRead().rebaseSeq;
    const int64_t at = fake::monotonicMicros() + 30000;
    std::thread audio([&bridge, at] { bridge.requestPhaseImpose(0.0, at, 4.0); });
    audio.join();
    check(readable(bridge.wakeFd()), "requestPhaseImpose makes the wake fd readable at once");
    bridge.controlTick();
    check(bridge.audioRead().rebaseSeq == before + 1, "controlTick applies the requested phase impose");
    check(!readable(bridge.wakeFd()), "controlTick drains the wake fd");
    const fake::Timeline line = fake::sessionTimeline();
    check(near(line.beatAt(at), 0.0, 1e-3), "the session's beat at the requested time is the requested beat 0");

    std::thread again([&bridge] {
        for (int i = 0; i < 3; i++) bridge.requestPhaseImpose(0.0, fake::monotonicMicros(), 4.0);
    });
    again.join();
    bridge.applyPending();
    check(bridge.audioRead().rebaseSeq == before + 2, "three requests before one wake apply once, as the latest");
    check(!readable(bridge.wakeFd()), "one applyPending drains every signal");
}

void aTempoImposeFromTheMidiThreadIsPublishedAtOnceAndCommittedByTheControlThread(aloop::LinkBridge& bridge) {
    const double sessionBefore = fake::sessionTempo();
    std::thread midi([&bridge] { bridge.imposeTempo(93.0); });
    midi.join();
    check(readable(bridge.wakeFd()), "imposeTempo makes the wake fd readable");
    check(near(fake::sessionTempo(), sessionBefore, 1e-9), "the MIDI thread does not commit the session");
    const aloop::LinkSnapshot published = bridge.audioRead();
    check(near(published.bpm, 93.0, 1e-9) && published.weOwnTempo, "the snapshot reads 93 bpm and our tempo authority as imposeTempo returns");
    check(near(bridge.beatNow().bpm, 93.0, 1e-9), "beatNow reads 93 bpm before the control thread applies it");
    const std::size_t commitsBefore = fake::commits().size();
    bridge.applyPending();
    check(near(fake::sessionTempo(), 93.0, 1e-9), "applyPending commits 93 bpm to the session");
    const std::vector<fake::Commit> commits = fake::commits();
    check(commits.size() == commitsBefore + 1 && commits.back().thread == std::this_thread::get_id(),
          "the one commit comes from the thread that applies pending work");
    check(!readable(bridge.wakeFd()), "the wake fd is drained");
}

struct DelayStats {
    double minMs = 0.0;
    double meanMs = 0.0;
    double maxMs = 0.0;
};

DelayStats imposeDelays(aloop::LinkBridge& bridge, bool wakeRegistered, int samples) {
    aloop::ControlLoop control(200000);
    control.onTick([&bridge](uint64_t) { bridge.controlTick(); });
    if (wakeRegistered) control.onReadable(bridge.wakeFd(), [&bridge] { bridge.applyPending(); });
    std::atomic<bool> running{true};
    std::thread loop([&] { control.runWhile(running); });
    std::vector<double> delaysMs;
    uint32_t lcg = 12345u;
    for (int i = 0; i < samples; i++) {
        lcg = lcg * 1664525u + 1013904223u;
        std::this_thread::sleep_for(std::chrono::microseconds(20000 + (lcg >> 8) % 200000));
        const int before = bridge.audioRead().rebaseSeq;
        const int64_t requested = fake::monotonicMicros();
        bridge.requestPhaseImpose(0.0, requested, 4.0);
        int64_t now = requested;
        while (bridge.audioRead().rebaseSeq == before && now - requested < 1000000) {
            std::this_thread::yield();
            now = fake::monotonicMicros();
        }
        delaysMs.push_back((double)(now - requested) / 1000.0);
    }
    running.store(false);
    loop.join();
    DelayStats stats;
    stats.minMs = *std::min_element(delaysMs.begin(), delaysMs.end());
    stats.maxMs = *std::max_element(delaysMs.begin(), delaysMs.end());
    for (double d : delaysMs) stats.meanMs += d / (double)delaysMs.size();
    return stats;
}

void measureImposeDelay(aloop::LinkBridge& bridge) {
    const int samples = 16;
    const DelayStats tickOnly = imposeDelays(bridge, false, samples);
    const DelayStats woken = imposeDelays(bridge, true, samples);
    std::printf("impose delay, 200 ms tick only:   min %.3f mean %.3f max %.3f ms over %d requests\n",
                tickOnly.minMs, tickOnly.meanMs, tickOnly.maxMs, samples);
    std::printf("impose delay, wake fd registered: min %.3f mean %.3f max %.3f ms over %d requests\n",
                woken.minMs, woken.meanMs, woken.maxMs, samples);
    check(tickOnly.meanMs > 20.0, "without the wake fd an impose waits for the 200 ms tick");
    check(woken.maxMs < 5.0, "with the wake fd every impose reaches the published snapshot within 5 ms");
}
}

int main(int argc, char** argv) {
    const bool measure = argc > 1 && std::strcmp(argv[1], "--measure-delay") == 0;
    aloop::LinkBridge bridge;
    anImposeRequestedBeforeLinkStartsIsAppliedWhenItStarts(bridge);
    aPhaseImposeFromTheAudioThreadWakesAndIsApplied(bridge);
    aTempoImposeFromTheMidiThreadIsPublishedAtOnceAndCommittedByTheControlThread(bridge);
    if (measure) measureImposeDelay(bridge);
    bridge.stop();
    std::printf("%s\n", failures == 0 ? "wake: PASS" : "wake: FAIL");
    return failures == 0 ? 0 : 1;
}

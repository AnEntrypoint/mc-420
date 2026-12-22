#include "link/link_bridge.h"

#include <ableton/Link.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>

namespace fake = ableton::fake;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

void aDelayedSteeringCommitNeverRevertsAnImposedTempo(aloop::LinkBridge& bridge) {
    const std::thread::id controlThread = std::this_thread::get_id();
    bridge.imposeTempo(100.0);
    for (int tick = 0; tick < 3; tick++) bridge.controlTick();
    check(near(fake::sessionTempo(), 100.0), "an imposed 100 bpm reaches the session");

    const aloop::LinkBridge::BeatNow linkNow = bridge.beatNow();
    const double halfABeatAway = std::fmod(linkNow.beat + 64.5, 4.0);
    bridge.publishLoopPhase(fake::monotonicMicros(), halfABeatAway, 4.0);

    fake::holdNextCommitOnThisThread();
    std::thread midi([&bridge] {
        if (fake::waitUntilCommitHeld(2000000)) bridge.imposeTempo(90.0);
        fake::releaseHeldCommit();
    });
    bridge.controlTick();
    midi.join();
    check(fake::world().heldCommits.load() == 1 && fake::world().heldCommitsTimedOut.load() == 0,
          "the steering commit was held between its capture and its commit while the MIDI thread imposed 90 bpm");
    const double publishedAfterHeldCommit = bridge.audioRead().bpm;
    check(near(publishedAfterHeldCommit, 90.0), "the snapshot published after the held commit reads 90 bpm");

    bridge.controlTick();
    check(near(fake::sessionTempo(), 90.0), "the session tempo is 90 bpm after the next tick");

    const std::vector<fake::Commit> commits = fake::commits();
    bool sawNinety = false;
    bool revertedAfterNinety = false;
    bool everyCommitOnControlThread = true;
    for (const fake::Commit& c : commits) {
        if (near(c.tempo, 90.0)) sawNinety = true;
        else if (sawNinety) revertedAfterNinety = true;
        if (c.thread != controlThread) everyCommitOnControlThread = false;
    }
    check(sawNinety && !revertedAfterNinety, "no session commit after the first 90 bpm commit carries another tempo");
    check(everyCommitOnControlThread, "every session commit comes from the control thread");
    std::printf("session commits: %zu\n", commits.size());
}

void aPeerChangeReimposesTheOwnedTempo(aloop::LinkBridge& bridge) {
    fake::setPeers(1);
    fake::peerSetsTempo(120.0);
    bridge.controlTick();
    check(near(fake::sessionTempo(), 120.0), "a joining peer's 120 bpm stands until the peer count settles");
    bridge.controlTick();
    check(near(fake::sessionTempo(), 90.0), "the owned 90 bpm is imposed again once the peer count has settled for two ticks");
    check(near(bridge.audioRead().bpm, 90.0) && bridge.audioRead().weOwnTempo, "the snapshot reads the owned 90 bpm");
    fake::setPeers(0);
    bridge.controlTick();
    bridge.controlTick();
}

bool phaseAgrees(double beat, double quantumBeats, int64_t phaseMicroBeats) {
    const double phase = std::fmod(beat, quantumBeats);
    const double difference = phase * 1e6 - (double)phaseMicroBeats;
    return difference > -0.5 && difference < 1.5;
}

void readersNeverSeeATornSnapshotAgainstPairedPublishes(aloop::LinkBridge& bridge) {
    bridge.publishLoopPhase(0, 0.0, 0.0);
    fake::advanceLinkClockOnEveryRead(997);
    std::atomic<bool> running{true};
    std::atomic<long> reads{0};
    std::atomic<long> torn{0};
    std::atomic<long> imposes{0};
    long ticks = 0;

    auto reader = [&] {
        while (running.load(std::memory_order_relaxed)) {
            const aloop::LinkSnapshot s = bridge.audioRead();
            reads.fetch_add(1, std::memory_order_relaxed);
            if (!s.phaseValid) continue;
            const bool consistent = phaseAgrees(s.beat, aloop::kLinkPhaseQuantumBeats, s.beatPhaseMicroBeats)
                && phaseAgrees(s.beat, s.loopQuantumBeats, s.loopPhaseMicroBeats)
                && s.quantumMicroBeats == (int64_t)(aloop::kLinkPhaseQuantumBeats * 1e6)
                && (near(s.bpm, 90.0) || near(s.bpm, 100.0) || near(s.bpm, 140.0));
            if (consistent) continue;
            if (torn.fetch_add(1) == 0)
                std::printf("torn: bpm %.3f beat %.6f beatPhase %lld loopPhase %lld over %.1f captured %lld\n",
                            s.bpm, s.beat, (long long)s.beatPhaseMicroBeats, (long long)s.loopPhaseMicroBeats,
                            s.loopQuantumBeats, (long long)s.captureMicros);
        }
    };
    std::thread audio(reader);
    std::thread clock(reader);
    std::thread midi([&] {
        long k = 0;
        while (running.load(std::memory_order_relaxed)) {
            bridge.imposeTempo((k++ & 1) ? 140.0 : 100.0);
            imposes.fetch_add(1, std::memory_order_relaxed);
        }
    });
    const int64_t until = fake::monotonicMicros() + 1500000;
    while (fake::monotonicMicros() < until) {
        bridge.controlTick();
        ticks++;
    }
    running.store(false);
    audio.join();
    clock.join();
    midi.join();
    fake::advanceLinkClockOnEveryRead(0);
    std::printf("reads %ld, ticks %ld, imposes %ld (each impose and each tick publishes), torn %ld\n",
                reads.load(), ticks, imposes.load(), torn.load());
    check(reads.load() > 1000 && ticks > 100 && imposes.load() > 100, "readers and both publishers ran concurrently");
    check(torn.load() == 0, "no reader saw a snapshot mixing two publishes");
}
}

int main() {
    aloop::LinkBridge bridge;
    bridge.start(48000.0, true);
    aDelayedSteeringCommitNeverRevertsAnImposedTempo(bridge);
    aPeerChangeReimposesTheOwnedTempo(bridge);
    readersNeverSeeATornSnapshotAgainstPairedPublishes(bridge);
    bridge.stop();
    std::printf("%s\n", failures == 0 ? "single-writer: PASS" : "single-writer: FAIL");
    return failures == 0 ? 0 : 1;
}

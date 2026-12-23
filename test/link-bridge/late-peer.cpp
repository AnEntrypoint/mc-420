#include "link/link_bridge.h"

#include <ableton/Link.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

constexpr double kOurBpm = 98.4;
constexpr double kPeerBpm = 133.0;
constexpr double kLargestStepMicros = 200.0;

void run(aloop::LinkBridge& bridge, int ticks) {
    for (int i = 0; i < ticks; i++) {
        bridge.controlTick();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

bool until(aloop::LinkBridge& bridge, const std::function<bool()>& reached) {
    for (int i = 0; i < 75 && !reached(); i++) run(bridge, 1);
    return reached();
}

struct Witness {
    const aloop::LinkBridge& bridge;
    aloop::LinkBridge::BeatNow first;
    double worstMicros = 0.0;
    bool tempoMoved = false;

    explicit Witness(const aloop::LinkBridge& b) : bridge(b), first(b.beatNow()) {}

    void look() {
        const auto now = bridge.beatNow();
        const double expected = first.beat + (double)(now.nowMicros - first.nowMicros) * first.bpm / 60e6;
        worstMicros = std::fmax(worstMicros, std::fabs(now.beat - expected) * 60e6 / first.bpm);
        tempoMoved = tempoMoved || std::fabs(now.bpm - first.bpm) > 1e-9 || std::fabs(bridge.audioRead().bpm - first.bpm) > 1e-9;
    }

    bool held(const char* when) const {
        std::printf("%s: largest step of our beat %.1f us, tempo %s\n", when, worstMicros, tempoMoved ? "moved" : "held");
        return !tempoMoved && worstMicros < kLargestStepMicros;
    }
};
}

int main() {
    aloop::LinkBridge bridge;
    bridge.start(48000.0, true);
    check(bridge.audioRead().phaseValid || (bridge.controlTick(), bridge.audioRead().phaseValid), "the local session runs before any network is joined");

    auto peer = std::make_unique<ableton::Link>(kPeerBpm);
    peer->enable(true);
    run(bridge, 15);

    bridge.joinNetwork(true);
    check(until(bridge, [&] { return bridge.beatNow().peerCount == 1; }), "a peer on this host is found");
    run(bridge, 3);
    check(std::fabs(bridge.beatNow().bpm - kPeerBpm) < 0.01, "with no loops we adopt the running session");
    bridge.joinNetwork(false);
    check(until(bridge, [&] { return bridge.beatNow().peerCount == 0; }), "leaving the network leaves no peer counted");

    bridge.imposeTempo(kOurBpm);
    bridge.requestPhaseImpose(0.0, bridge.audioRead().captureMicros, 4.0);
    bridge.applyPending();
    run(bridge, 3);
    check(std::fabs(peer->captureAppSessionState().tempo() - kPeerBpm) < 0.01, "a first loop recorded off the network does not reach the peer");

    Witness witness(bridge);
    bool watching = true;
    std::thread watcher([&] {
        while (__atomic_load_n(&watching, __ATOMIC_ACQUIRE)) {
            witness.look();
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    const auto peerAgrees = [&] {
        const auto state = peer->captureAppSessionState();
        const auto now = peer->clock().micros();
        const auto ours = bridge.beatNow();
        const double oursNow = ours.beat + (double)(now.count() - ours.nowMicros) * ours.bpm / 60e6;
        const double apart = std::remainder(state.phaseAtTime(now, aloop::kLinkQuantum) - oursNow, aloop::kLinkQuantum);
        return bridge.beatNow().peerCount == 1 && std::fabs(state.tempo() - kOurBpm) < 0.01 && std::fabs(apart) * 60.0 / kOurBpm < 0.005;
    };
    for (int join = 0; join < 3; join++) {
        bridge.joinNetwork(true);
        check(until(bridge, peerAgrees), "a session that was running before we joined takes our tempo and phase");
        run(bridge, 12);
        bridge.joinNetwork(false);
        check(until(bridge, [&] { return bridge.beatNow().peerCount == 0; }), "Wi-Fi lost: the peer is gone");
        run(bridge, 3);
        peer->enable(false);
        peer = std::make_unique<ableton::Link>(kPeerBpm);
        peer->enable(true);
        run(bridge, 5);
    }
    __atomic_store_n(&watching, false, __ATOMIC_RELEASE);
    watcher.join();
    check(witness.held("three late joins and three losses with loops playing"), "our tempo and beat never moved");

    peer.reset();
    bridge.stop();
    std::printf("%s\n", failures == 0 ? "late-peer: PASS" : "late-peer: FAIL");
    return failures == 0 ? 0 : 1;
}

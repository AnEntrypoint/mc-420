#include "link/link_bridge.h"
#include "link/link_network.h"
#include "link/peer_meeting.h"

#include <ableton/Link.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace fake = ableton::fake;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

void linkJoinsOnlyANetworkThatIsReady() {
    using aloop::LinkMembership;
    using aloop::ReachableNetworks;
    const ReachableNetworks nothing{};
    const ReachableNetworks unrouted{1, false, false};
    const ReachableNetworks wifi{1, false, true};
    const ReachableNetworks otherWifi{2, false, true};
    const ReachableNetworks wireOnly{0, true, true};

    LinkMembership m(60);
    check(!m.poll(nothing, 0) && !m.poll(unrouted, 5), "no address, or an address without a multicast route, is not joined");
    check(m.poll(wifi, 6), "Wi-Fi with an address and a route is joined at the next poll");
    check(m.poll(nothing, 7), "one poll without an address is a flap, not a loss");
    check(!m.poll(nothing, 8), "two polls without an address leave the network");
    check(m.poll(wifi, 9), "an address that returns is joined again");
    check(!m.poll(otherWifi, 10) && m.poll(otherWifi, 11), "a new Wi-Fi address leaves once and joins with fresh sockets");

    LinkMembership wired(60);
    check(!wired.poll(wireOnly, 59) && wired.poll(wireOnly, 60), "another interface is used only after the time kept for Wi-Fi");
    check(!wired.poll(wifi, 61) && wired.poll(wifi, 62), "Wi-Fi that arrives on a wired session gets fresh sockets");
}

struct Drift {
    double beat;
    double bpm;
    int64_t at;

    explicit Drift(const aloop::LinkBridge& bridge) {
        const auto now = bridge.beatNow();
        beat = now.beat;
        bpm = now.bpm;
        at = now.nowMicros;
    }
    bool continuesIn(const aloop::LinkBridge& bridge) const {
        const auto now = bridge.beatNow();
        const double expected = beat + (double)(now.nowMicros - at) * bpm / 60e6;
        return std::fabs(now.bpm - bpm) < 1e-9 && std::fabs(now.beat - expected) < 1e-4
            && std::fabs(bridge.audioRead().bpm - bpm) < 1e-9;
    }
};

void peerSessionTakesOverLink(double bpm, double beat) {
    fake::setPeers(1);
    fake::World& w = fake::world();
    {
        const std::lock_guard<std::mutex> guard(w.lock);
        w.timeline = fake::Timeline{bpm, beat, fake::linkClockMicros()};
    }
}

bool ticksKeep(aloop::LinkBridge& bridge, const Drift& before, int ticks) {
    bool kept = true;
    for (int i = 0; i < ticks; i++) {
        bridge.controlTick();
        kept = kept && before.continuesIn(bridge);
    }
    return kept;
}

void peersLeave(aloop::LinkBridge& bridge) {
    fake::setPeers(0);
    bridge.controlTick();
}

void withoutLoopsTheSessionOfAPeerIsAdopted(aloop::LinkBridge& bridge) {
    peerSessionTakesOverLink(133.0, 7.25);
    bridge.controlTick();
    check(std::fabs(bridge.beatNow().bpm - 133.0) < 1e-9 && std::fabs(fake::sessionTempo() - 133.0) < 1e-9,
          "with no loops a peer's session is adopted and not changed");
    peersLeave(bridge);
}

void withLoopsALatePeerFollowsUs(aloop::LinkBridge& bridge) {
    bridge.imposeTempo(98.4);
    bridge.requestPhaseImpose(0.0, fake::monotonicMicros(), 4.0);
    bridge.controlTick();
    const Drift ours(bridge);
    peerSessionTakesOverLink(133.0, 7.25);
    check(ours.continuesIn(bridge), "readers keep our line before the control thread has seen the peer");
    check(ticksKeep(bridge, ours, 20), "tempo and beat never move while a late peer arrives");
    check(std::fabs(fake::sessionTempo() - 98.4) < 1e-9, "the peer's session is told our tempo");
    check(std::fabs(std::remainder(fake::sessionTimeline().beatAt(fake::linkClockMicros()) - bridge.beatNow().beat, 16.0)) < 1e-3,
          "the peer's session is told our phase");
    fake::peerSetsTempo(110.0);
    bridge.controlTick();
    check(std::fabs(bridge.beatNow().bpm - 110.0) < 1e-9, "a tempo the peer turns later is followed, as before");
    fake::peerSetsTempo(98.4);
    bridge.controlTick();
    const Drift again(bridge);
    fake::setPeers(0);
    check(ticksKeep(bridge, again, 5), "a leaving peer moves nothing");
}

void twoOwnersKeepTheirOwnLoops(aloop::LinkBridge& bridge) {
    const Drift ours(bridge);
    peerSessionTakesOverLink(133.0, 7.25);
    ticksKeep(bridge, ours, 3);
    fake::peerSetsTempo(133.0);
    const std::size_t commitsBefore = fake::commits().size();
    check(ticksKeep(bridge, ours, 30), "a peer that insists on its own tempo never moves our loops or clock");
    check(fake::commits().size() == commitsBefore, "two owners do not take turns rewriting the session");
    fake::peerSetsTempo(ours.bpm);
    peersLeave(bridge);
    check(ours.continuesIn(bridge), "our line is unchanged when the other owner leaves");
    bridge.resetTempoAuthority();
}
}

int main() {
    linkJoinsOnlyANetworkThatIsReady();
    aloop::LinkBridge bridge;
    bridge.start(48000.0, true);
    withoutLoopsTheSessionOfAPeerIsAdopted(bridge);
    withLoopsALatePeerFollowsUs(bridge);
    twoOwnersKeepTheirOwnLoops(bridge);
    bridge.stop();
    std::printf("%s\n", failures == 0 ? "membership: PASS" : "membership: FAIL");
    return failures == 0 ? 0 : 1;
}

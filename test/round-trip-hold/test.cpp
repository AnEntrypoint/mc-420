#include "../../src/dsp/round_trip_hold.h"

#include <cstdio>
#include <random>

namespace {

constexpr int kWindow = 750;
constexpr int kRing = 128;
constexpr int kPeriod = 64;
int failures = 0;

void check(bool ok, const char* what, double value) {
    std::printf("%s  %s (%.1f)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++failures;
}

struct Card {
    aloop::RoundTripHold hold{kWindow, aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0), aloop::RoundTripHold::landingFrames(kRing, kPeriod, 0)};
    std::mt19937 random{7};
    std::uniform_real_distribution<double> packets{-40.0, 40.0};
    double level;
    double starvesBelow = 0.0;
    double gapWhenStarved = 20.0;
    bool holds = true;
    double swing = 14.0;
    double swingSeconds = 4.3;
    long blocks = 0;

    explicit Card(double startLevel) : level(startLevel) {
        hold.streamsStarted(aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0), aloop::RoundTripHold::landingFrames(kRing, kPeriod, 0));
    }

    void block() {
        if (level < starvesBelow) level += gapWhenStarved;
        if (holds) level += (double)hold.nextMove(true);
        const double seen = swing * std::sin(6.283185307179586 * (double)blocks++ / (swingSeconds * kWindow));
        hold.observe(level + seen + packets(random));
    }

    void seconds(double s) {
        for (int i = 0; i < (int)(s * kWindow); ++i) block();
    }
};

}

int main() {
    const double held = aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0);
    const double landing = aloop::RoundTripHold::landingFrames(kRing, kPeriod, 0);
    check(landing == 140.0, "two periods of 64 frames land at 140", landing);

    double lowest = 999.0, highest = 0.0, sumBefore = 0.0, sumAfter = 0.0;
    int starts = 0;
    for (double start = 110.0; start <= 233.0; start += 1.0) {
        Card card(start);
        card.seconds(20);
        lowest = std::min(lowest, card.level);
        highest = std::max(highest, card.level);
        if (start >= 115.0 && start <= 172.0) {
            sumBefore += start;
            sumAfter += card.level;
            ++starts;
        }
    }
    check(lowest >= landing - 2.0, "every start from 110 to 233 is there within 20 s, none lower", lowest);
    check(highest <= landing + 9.0, "and none higher", highest);
    check(sumAfter <= sumBefore, "over the starts of 2026-12-23, 115 to 172, the delay does not grow on average", (sumAfter - sumBefore) / starts);

    Card stalled(landing);
    stalled.seconds(20);
    check(stalled.hold.droppedFrames() == 0 && stalled.hold.addedFrames() == 0, "a start that is right is left alone", (double)stalled.hold.droppedFrames());
    stalled.level += 125.0;
    stalled.seconds(10);
    check(stalled.level <= 180.0, "a 125-frame silent gap is taken back within 10 s", stalled.level);
    stalled.seconds(60);
    check(std::fabs(stalled.level - landing) <= 4.0, "it stops where it started", stalled.level);
    check(stalled.hold.silentGaps() == 1, "the gap is counted once", (double)stalled.hold.silentGaps());
    check(std::fabs(stalled.hold.silentGapFrames() - 125.0) < 8.0, "its length is known", stalled.hold.silentGapFrames());

    for (const double seconds : {2.0, 3.5, 4.3, 6.0}) {
        Card swinging(landing);
        swinging.swingSeconds = seconds;
        swinging.seconds(3600);
        check(swinging.hold.silentGaps() == 0 && swinging.hold.droppedFrames() == 0 && swinging.hold.addedFrames() == 0, "an hour of the driver's reading swing is no gap", (double)swinging.hold.silentGaps());
    }

    Card small(landing);
    small.seconds(30);
    small.level += 24.0;
    small.seconds(20);
    check(small.hold.silentGaps() == 1 && std::fabs(small.level - landing) <= 10.0, "a 24-frame gap inside the swing is found and taken back", small.level);

    Card unheld(landing);

    unheld.holds = false;
    unheld.level += 125.0;
    unheld.seconds(600);
    check(unheld.level > landing + 100.0, "without the hold the delay stays for good", unheld.level);

    Card jam(landing);
    jam.seconds(8);
    double worst = 0.0;
    for (int minute = 0; minute < 240; ++minute) {
        jam.level += 20.0 + 10.0 * (minute % 8);
        jam.seconds(16);
        worst = std::max(worst, jam.level);
        jam.seconds(44);
    }
    check(worst <= 180.0, "four hours with a stall a minute never pile up", worst);

    Card high(233.0);
    high.seconds(14);
    check(high.level <= held + 8.0, "a start that already stalled comes down", high.level);

    Card low(121.0);
    low.seconds(600);
    check(std::fabs(low.level - landing) <= 9.0 && low.hold.silentGaps() == 0, "a thin start is filled up, and that is no gap", low.level);
    low.level += 60.0;
    low.seconds(20);
    check(std::fabs(low.level - landing) <= 9.0, "a stall on it is taken back to the same place", low.level);

    double slowest = 999.0;
    for (const double start : {104.0, 105.0, 106.0}) for (int phase = 0; phase < 16; ++phase) {
        Card thin(start);
        thin.blocks = (long)(phase / 16.0 * thin.swingSeconds * kWindow);
        thin.seconds(1);
        slowest = std::min(slowest, thin.level);
        thin.seconds(19);
        check(std::fabs(thin.level - landing) <= 10.0 && thin.hold.silentGaps() == 0, "a very thin start ends where the others do", thin.level);
    }
    check(slowest >= 115.0, "a start at 104 to 106 frames, as on 2026-12-24, is out of danger within a second", slowest);

    Card full(121.0);
    full.hold.streamsStarted(176, 140);
    int refusedMoves = 0;
    for (int i = 0; i < 20 * kWindow; ++i) refusedMoves += full.hold.nextMove(false) != 0, full.hold.observe(121.0);
    check(refusedMoves == 0, "nothing is added while the ring has no room for it", refusedMoves);

    Card chosen(150.0);
    chosen.hold.streamsStarted(150, 150);
    chosen.seconds(30);
    check(std::fabs(chosen.level - 150.0) <= 6.0, "a level set by hand is kept to", chosen.level);

    Card dry(landing);
    dry.seconds(20);
    dry.hold.streamBroke();
    dry.seconds(6);
    dry.hold.streamBroke();
    check(dry.hold.target() == landing + 16.0, "xruns at the target raise it by a step each", dry.hold.target());
    dry.hold.streamBroke();
    check(dry.hold.target() == landing + 16.0, "a broken stream counts once", dry.hold.target());
    dry.seconds(700);
    check(dry.hold.target() < held, "ten calm minutes try a step lower", dry.hold.target());

    Card burst(118.0);
    burst.seconds(8);
    for (int minute = 0; minute < 60; ++minute) {
        for (int gap = 0; gap < 4; ++gap) {
            burst.level += 40.0;
            burst.seconds(2);
        }
        burst.seconds(52);
    }
    check(burst.level <= 170.0, "an hour of 8 s stall bursts a minute gives no ground", burst.level);

    Card fragile(118.0);
    fragile.starvesBelow = 150.0;
    fragile.seconds(1800);
    const uint64_t fragileGaps = fragile.hold.silentGaps();
    fragile.seconds(3600);
    check(fragile.level >= 150.0 && fragile.level <= held + 8.0, "a start too low to keep gives way", fragile.level);
    check(fragile.hold.silentGaps() - fragileGaps <= 6, "and then rests", (double)(fragile.hold.silentGaps() - fragileGaps));

    Card deep(205.0);
    deep.starvesBelow = 190.0;
    deep.seconds(300);
    const uint64_t settled = deep.hold.silentGaps();
    deep.seconds(4 * 3600);
    check(deep.hold.silentGaps() - settled <= 12, "a card that needs more is left alone but for a few tries in 4 h", (double)(deep.hold.silentGaps() - settled));
    check(deep.level <= 213.0, "and stays where it started", deep.level);

    Card broken(170.0);
    broken.seconds(5);
    broken.level = 234.0;
    broken.hold.streamBroke();
    broken.seconds(16);
    check(broken.level <= held + 8.0 && broken.hold.silentGaps() == 0, "an xrun's refill comes down and is not a silent gap", broken.level);

    std::printf("round-trip-hold: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

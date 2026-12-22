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
    aloop::RoundTripHold hold{kWindow, aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0)};
    std::mt19937 random{7};
    std::uniform_real_distribution<double> packets{-40.0, 40.0};
    double level;
    double starvesBelow = 0.0;
    double gapWhenStarved = 20.0;
    bool holds = true;

    explicit Card(double startLevel) : level(startLevel) {
        hold.streamsStarted(aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0));
    }

    void block() {
        if (level < starvesBelow) level += gapWhenStarved;
        if (holds && hold.dropsFrame()) level -= 1.0;
        hold.observe(level + packets(random));
    }

    void seconds(double s) {
        for (int i = 0; i < (int)(s * kWindow); ++i) block();
    }
};

}

int main() {
    const double held = aloop::RoundTripHold::heldFrames(kRing, kPeriod, 0);

    Card stalled(170.0);
    stalled.seconds(20);
    check(stalled.hold.droppedFrames() == 0, "a steady start loses no frame", (double)stalled.hold.droppedFrames());
    stalled.level += 125.0;
    stalled.seconds(6);
    check(stalled.level <= held + 8.0, "a 125-frame silent gap is taken back within 6 s", stalled.level);
    stalled.seconds(60);
    check(stalled.level >= held - 4.0, "it stops at the held level", stalled.level);
    check(stalled.hold.silentGaps() == 1, "the gap is counted once", (double)stalled.hold.silentGaps());
    check(std::fabs(stalled.hold.silentGapFrames() - 125.0) < 8.0, "its length is known", stalled.hold.silentGapFrames());

    Card unheld(170.0);
    unheld.holds = false;
    unheld.level += 125.0;
    unheld.seconds(600);
    check(unheld.level > held + 100.0, "without the hold the delay stays for good", unheld.level);

    Card jam(170.0);
    double worst = 0.0;
    for (int minute = 0; minute < 240; ++minute) {
        jam.level += 20.0 + 10.0 * (minute % 8);
        jam.seconds(8);
        worst = std::max(worst, jam.level);
        jam.seconds(52);
    }
    check(worst <= held + 8.0, "four hours with a stall a minute never pile up", worst);

    Card high(233.0);
    high.seconds(10);
    check(high.level <= held + 8.0, "a start that already stalled comes down", high.level);

    Card low(121.0);
    low.seconds(600);
    check(low.level == 121.0, "a lower delay is left alone", low.level);

    Card deep(205.0);
    deep.starvesBelow = 190.0;
    deep.seconds(600);
    const uint64_t settled = deep.hold.silentGaps();
    deep.seconds(4 * 3600);
    check(deep.hold.silentGaps() - settled <= 20, "a card that needs more is left alone but for a few tries in 4 h", (double)(deep.hold.silentGaps() - settled));
    check(deep.level <= 213.0, "and stays where it started", deep.level);

    Card broken(170.0);
    broken.seconds(5);
    broken.level = 234.0;
    broken.hold.streamBroke();
    broken.seconds(10);
    check(broken.level <= held + 8.0 && broken.hold.silentGaps() == 0, "an xrun's refill comes down and is not a silent gap", broken.level);

    std::printf("round-trip-hold: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

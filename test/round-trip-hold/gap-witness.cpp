#include "../../src/dsp/gap_witness.h"
#include "../../src/dsp/round_trip_hold.h"

#include <cmath>
#include <cstdio>

namespace {

constexpr int kWindow = 750;
constexpr double kPeriodMicros = 64e6 / 48000.0;
int failures = 0;

void check(bool ok, const char* what, double value) {
    std::printf("%s  %s (%.1f)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) ++failures;
}

struct Streams {
    aloop::RoundTripHold hold{kWindow, 176, 140};
    aloop::GapWitness witness{kWindow};
    aloop::GapReport last;
    double now = 0.0;
    double level;
    uint64_t samples = 0;

    explicit Streams(double startLevel) : level(startLevel) {}

    void block(double lateMicros = 0.0, double workMicros = 60.0, int queued = 40) {
        now += kPeriodMicros + lateMicros;
        const uint64_t before = hold.silentGaps();
        level += (double)hold.nextMove(true);
        hold.observe(level);
        witness.block(now, workMicros, queued, level);
        samples += 64;
        if (hold.silentGaps() > before) last = witness.report(samples);
    }

    void seconds(double n) {
        for (int i = 0; i < (int)(n * kWindow); i++) block();
    }
};

}

int main() {
    Streams late(140.0);
    late.seconds(20);
    check(late.last.atSample == 0, "nothing is reported without a gap", (double)late.last.atSample);
    late.block(2100.0, 2200.0, 3);
    late.level += 50.0;
    late.seconds(6);
    check(late.hold.silentGaps() == 1, "one gap is counted", (double)late.hold.silentGaps());
    check(std::fabs(late.last.delayBefore - 140.0) < 0.5, "it names the delay the streams ran at before", late.last.delayBefore);
    check(late.last.lowestQueueFrames == 3, "the emptiest queue before a write", late.last.lowestQueueFrames);
    check(std::abs(late.last.longestIntervalUs - 3433) <= 1, "the longest time between two writes", late.last.longestIntervalUs);
    check(late.last.workInItUs == 2200, "and how much of it was our own work", late.last.workInItUs);
    check(late.last.secondsAfterStart >= 20 && late.last.secondsAfterStart <= 26, "and the age of the streams", late.last.secondsAfterStart);

    Streams card(118.0);
    card.seconds(20);
    card.level += 50.0;
    card.seconds(6);
    check(card.hold.silentGaps() == 1 && card.last.longestIntervalUs <= (int)kPeriodMicros + 1, "a gap the card makes shows no late block", card.last.longestIntervalUs);

    aloop::GapWitness old(kWindow);
    old.block(1000.0, 5.0, 9, 100.0);
    old.block(9000.0, 7000.0, 1, 100.0);
    for (int i = 0; i < 7 * kWindow; i++) old.block(9000.0 + kPeriodMicros * (i + 1), 60.0, 40, 160.0);
    check(old.report(1).lowestQueueFrames == 40 && old.report(1).longestIntervalUs < 1400, "a stall more than six seconds back is forgotten", old.report(1).longestIntervalUs);
    aloop::GapWitness counting(kWindow);
    double at = 0.0;
    for (int i = 0; i < 61 * kWindow; i++) counting.block(at += i % 10000 == 5000 ? 2008.0 : i == 7000 ? 3500.0 : kPeriodMicros, 60.0, i == 7000 ? 2 : 40, 140.0);
    const aloop::LateBlocks& late2 = counting.late();
    check(late2.longerThan[1] == 6 && late2.longerThan[2] == 1 && late2.longerThan[4] == 1 && late2.longerThan[5] == 0, "late blocks are counted by how late they are", late2.longerThan[1]);
    check(late2.lowestQueueOfTheMinute == 2 && late2.lastMicros == 3500 && late2.lastSeconds == 9, "with the emptiest queue of the minute and the last long one", late2.lowestQueueOfTheMinute);

    old.streamsStarted();
    old.block(9e9, 60.0, 40, 160.0);
    check(old.report(1).longestIntervalUs == 0, "a restart is not a late block", old.report(1).longestIntervalUs);

    std::printf("%s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

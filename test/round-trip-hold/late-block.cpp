#include "../../src/dsp/round_trip_hold.h"

#include <algorithm>
#include <cstdio>

namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr int kPacket = 6;
constexpr int kSeconds = 30;
constexpr double kBeyondTheQueue = 102.5;
constexpr double kMeasuredGapDepth = 115.2;
constexpr double kMeasuredGapLateMicros = 244.0;

struct Outcome {
    double depth = 0.0;
    bool gap = false;
};

Outcome play(double startDepth, double lateMicros, bool lands) {
    aloop::RoundTripHold hold(kRate / kBlock, aloop::RoundTripHold::heldFrames(2 * kBlock, kBlock, 0), aloop::RoundTripHold::landingFrames(2 * kBlock, kBlock, 0));
    double depth = startDepth;
    const int blocks = kSeconds * kRate / kBlock;
    for (int b = 0; b < blocks; b++) {
        const bool roomForOneMore = depth - kBeyondTheQueue + kBlock + 1 <= 2 * kBlock;
        if (lands) depth += hold.nextMove(roomForOneMore);
        hold.observe(depth);
    }
    const double queue = depth - kBeyondTheQueue;
    const double lateFrames = lateMicros * 1e-6 * kRate;
    const double leftWhenItComes = queue - lateFrames;
    return {depth, leftWhenItComes < kPacket};
}

double withstands(double startDepth, bool lands) {
    double late = 0.0;
    while (!play(startDepth, late + 10.0, lands).gap) late += 10.0;
    return late;
}

}

int main() {
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
        if (!ok) failures++;
    };
    check(play(kMeasuredGapDepth, kMeasuredGapLateMicros, false).gap, "the gap of 2026-12-23 happens in the model: 115 frames, a block 0.24 ms late");
    constexpr double kNominalMicros = 1e6 * kBlock / kRate, kTwoClocksMicros = 2008.0, kRecordedMicros = 1577.0;
    double lowestLanding = 1e9;
    for (double start = 110.0; start <= 233.0; start += 1.0) lowestLanding = std::min(lowestLanding, play(start, 0.0, true).depth);
    const double needed = kMeasuredGapDepth + (kTwoClocksMicros - kRecordedMicros) * 1e-6 * kRate;
    std::printf("a read 2.008 ms after the one before, as the two clocks bring it about once a minute, needs %.1f frames; the lowest start lands at %.1f; nominal %.0f us\n", needed, lowestLanding, kNominalMicros);
    check(lowestLanding >= needed, "no start lands where the two clocks alone empty the queue");
    std::printf("depth at the start, frames | as started: withstands a block late by | landed at | withstands\n");
    double least = 1e9;
    for (const double start : {115.2, 125.0, 137.0, 140.0, 150.0, 160.0, 172.0}) {
        const double landed = withstands(start, true);
        least = std::min(least, landed);
        std::printf("%26.0f | %36.2f ms | %9.0f | %.2f ms\n", start, withstands(start, false) / 1000.0, play(start, 0.0, true).depth, landed / 1000.0);
    }
    check(least >= 480.0, "every start withstands a block 0.48 ms late, twice the one of 2026-12-23");
    std::printf("late-block: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

#include "caught_moves.h"

#include <cstdio>
#include <functional>
#include <map>

using namespace aloop;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

constexpr double kBpm = 120.0;
constexpr int64_t kTickMicros = 1000;
constexpr double kBeatsPerTick = kBpm / 60e6 * kTickMicros;

struct Rig {
    CaughtMoves<16> moves;
    std::map<int, float> dial;
    double phrase = 4.0;
    double offset = 0.0;
    bool plays = true;
    int64_t now = 5000000;
    int64_t servedAt = 0;
    int serves = 0;
    float largestStep = 0.0f;

    double beat() const { return (double)now * kBpm / 60e6 + offset; }
    void put(int lane, float v) {
        largestStep = std::max(largestStep, std::fabs(v - dial[lane]));
        dial[lane] = v;
    }
    void serve() {
        serves++;
        servedAt = now;
        moves.standsAt(beat(), kBpm, now, phrase, plays);
        moves.replay([this](int lane, float v) { put(lane, v); return true; });
    }
    void tick() {
        now += kTickMicros;
        const unsigned ms = moves.msUntilNextChange();
        if (ms != UINT_MAX && now - servedAt >= (int64_t)ms * 1000) serve();
        else if (now - servedAt >= 100000) serve();
    }
    void run(double beats, const std::function<void(double)>& each = [](double) {}) {
        const int64_t from = now;
        while ((double)(now - from) * kBpm / 60e6 < beats - 1e-9) { tick(); each((double)(now - from) * kBpm / 60e6); }
    }
    void turn(int lane, float v) {
        const float before = dial[lane];
        dial[lane] = v;
        moves.turned(lane, before, v, now);
    }
    void sweep(int lane, float from, float to, double beats) {
        int last = -1;
        run(beats, [&](double at) {
            const int raw = (int)std::lround((from + (to - from) * at / beats) * 127.0);
            if (raw != last) turn(lane, (float)raw / 127.0f);
            last = raw;
        });
    }
};

void aMoveIsCaughtAndRepeats() {
    Rig r;
    r.phrase = 8.0;
    r.serve();
    r.sweep(3, 0.0f, 1.0f, 4.2);
    r.run(3.8);
    check(r.moves.count() == 1 && r.moves.lengthBeats(3) == 8.0, "a move over a bar is caught for the eight-beat phrase, with nothing armed");
    double worst = 0.0;
    r.largestStep = 0.0f;
    r.run(4.2, [&](double at) { if (at > 0.02) worst = std::max(worst, std::fabs((double)r.dial[3] - at / 4.2)); });
    std::printf("     replay: worst distance %.4f of the dial from the hand's move\n", worst);
    check(worst < 0.03, "the next pass follows the hand's move");
    r.run(1.0);
    check(std::fabs(r.dial[3] - 1.0f) < 0.001f, "after the move the dial rests where it was let go");
}

void theReplayIsSmootherThanTheSteps() {
    Rig r;
    r.serve();
    r.sweep(0, 0.2f, 0.8f, 4.2);
    r.phrase = 8.0;
    r.run(4.0);
    r.largestStep = 0.0f;
    r.run(3.5);
    std::printf("     replay: largest step %.5f of the dial, a seven-bit step is %.5f\n", r.largestStep, 1.0 / 127.0);
    check(r.largestStep > 0.0f && r.largestStep < 1.0f / 127.0f, "a slow move comes back in finer steps than the knob sent");
}

void aSlowTurnHasNoStairs() {
    Rig r;
    r.phrase = 16.0;
    r.serve();
    r.sweep(0, 0.30f, 0.46f, 12.0);
    r.run(4.1);
    r.largestStep = 0.0f;
    r.run(11.0);
    std::printf("     slow turn: largest step %.5f of the dial\n", r.largestStep);
    check(r.moves.count() == 1 && r.largestStep > 0.0f && r.largestStep < 0.002f, "twenty knob steps over twelve beats come back as one glide");
}

void aQuickTurnOnlySets() {
    Rig r;
    r.serve();
    r.sweep(1, 0.0f, 0.6f, 0.4);
    r.run(16.0);
    check(r.moves.count() == 0 && std::fabs(r.dial[1] - 0.6f) < 0.01f, "a quick turn one way sets the dial and nothing repeats");
    check(!r.moves.canUndo(), "and leaves no undo step");
    r.sweep(1, 0.6f, 0.9f, 0.25);
    r.sweep(1, 0.9f, 0.6f, 0.25);
    r.run(1.5);
    check(r.moves.count() == 1, "a quick turn there and back is a move and repeats");
    r.sweep(1, r.dial[1], 0.2f, 3.0);
    r.run(6.0);
    check(r.moves.count() == 0 && std::fabs(r.dial[1] - 0.2f) < 0.01f, "less than a bar one way sets the dial and takes the old move off");
    r.sweep(1, 0.2f, 0.8f, 1.0);
    r.sweep(1, 0.8f, 0.4f, 1.0);
    r.run(6.0);
    check(r.moves.count() == 0 && std::fabs(r.dial[1] - 0.4f) < 0.01f, "so does a turn that comes only half the way back");
}

void grabbingTakesOver() {
    Rig r;
    r.serve();
    r.sweep(2, 0.0f, 1.0f, 4.2);
    r.run(2.5);
    check(r.moves.takeUndoable(), "a caught move is an undo step");
    const float held = r.dial[2];
    r.turn(2, held + 0.05f);
    const float hand = r.dial[2];
    bool fought = false;
    r.run(0.95, [&](double) { fought = fought || r.dial[2] != hand; });
    check(!fought, "the caught move never fights the hand");
    r.run(8.0);
    check(r.dial[2] == hand && !r.moves.repeats(2), "a short grab lets the move go and the dial stays with the hand");
    check(r.moves.takeUndoable(), "letting it go is an undo step");
    r.moves.undo([&](int lane, float v) { r.put(lane, v); });
    r.run(4.0);
    check(r.moves.repeats(2), "undo brings the move back");
    r.sweep(2, 1.0f, 0.5f, 4.2);
    r.run(6.0);
    check(r.moves.repeats(2), "a new move replaces the old one");
    float low = 1.0f;
    r.run(4.0, [&](double) { low = std::min(low, r.dial[2]); });
    check(low > 0.45f, "nothing of the old move is left");
}

void undoOfAFirstCatchPutsTheDialBack() {
    Rig r;
    r.dial[5] = 0.25f;
    r.serve();
    r.sweep(5, 0.25f, 0.9f, 4.2);
    r.run(3.0);
    r.moves.undo([&](int lane, float v) { r.put(lane, v); });
    r.run(8.0);
    check(r.moves.count() == 0 && r.dial[5] == 0.25f, "undo of a first catch puts the dial where it was before the move");
}

void aLongMoveGetsARoomThatHoldsIt() {
    Rig r;
    r.serve();
    r.sweep(4, 0.0f, 1.0f, 6.0);
    r.run(1.0);
    check(r.moves.lengthBeats(4) == 8.0, "six beats over a four-beat phrase repeat every eight");
    r.sweep(6, 0.0f, 1.0f, 4.2);
    r.run(1.0);
    check(r.moves.lengthBeats(6) == 4.0, "a move let go a little late still repeats every phrase");
    for (int k = 0; k < 50; k++) r.sweep(7, k % 2 ? 1.0f : 0.0f, k % 2 ? 0.0f : 1.0f, 4.0);
    r.run(1.0);
    check(r.moves.lengthBeats(7) == 128.0, "an endless move keeps its last 128 beats");
}

void freeingAndBack() {
    Rig r;
    r.serve();
    r.sweep(8, 0.0f, 1.0f, 4.2);
    r.sweep(9, 0.0f, 1.0f, 4.2);
    r.run(1.0);
    r.moves.beginFreeing();
    check(r.moves.freeAll() == 2 && r.moves.count() == 0, "one call lets all moves go");
    const float stands = r.dial[8];
    r.run(4.0);
    check(r.dial[8] == stands, "and the dials stay where they are");
    r.moves.restoreFreed();
    check(r.moves.count() == 2, "and all come back");
    r.moves.setAside();
    check(r.moves.count() == 0, "a clear takes the moves");
    r.moves.bringBack();
    check(r.moves.count() == 2, "and its undo returns them");
}

void withoutALoopNothingIsCaught() {
    Rig r;
    r.plays = false;
    r.serve();
    r.sweep(1, 0.0f, 1.0f, 3.0);
    r.run(4.0);
    check(r.moves.count() == 0 && r.moves.msUntilNextChange() == UINT_MAX, "without a playing loop nothing is caught and nobody is woken");
    r.plays = true;
    r.serve();
    r.sweep(1, 0.0f, 1.0f, 4.2);
    r.run(1.0);
    r.plays = false;
    r.serve();
    const float stands = r.dial[1];
    r.run(4.0);
    check(r.dial[1] == stands && r.moves.count() == 1, "stopped loops hold their moves still");
}

void aNewBeatOriginMovesNothing() {
    Rig r;
    r.serve();
    r.sweep(1, 0.0f, 1.0f, 4.2);
    r.run(2.5);
    const float before = r.dial[1];
    r.offset += 37.3;
    r.serve();
    check(std::fabs(r.dial[1] - before) < 0.03f, "a new beat origin leaves the move where the loop has it");
}

void aRestingMoveCostsNothing() {
    Rig r;
    r.phrase = 16.0;
    r.serve();
    r.sweep(1, 0.0f, 1.0f, 4.2);
    r.run(1.5);
    check(r.moves.msUntilNextChange() > 4500, "between two passes a caught move wakes nobody");
    r.run(10.5);
    check(r.moves.msUntilNextChange() == CaughtMoves<16>::kGlideMs, "while it moves it is served every 8 ms");
}
}

int main() {
    aMoveIsCaughtAndRepeats();
    theReplayIsSmootherThanTheSteps();
    aSlowTurnHasNoStairs();
    aQuickTurnOnlySets();
    grabbingTakesOver();
    undoOfAFirstCatchPutsTheDialBack();
    aLongMoveGetsARoomThatHoldsIt();
    freeingAndBack();
    withoutALoopNothingIsCaught();
    aNewBeatOriginMovesNothing();
    aRestingMoveCostsNothing();
    return failures ? 1 : 0;
}

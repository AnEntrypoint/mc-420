#include "../press-times/settled.h"
#define ALOOP_DESK_KEEPS_A_BEAT
#include "../automation/desk.h"

#include "apc_leds.h"

namespace {
Desk* playing = nullptr;
constexpr double kBpm = 120.0;
constexpr int kBeatMs = 500, kBarMs = 2000;
constexpr int kLightsWakeMs = 2000;
bool linkIsValid = true;
}

namespace aloop {
LinkBridge::BeatNow LinkBridge::beatNow() const {
    BeatNow b;
    b.valid = linkIsValid;
    b.bpm = kBpm;
    b.beat = (double)(playing->now - 20000000) * kBpm / 60e6;
    return b;
}
}

namespace {
alignas(LinkBridge) unsigned char aLink[sizeof(LinkBridge)];

struct Stage : Desk {
    Stage() {
        playing = this;
        link = reinterpret_cast<LinkBridge*>(aLink);
    }
    double beat() const { return (double)(now - 20000000) * kBpm / 60e6; }
    void untilBeat(double b) { while (beat() < b) step(); }
    void threeLoops() {
        for (int looper : { 0, 1, 2 }) record(looper, kBarMs);
        wait(kSettledMs);
        light(0);
        wait(kLightsWakeMs);
        light(0);
    }
    bool plays(int looper) const { return grid->looperPlaying(looper); }
    ApcLeds leds;
    uint8_t lit[128] = {};
    uint8_t light(int note) {
        const auto write = [this](int n, uint8_t velocity) { lit[n] = velocity; return true; };
        for (int i = 0; i < 100; i++) {
            step();
            leds.refresh(ms(), *grid, grid->liveEngaged(), write);
        }
        return lit[note];
    }
};

double barAfter(double beat) { return std::ceil(beat / 4.0) * 4.0; }

void severalLoopsTurnOnTheNextBar() {
    Stage d;
    d.threeLoops();
    d.tap(kApcLooperNote(2));
    d.wait(kSettledMs);
    check(d.plays(0) && d.plays(1) && !d.plays(2), "two loops play and one is silent");
    const bool whole = d.grid->quantAllBeats();
    d.untilBeat(barAfter(d.beat()) + 1.0);
    d.down(kApcQuantModePadNote);
    d.tap(kApcLooperNote(0));
    d.tap(kApcLooperNote(2));
    check(d.plays(0) && !d.plays(2), "under QUANT the pads change nothing yet");
    check(d.light(kApcLooperNote(0)) == kLedYellow && d.light(kApcLooperNote(2)) == kLedGreenBlink && d.light(kApcLooperNote(1)) == kLedGreen, "their lights show what will stop and what will start");
    d.up(kApcQuantModePadNote);
    const double bar = barAfter(d.beat());
    check(d.grid->landingWaits() && d.grid->quantAllBeats() == whole, "let go, they wait, and QUANT itself is as it was");
    d.untilBeat(bar - 0.06);
    check(d.plays(0) && !d.plays(2), "just before the bar nothing has changed");
    d.untilBeat(bar + 0.01);
    check(!d.plays(0) && d.plays(1) && d.plays(2), "on the bar both change together");
    check(!d.grid->landingWaits(), "and nothing waits any more");
}

void aSecondPressTakesItBack() {
    Stage d;
    d.threeLoops();
    d.down(kApcQuantModePadNote);
    d.tap(kApcLooperNote(0));
    d.tap(kApcLooperNote(0));
    d.up(kApcQuantModePadNote);
    check(!d.grid->landingWaits(), "a loop pressed twice is taken back");
    d.wait(2 * kBarMs);
    check(d.plays(0), "and plays on");
}

void anArrangementLandsToo() {
    Stage d;
    d.threeLoops();
    d.tap(0);
    d.wait(60);
    d.tap(0);
    d.wait(kSettledMs);
    d.tap(kApcLooperNote(0));
    d.tap(kApcLooperNote(1));
    d.wait(kSettledMs);
    check(!d.plays(0) && !d.plays(1) && d.plays(2), "one loop is left");
    d.untilBeat(barAfter(d.beat()) + 1.0);
    d.down(kApcQuantModePadNote);
    d.tap(0);
    d.tap(kApcLooperNote(2));
    check(d.light(0) == kLedGreenBlink, "the arrangement that will come blinks green");
    d.up(kApcQuantModePadNote);
    d.untilBeat(barAfter(d.beat()) + 0.01);
    check(d.plays(0) && d.plays(1) && !d.plays(2), "the arrangement lands on the bar, without the loop that was taken out of it");
}

void quantAloneStillSwitchesItself() {
    Stage d;
    d.threeLoops();
    const bool whole = d.grid->quantAllBeats();
    d.tap(kApcQuantModePadNote);
    check(d.grid->quantAllBeats() != whole, "QUANT tapped alone switches as before");
    check(!d.grid->landingWaits(), "and nothing waits");
}

void aBuildRunsDownAndEverythingLands() {
    Stage d;
    d.threeLoops();
    d.tap(kApcLooperNote(2));
    d.wait(kSettledMs);
    d.untilBeat(barAfter(d.beat()) + 0.5);
    const int shuffle = d.grid->shuffleMode();
    const double from = d.beat();
    d.down(kApcBtnBuild);
    d.wait(300);
    check(d.grid->buildLengthsAreOffered(), "BUILD held offers its lengths");
    d.tap(kApcBeatPadNotes[1]);
    d.up(kApcBtnBuild);
    d.wait(30);
    check(d.grid->buildRuns() && d.grid->shuffleMode() == shuffle, "the first length pad starts a build and is no metronome");
    const double end = std::floor(from / 4.0 + 0.5) * 4.0 + 16.0;
    check(d.ps.get(kBarsToTheDropParam) == std::ceil(d.grid->buildBarsLeft()), "and the screens are told");
    check(std::fabs(d.grid->buildBarsLeft() - (end - d.beat()) / 4.0) < 0.05, "it counts the bars that are left");
    d.down(kApcQuantModePadNote);
    d.tap(kApcLooperNote(1));
    d.tap(kApcLooperNote(2));
    d.up(kApcQuantModePadNote);
    d.untilBeat(end - 0.1);
    check(d.grid->buildRuns() && d.plays(1) && !d.plays(2), "what was chosen during it waits for the drop, not for the next bar");
    d.untilBeat(end + 0.03);
    check(d.ps.get(kBarsToTheDropParam) == 0.0f, "the screens hear that it is over");
    check(!d.grid->buildRuns() && !d.plays(1) && d.plays(2), "the build ends and everything lands at once");
}

void aPressEndsABuild() {
    Stage d;
    d.threeLoops();
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[3]);
    d.up(kApcBtnBuild);
    d.wait(3 * kBarMs);
    check(d.grid->buildRuns() && d.grid->buildBarsLeft() > 9.0, "a long build runs on by itself");
    d.tap(kApcBtnBuild);
    d.wait(30);
    check(!d.grid->buildRuns(), "a tap on BUILD drops at once");
}

void aLengthDuringABuildStartsItAgain() {
    Stage d;
    d.threeLoops();
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[1]);
    d.up(kApcBtnBuild);
    d.untilBeat(d.beat() + d.grid->buildBarsLeft() * 4.0 - 4.0);
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[1]);
    d.up(kApcBtnBuild);
    d.wait(30);
    check(d.grid->buildRuns() && d.grid->buildBarsLeft() > 3.4, "a length pressed again in the last bar puts the drop off");
}

void nothingToBuildOnBuildsNothing() {
    Stage d;
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[1]);
    d.up(kApcBtnBuild);
    d.wait(100);
    check(!d.grid->buildRuns(), "without a loop no build starts");
}

void withoutLinkTheLoopsGiveTheBeat() {
    Stage d;
    d.threeLoops();
    linkIsValid = false;
    d.untilPlace(0, 0.3);
    d.down(kApcQuantModePadNote);
    d.tap(kApcLooperNote(0));
    d.tap(kApcLooperNote(1));
    d.up(kApcQuantModePadNote);
    check(d.grid->landingWaits() && d.plays(0), "without Link the change waits for the bar of the loops themselves");
    d.untilPlace(0, 0.97);
    check(d.plays(0) && d.plays(1), "not yet just before it");
    d.untilPlace(0, 0.01);
    check(!d.plays(0) && !d.plays(1), "and then both");
    const double from = (double)d.now;
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[1]);
    d.up(kApcBtnBuild);
    d.wait(30);
    const double left = d.grid->buildBarsLeft();
    check(d.grid->buildRuns() && left > 3.4 && left <= 4.5, "a build runs on them too");
    while (d.grid->buildRuns() && d.now - from < 2e7) d.step();
    check(!d.grid->buildRuns() && std::min(d.place(0), 1.0 - d.place(0)) < 0.03, "and ends where they begin");
    linkIsValid = true;
}

void clearingForgetsThem() {
    Stage d;
    d.threeLoops();
    d.down(kApcBtnBuild);
    d.wait(300);
    d.tap(kApcBeatPadNotes[2]);
    d.up(kApcBtnBuild);
    d.wait(30);
    d.down(kApcQuantModePadNote);
    d.tap(kApcLooperNote(0));
    d.up(kApcQuantModePadNote);
    d.tap(kApcBtnStopAllNote);
    d.wait(100);
    check(!d.grid->landingWaits() && !d.grid->buildRuns(), "STOP ALL ends the build and forgets what waited");
}
}

int main() {
    severalLoopsTurnOnTheNextBar();
    aSecondPressTakesItBack();
    anArrangementLandsToo();
    quantAloneStillSwitchesItself();
    aBuildRunsDownAndEverythingLands();
    aPressEndsABuild();
    aLengthDuringABuildStartsItAgain();
    nothingToBuildOnBuildsNothing();
    withoutLinkTheLoopsGiveTheBeat();
    clearingForgetsThem();
    std::printf("%s\n", failures ? "landing: FAILED" : "landing: ALL PASSED");
    return failures ? 1 : 0;
}

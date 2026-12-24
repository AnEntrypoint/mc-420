#include "../../src/control/play_pads.h"
#include "../../src/control/second_tap.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace aloop;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

struct Desk {
    std::unique_ptr<NoteSequencer> sequencer = std::make_unique<NoteSequencer>();
    PlayPads pads;
    BeatTimeline timeline;
    long block = 0;
    int onsets = 0;
    std::vector<int> lanes;

    Desk() { pads.attach(sequencer.get()); }
    NoteTarget target(int) const { return NoteTarget::Pitched; }
    void noteOn(int, int, int) { onsets++; }
    void noteOff(int, int) {}
    double beat() const { return (double)block * 64.0 / 24000.0; }
    void run(double beats) {
        const double until = beat() + beats;
        while (beat() < until) {
            BeatSource src;
            src.haveLoop = true;
            src.loopJustCreated = block == 0;
            src.loopBeats = 16.0;
            src.loopPhaseBeats = std::fmod(beat(), 16.0);
            src.loopBeatsPerSample = 1.0 / 24000.0;
            sequencer->run(timeline.advance(src, 64), *this);
            block++;
            pads.follow([&](int lane, float) { lanes.push_back(lane); });
        }
    }
    void strike(int note) { pads.keyDown(note, 100, true); run(0.1); pads.keyUp(note); run(0.1); }
};

static void padsDriveTheSequencer() {
    Desk d;
    check(!d.pads.keyDown(60, 100, true), "in free play a key keeps its direct path");
    d.pads.pressMode();
    check(!d.pads.keyDown(60, 100, false), "a key with nothing to repeat keeps its direct path");
    d.pads.keyDown(60, 100, true);
    d.run(2.0);
    check(d.onsets >= 7 && d.onsets <= 9, "yellow repeats a held key on sixteenths");
    d.pads.pressMode();
    check(d.pads.keyUp(60), "a key released after a mode change still ends where it began");
    d.strike(62);
    d.pads.soundDialTurned(soundLane(SoundBank::Dub, 1), 0.7f);
    d.run(0.1);
    check(d.pads.hasPattern() && d.pads.modeLight() == PlayLight::Green, "green records keys and sound dials");

    d.pads.storeState(3);
    d.run(0.1);
    check(d.pads.statePattern(3).noteCount == 1 && d.pads.statePattern(3).pointCount == 1, "a stored state holds the pattern");
    d.strike(64);
    d.pads.storeState(4);
    d.pads.loadState(3);
    d.pads.storeState(5);
    d.run(0.1);
    check(d.pads.statePattern(4).noteCount == 2, "a store right before a switch keeps the pattern from before the switch");
    check(d.sequencer->publishedNotes() == 1 && d.pads.statePattern(5).noteCount == 1, "a switch brings back its pattern, and a store right after it stores that one");
    NotePattern live;
    d.pads.requestLivePattern();
    check(!d.pads.takeLivePattern(live), "the live pattern waits for the audio block");
    d.run(0.1);
    check(d.pads.takeLivePattern(live) && live.noteCount == 1 && !d.pads.takeLivePattern(live), "the live pattern can be read for a save");
    d.lanes.clear();
    d.run(16.0);
    check(d.lanes.size() == 1 && d.lanes[0] == soundLane(SoundBank::Dub, 1), "a recorded sound dial comes back once each pass");

    d.pads.stopPattern();
    d.run(0.1);
    check(d.pads.modeLight() == PlayLight::GreenBlink && d.pads.hasPattern(), "stop all keeps the pattern and blinks the light");
    d.pads.pressMode();
    d.run(0.1);
    check(d.pads.modeLight() == PlayLight::Green && d.pads.mode() == PlayMode::Sequence, "the next press starts it again in the same mode");

    for (int dial = 0; dial < kPlayDials; dial++) check(!d.pads.turnDial(dial, 0.9f), "dials stay on the sound until the parameters button");
    d.pads.pressParameters();
    bool reached = true;
    for (int dial = 0; dial < kPlayDials; dial++) {
        reached = reached && d.pads.turnDial(dial, 0.9f);
        d.run(0.01);
        reached = reached && d.sequencer->pattern().dial[kSequencePage][dial] == packUnit(0.9f);
    }
    check(reached, "each of the eight dials reaches its sequence parameter");
    check(d.pads.emptyPattern(), "the pattern is emptied at once");
    d.run(0.1);
    NotePattern defaults;
    resetPattern(defaults);
    check(!d.pads.hasPattern() && std::memcmp(d.sequencer->pattern().dial, defaults.dial, sizeof defaults.dial) == 0, "with its parameters back to their defaults");
    check(d.pads.hasClearedPattern() && d.pads.restoreClearedPattern(), "the cleared pattern is kept for undo");
    d.run(0.1);
    check(d.pads.hasPattern() && d.sequencer->publishedNotes() == 1 && !d.pads.hasClearedPattern(), "undo brings the cleared pattern back once");
    d.pads.emptyPattern();
    d.run(0.1);
    check(!d.pads.hasPattern(), "emptied again");
    check(!d.pads.emptyPattern() && d.pads.hasClearedPattern(), "emptying what is empty keeps the way back");
    d.pads.clearState(3);
    check(d.pads.statePattern(3).empty(), "clearing a stored state drops its pattern");
}

int main() {
    padsDriveTheSequencer();
    PlayControls c;
    const PatternView none, first{ true, false, 0.1f }, bar{ true, false, 4.1f }, between{ true, false, 5.1f }, stopped{ true, true, 0.1f };
    check(c.mode() == PlayMode::Free && c.modeLight(none) == PlayLight::Red, "starts red, free play");
    c.pressMode(false);
    check(c.mode() == PlayMode::Repeat && c.modeLight(none) == PlayLight::Yellow, "one press: yellow, note repeat and arp");
    c.pressMode(false);
    check(c.mode() == PlayMode::Sequence && c.modeLight(none) == PlayLight::Green, "two presses: green, sequence");
    check(c.pressMode(true) == PlayModePress::Resume && c.mode() == PlayMode::Sequence, "a press while the pattern is stopped starts it and keeps the mode");
    check(c.modeLight(stopped) == PlayLight::GreenBlink, "a stopped pattern blinks the mode light");
    c.pressMode(false);
    check(c.mode() == PlayMode::Free, "three presses: back to red");

    check(c.page(false) == kArpPage && c.page(true) == kSequencePage, "in free play the dials reach the pattern when there is one");
    c.pressParameters();
    check(c.dialsOnPage(), "one tap puts the dials on the page");
    check(c.parametersLight(none) == PlayLight::Yellow, "the page light is yellow");
    check(c.parametersLight(first) == PlayLight::Red && c.parametersLight(bar) == PlayLight::Green && c.parametersLight(between) == PlayLight::Yellow, "a running pattern shows its first beat red and each bar green");
    c.pressParameters();
    check(!c.dialsOnPage(), "the next takes them off");
    c.pressParameters();
    c.releaseDials();
    check(!c.dialsOnPage() && c.parametersLight(between) == PlayLight::Off, "a bank press takes the dials back");

    SecondTap pad;
    constexpr unsigned kSecond = SecondTap::kWithinMs;
    check(pad.press(100) == TapTurn::First && pad.press(100 + kSecond) == TapTurn::Second && pad.press(100 + 2 * kSecond) == TapTurn::TakesTheSecondBack && pad.press(100 + 3 * kSecond) == TapTurn::Second, "inside its time the second press is the second, and the third is a first one again");
    check(pad.press(101 + 4 * kSecond) == TapTurn::First, "later it is a first one");
    pad.forget();
    check(pad.press(200 + 4 * kSecond) == TapTurn::First, "a tap spoilt by something else counts for nothing");

    DeliberateDoubleTap drums;
    drums.press(0);
    drums.press(kPlayDoubleTapMs);
    check(!drums.due(2 * kPlayDoubleTapMs) && drums.due(2 * kPlayDoubleTapMs + 1) && !drums.due(2 * kPlayDoubleTapMs + 2), "two presses inside the window are a double tap, committed once the window passes after the second");
    drums.press(2000);
    drums.press(2001 + kPlayDoubleTapMs);
    check(!drums.due(3500), "a millisecond further apart they are not");
    drums.press(4000);
    drums.forget();
    drums.press(4100);
    check(!drums.due(5000), "a drum recorded between the presses cancels it");
    for (unsigned at : {6000u, 6150u, 6300u, 6450u}) drums.press(at);
    check(!drums.due(7000), "taps at 0/150/300/450 ms are no double tap");
    std::printf("play-mode: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

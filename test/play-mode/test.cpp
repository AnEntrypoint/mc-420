#include "../../src/control/play_mode.h"

#include <cstdio>

using namespace aloop;

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

int main() {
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
    check(c.pressParameters(1000) == ParametersPress::TogglePage && c.dialsOnPage(), "one tap puts the dials on the page");
    check(c.parametersLight(none) == PlayLight::Yellow, "the page light is yellow");
    check(c.parametersLight(first) == PlayLight::Red && c.parametersLight(bar) == PlayLight::Green && c.parametersLight(between) == PlayLight::Yellow, "a running pattern shows its first beat red and each bar green");
    check(c.pressParameters(1500) == ParametersPress::TogglePage && !c.dialsOnPage(), "a slow second tap takes them off");
    check(c.pressParameters(1700) == ParametersPress::Clear && !c.dialsOnPage() == false, "a quick second tap clears and leaves the dials as they were before the first");
    check(c.pressParameters(1900) == ParametersPress::TogglePage, "a third quick tap starts over");
    c.releaseDials();
    check(!c.dialsOnPage() && c.parametersLight(between) == PlayLight::Off, "a bank press takes the dials back");

    DoubleTap drums;
    check(!drums.press(0) && drums.press(400), "two presses within 400 ms are a double tap");
    check(!drums.press(500) && !drums.press(901), "401 ms apart they are not");
    drums.forget();
    check(!drums.press(1000), "a drum recorded between the presses cancels it");
    std::printf("play-mode: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

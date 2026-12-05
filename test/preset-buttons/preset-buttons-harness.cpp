#include "preset_buttons.h"

#include <cstdio>

namespace {

using aloop::PresetButtons;
using aloop::PresetLight;
using aloop::PresetRelease;
using aloop::kPresetClearHoldMs;
using aloop::kPresetDoubleTapMs;

static_assert(kPresetClearHoldMs > kPresetDoubleTapMs, "a double tap must not reach the hold threshold");

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

void oneTapStaysYellowWithoutKeep() {
    PresetButtons b;
    b.press(0, 0);
    expect(b.release(0, 0x5u) == PresetRelease::None, "one tap does not apply or keep");
    expect(b.light(0) == PresetLight::Yellow, "one tap turns the button yellow");
    expect(b.mask(0) == 0u, "one tap keeps no sample");
    b.press(0, kPresetDoubleTapMs + 100);
    b.release(0, 0x5u);
    expect(b.light(0) == PresetLight::Yellow, "a second tap after the window stays yellow");
    expect(b.mask(0) == 0u, "a second tap after the window keeps no sample");
}

void twoTapsInsideWindowKeepSample() {
    PresetButtons b;
    b.press(3, 1000);
    b.release(3, 0x6u);
    b.press(3, 1000 + kPresetDoubleTapMs);
    expect(b.release(3, 0x12u) == PresetRelease::None, "double tap keeps without applying");
    expect(b.light(3) == PresetLight::Green, "two taps inside the window turn the button green");
    expect(b.mask(3) == 0x12u, "two taps inside the window keep the current sample");
    b.press(3, 1000 + 2 * kPresetDoubleTapMs);
    expect(b.release(3, 0x1u) == PresetRelease::Apply, "a later single tap on green applies the kept sample");
    expect(b.mask(3) == 0x12u, "applying leaves the kept sample unchanged");
}

void tapsOutsideWindowDoNotKeep() {
    PresetButtons b;
    b.press(4, 0);
    b.release(4, 0x3u);
    b.press(4, kPresetDoubleTapMs + 1);
    b.release(4, 0x3u);
    expect(b.light(4) == PresetLight::Yellow, "taps just outside the window do not turn green");
    expect(b.mask(4) == 0u, "taps just outside the window keep nothing");
}

void releasedTapIsNeverAHold() {
    PresetButtons b;
    b.press(7, 0);
    b.release(7, 0x1u);
    b.pollHold(kPresetClearHoldMs + 500);
    expect(b.light(7) == PresetLight::Yellow, "a released tap never fires the hold");
}

void holdClearsFromYellowAndGreen() {
    PresetButtons b;
    b.press(5, 0);
    b.release(5, 0x7u);
    b.press(5, 5000);
    b.pollHold(5000 + kPresetClearHoldMs - 1);
    expect(b.light(5) == PresetLight::Yellow, "a hold just short of the threshold leaves yellow alone");
    b.pollHold(5000 + kPresetClearHoldMs);
    expect(b.light(5) == PresetLight::Off, "a hold clears a yellow button");
    expect(b.release(5, 0x1u) == PresetRelease::None, "release after a hold applies nothing");
    expect(b.light(5) == PresetLight::Off, "release after a hold leaves the button off");

    b.press(6, 0);
    b.release(6, 0x3u);
    b.press(6, 300);
    b.release(6, 0x9u);
    expect(b.light(6) == PresetLight::Green && b.mask(6) == 0x9u, "setup: button is green with a kept sample");
    b.press(6, 10000);
    b.pollHold(10000 + kPresetClearHoldMs - 1);
    expect(b.light(6) == PresetLight::Green, "a hold just short of the threshold leaves green alone");
    b.pollHold(10000 + kPresetClearHoldMs);
    expect(b.light(6) == PresetLight::Off && b.mask(6) == 0u, "a hold clears a green button and its sample");
    expect(b.release(6, 0x1u) == PresetRelease::None, "release after a green hold applies nothing");
}

}

int main() {
    oneTapStaysYellowWithoutKeep();
    twoTapsInsideWindowKeepSample();
    tapsOutsideWindowDoNotKeep();
    releasedTapIsNeverAHold();
    holdClearsFromYellowAndGreen();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

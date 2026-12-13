#include "preset_buttons.h"

#include <cstdio>

namespace {

using aloop::PresetButtons;
using aloop::PresetLedColor;
using aloop::PresetLight;
using aloop::PresetRelease;
using aloop::kPresetClearHoldMs;
using aloop::kPresetDoubleTapMs;
using aloop::presetLedColor;

static_assert(kPresetClearHoldMs > kPresetDoubleTapMs, "a double tap must not reach the hold threshold");

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

void storeDrum(PresetButtons& b, int p, int drum, unsigned at) {
    b.press(p, at);
    b.release(p, 0u, -1);
    b.press(p, at + 100);
    b.release(p, 0u, drum);
    b.commitDrumStore(p);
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

void ledReadsRedForStoredAndYellowForSingleTap() {
    expect(presetLedColor(PresetLight::Off) == PresetLedColor::Off, "an empty button is dark");
    expect(presetLedColor(PresetLight::Yellow) == PresetLedColor::Yellow, "a single tap reads yellow");
    expect(presetLedColor(PresetLight::Green) == PresetLedColor::Red, "a stored button reads red");
}

void doubleTapWithDrumHeldStoresDrumAndReadsRed() {
    PresetButtons b;
    b.press(1, 0);
    b.release(1, 0x3u, 7);
    b.press(1, 100);
    expect(b.release(1, 0x3u, 7) == PresetRelease::StoreDrum, "double tap with a drum held asks for a drum store");
    expect(b.pendingDrum(1) == 7, "the pending store names the held drum");
    expect(b.light(1) == PresetLight::Yellow, "the button stays yellow until the copy is confirmed");
    b.commitDrumStore(1);
    expect(b.drum(1) == 7 && b.pendingDrum(1) == -1, "a confirmed store keeps the drum");
    expect(presetLedColor(b.light(1)) == PresetLedColor::Red, "a stored drum reads red");
    expect(b.mask(1) == 0u, "a stored drum keeps no looper set");
}

void doubleTapWithoutDrumStoresMaskAndReadsRed() {
    PresetButtons b;
    b.press(2, 0);
    b.release(2, 0x12u, -1);
    b.press(2, 200);
    expect(b.release(2, 0x12u, -1) == PresetRelease::None, "double tap with no drum keeps the looper set");
    expect(presetLedColor(b.light(2)) == PresetLedColor::Red, "a stored looper set reads red");
    expect(b.drum(2) == -1 && b.mask(2) == 0x12u, "a looper store keeps the mask and no drum");
}

void singleTapOnStoredDrumPlaysIt() {
    PresetButtons b;
    storeDrum(b, 2, 4, 0);
    b.press(2, 1000);
    expect(b.release(2, 0u, -1) == PresetRelease::PlayDrum, "a single tap on a red drum plays it");
    expect(b.drum(2) == 4 && b.light(2) == PresetLight::Green, "playing leaves the stored drum in place");
    b.press(2, 2000);
    expect(b.release(2, 0u, -1) == PresetRelease::PlayDrum, "each single tap plays the drum again");
}

void failedDrumStoreKeepsPreviousLooperSet() {
    PresetButtons b;
    b.press(3, 0);
    b.release(3, 0x12u);
    b.press(3, 200);
    b.release(3, 0x12u);
    b.press(3, 1000);
    b.release(3, 0x1u, 5);
    b.press(3, 1200);
    expect(b.release(3, 0x1u, 5) == PresetRelease::StoreDrum, "a double tap with a drum held asks for a store");
    b.abandonDrumStore(3);
    expect(b.light(3) == PresetLight::Green && b.mask(3) == 0x12u, "a failed store keeps the previous looper set");
    expect(b.drum(3) == -1 && b.pendingDrum(3) == -1, "a failed store stores no drum");
}

void holdFreesStoredDrum() {
    PresetButtons b;
    storeDrum(b, 6, 9, 0);
    b.press(6, 5000);
    expect(b.pollHold(5000 + kPresetClearHoldMs) == (1u << 6), "a hold reports the cleared slot so its copy is freed");
    expect(b.light(6) == PresetLight::Off && b.drum(6) == -1, "a hold clears the stored drum");
    expect(presetLedColor(b.light(6)) == PresetLedColor::Off, "a cleared drum slot reads dark");
    expect(b.release(6, 0u, -1) == PresetRelease::None, "a cleared drum slot plays nothing");
}

void storingLooperSetOverDrumSlotDropsTheDrum() {
    PresetButtons b;
    storeDrum(b, 8, 3, 0);
    b.press(8, 1000);
    b.release(8, 0x4u, -1);
    b.press(8, 1200);
    expect(b.release(8, 0x4u, -1) == PresetRelease::None, "a double tap with no drum held stores a looper set");
    expect(b.drum(8) == -1 && b.mask(8) == 0x4u, "the looper set replaces the stored drum");
}

}

int main() {
    oneTapStaysYellowWithoutKeep();
    twoTapsInsideWindowKeepSample();
    tapsOutsideWindowDoNotKeep();
    releasedTapIsNeverAHold();
    holdClearsFromYellowAndGreen();
    ledReadsRedForStoredAndYellowForSingleTap();
    doubleTapWithDrumHeldStoresDrumAndReadsRed();
    doubleTapWithoutDrumStoresMaskAndReadsRed();
    singleTapOnStoredDrumPlaysIt();
    failedDrumStoreKeepsPreviousLooperSet();
    holdFreesStoredDrum();
    storingLooperSetOverDrumSlotDropsTheDrum();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

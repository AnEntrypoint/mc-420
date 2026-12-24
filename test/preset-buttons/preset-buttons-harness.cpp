#include "preset_buttons.h"
#include "performance_buttons.h"

#include <cstdio>
#include <initializer_list>

namespace {

using aloop::PerformanceButtons;
using aloop::PerformancePress;
using aloop::PresetButtons;
using aloop::PresetLedColor;
using aloop::PresetLight;
using aloop::PresetPress;
using aloop::PresetStore;
using aloop::kPerformanceLoadConfirmMs;
using aloop::kPresetClearHoldMs;
using aloop::kPresetDoubleTapMs;
using aloop::presetLedColor;

static_assert(kPresetClearHoldMs > kPresetDoubleTapMs, "a double tap must not reach the hold threshold");

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

PresetPress tap(PresetButtons& b, int p, unsigned at, uint32_t playingMask = 0u, int heldDrum = -1) {
    const PresetPress pressed = b.press(p, at, false, false, playingMask, heldDrum);
    b.release(p);
    return pressed;
}

PresetButtons::DueStore settle(PresetButtons& b, unsigned at) { return b.takeDueStore(at); }

void storeDrum(PresetButtons& b, int p, int drum, unsigned at) {
    tap(b, p, at);
    tap(b, p, at + 100, 0u, drum);
    settle(b, at + 100 + kPresetDoubleTapMs + 1);
    b.commitDrumStore(p);
}

void storeArrangement(PresetButtons& b, int p, uint32_t mask, unsigned at) {
    tap(b, p, at, mask);
    tap(b, p, at + 150, mask);
    settle(b, at + 150 + kPresetDoubleTapMs + 1);
}

void oneTapStaysYellowWithoutKeep() {
    PresetButtons b;
    expect(tap(b, 0, 0, 0x5u) == PresetPress::None, "one tap does not apply or keep");
    expect(b.light(0) == PresetLight::Tapped, "one tap turns the button yellow");
    expect(settle(b, 5000).slot < 0 && b.mask(0) == 0u, "one tap keeps no sample");
    tap(b, 0, kPresetDoubleTapMs + 100, 0x5u);
    expect(settle(b, 5000).slot < 0 && b.light(0) == PresetLight::Tapped, "a second tap after the window stays yellow");
}

void twoTapsInsideWindowKeepTheMaskFromBeforeTheFirst() {
    PresetButtons b;
    tap(b, 3, 1000, 0x12u);
    tap(b, 3, 1000 + kPresetDoubleTapMs, 0x6u);
    expect(settle(b, 1000 + 2 * kPresetDoubleTapMs).slot < 0 && b.light(3) == PresetLight::Tapped, "a double tap is not stored inside its window");
    const PresetButtons::DueStore due = settle(b, 1000 + 2 * kPresetDoubleTapMs + 1);
    expect(due.slot == 3 && due.kind == PresetStore::Arrangement && due.mask == 0x12u, "once the window passes it stores the mask playing before the first tap");
    expect(b.light(3) == PresetLight::Stored && b.mask(3) == 0x12u, "the button turns red with that mask");
    expect(tap(b, 3, 5000, 0x1u) == PresetPress::Apply && b.mask(3) == 0x12u, "a later single tap applies it on the press and keeps it");
}

void aThirdTapCancelsTheStore() {
    PresetButtons b;
    tap(b, 4, 0, 0x3u);
    tap(b, 4, 150, 0x3u);
    tap(b, 4, 300, 0x3u);
    expect(settle(b, 2000).slot < 0 && b.mask(4) == 0u, "three taps inside the window store nothing");
    for (unsigned at : {3000u, 3150u, 3300u, 3450u}) tap(b, 4, at, 0x3u);
    expect(settle(b, 5000).slot < 0 && b.mask(4) == 0u, "taps at 0/150/300/450 ms store nothing");
}

void aFinishedDoubleTapIsNotLostToALaterTap() {
    PresetButtons b;
    const unsigned later = 150 + kPresetDoubleTapMs + 150;
    tap(b, 4, 0, 0x3u);
    tap(b, 4, 150, 0x3u);
    tap(b, 4, later, 0x1u);
    const PresetButtons::DueStore due = settle(b, later);
    expect(due.slot == 4 && due.mask == 0x3u, "a double tap whose window passed is stored even when the next tap came first");
}

void tapsOutsideWindowDoNotKeep() {
    PresetButtons b;
    tap(b, 4, 0, 0x3u);
    tap(b, 4, kPresetDoubleTapMs + 1, 0x3u);
    expect(settle(b, 5000).slot < 0 && b.light(4) == PresetLight::Tapped && b.mask(4) == 0u, "taps just outside the window keep nothing");
}

void releasedTapIsNeverAHold() {
    PresetButtons b;
    tap(b, 7, 0, 0x1u);
    expect(b.pollHold(kPresetClearHoldMs + 500) == 0u && b.light(7) == PresetLight::Tapped, "a released tap never fires the hold");
}

void holdClearsFromYellowAndRed() {
    PresetButtons b;
    tap(b, 5, 0, 0x7u);
    b.press(5, 5000);
    expect(b.pollHold(5000 + kPresetClearHoldMs - 1) == 0u && b.light(5) == PresetLight::Tapped, "a hold just short of the threshold leaves yellow alone");
    expect(b.pollHold(5000 + kPresetClearHoldMs) == (1u << 5) && b.light(5) == PresetLight::Off, "a hold clears a yellow button");
    b.release(5);

    storeArrangement(b, 6, 0x9u, 0);
    expect(b.light(6) == PresetLight::Stored && b.mask(6) == 0x9u, "setup: the button is red with a kept arrangement");
    expect(b.press(6, 10000, false, false, 0x9u) == PresetPress::Apply, "a press on red applies at once");
    expect(b.pollHold(10000 + kPresetClearHoldMs - 1) == 0u && b.light(6) == PresetLight::Stored, "a hold just short of the threshold leaves red alone");
    expect(b.pollHold(10000 + kPresetClearHoldMs) == (1u << 6) && b.light(6) == PresetLight::Off && b.mask(6) == 0u, "a hold that changed nothing clears the arrangement");
    expect(b.clearedSlot(6).hasArrangement && b.clearedSlot(6).mask == 0x9u, "the cleared slot is kept for undo");
    b.release(6);
}

void ledReadsRedForStoredAndYellowForSingleTap() {
    expect(presetLedColor(PresetLight::Off) == PresetLedColor::Off, "an empty button is dark");
    expect(presetLedColor(PresetLight::Tapped) == PresetLedColor::Yellow, "a single tap reads yellow");
    expect(presetLedColor(PresetLight::Stored) == PresetLedColor::Red, "a stored button reads red");
}

void doubleTapWithDrumHeldStoresDrumAndReadsRed() {
    PresetButtons b;
    tap(b, 1, 0, 0x3u, 7);
    tap(b, 1, 100, 0x3u, 7);
    const PresetButtons::DueStore due = settle(b, 100 + kPresetDoubleTapMs + 1);
    expect(due.slot == 1 && due.kind == PresetStore::Drum && b.pendingDrum(1) == 7, "a double tap with a drum held asks for a store of that drum");
    expect(b.light(1) == PresetLight::Tapped, "the button stays yellow until the copy is confirmed");
    b.commitDrumStore(1);
    expect(b.drum(1) == 7 && b.pendingDrum(1) == -1 && b.mask(1) == 0u, "a confirmed store keeps the drum and no looper set");
    expect(presetLedColor(b.light(1)) == PresetLedColor::Red, "a stored drum reads red");
}

void singleTapOnStoredDrumPlaysItOnThePress() {
    PresetButtons b;
    storeDrum(b, 2, 4, 0);
    expect(b.press(2, 1000) == PresetPress::PlayDrum, "a press on a red drum plays it at once");
    b.release(2);
    expect(b.drum(2) == 4 && b.light(2) == PresetLight::Stored, "playing leaves the stored drum in place");
}

void twoHitsOnADrumButtonKeepTheDrum() {
    PresetButtons b;
    storeDrum(b, 2, 4, 0);
    expect(tap(b, 2, 1000, 0x5u) == PresetPress::PlayDrum && tap(b, 2, 1125, 0x5u) == PresetPress::PlayDrum, "two hits 125 ms apart both play the drum");
    expect(settle(b, 3000).slot < 0 && b.drum(2) == 4 && b.mask(2) == 0u, "and the drum stays: no arrangement is stored over it");
    tap(b, 2, 4000, 0x5u, 9);
    tap(b, 2, 4125, 0x5u, 9);
    expect(settle(b, 6000).slot < 0 && b.drum(2) == 4 && b.pendingDrum(2) == -1, "with another drum held they store no drum over it either");
}

void failedDrumStoreKeepsPreviousLooperSet() {
    PresetButtons b;
    storeArrangement(b, 3, 0x12u, 0);
    tap(b, 3, 1000, 0x1u, 5);
    tap(b, 3, 1200, 0x1u, 5);
    const PresetButtons::DueStore due = settle(b, 1200 + kPresetDoubleTapMs + 1);
    expect(due.kind == PresetStore::Drum && due.before.mask == 0x12u, "a double tap with a drum held asks for a store and keeps what it replaces");
    b.abandonDrumStore(3);
    expect(b.light(3) == PresetLight::Stored && b.mask(3) == 0x12u, "a failed store keeps the previous looper set");
    expect(b.drum(3) == -1 && b.pendingDrum(3) == -1, "a failed store stores no drum");
}

void holdFreesStoredDrum() {
    PresetButtons b;
    storeDrum(b, 6, 9, 0);
    b.press(6, 5000);
    expect(b.pollHold(5000 + kPresetClearHoldMs) == (1u << 6), "a hold reports the cleared slot so its copy is freed");
    expect(b.light(6) == PresetLight::Off && b.drum(6) == -1, "a hold clears the stored drum");
    b.release(6);
}

void anArrangementOverwriteStoresThePreTapMask() {
    PresetButtons b;
    storeArrangement(b, 4, 0x3u, 0);
    expect(tap(b, 4, 2000, 0x5u) == PresetPress::Apply, "the first tap applies the old arrangement");
    expect(tap(b, 4, 2150, 0x3u) == PresetPress::Apply, "the second sees the applied mask");
    const PresetButtons::DueStore due = settle(b, 2150 + kPresetDoubleTapMs + 1);
    expect(due.slot == 4 && due.mask == 0x5u && b.mask(4) == 0x5u, "the overwrite stores the mask playing before the first tap");
    expect(due.before.hasArrangement && due.before.mask == 0x3u, "and hands back the arrangement it replaced for undo");
}

void aHoldAfterASwitchClearsNothing() {
    PresetButtons b;
    expect(b.press(0, 0, true, true) == PresetPress::StoreState, "setup: a state on 0");
    b.release(0);
    expect(b.press(1, 100, true, true) == PresetPress::StoreState, "setup: a state on 1");
    b.release(1);
    expect(b.press(0, 2000) == PresetPress::SwitchState, "a press switches to state 0");
    expect(b.pollHold(2000 + kPresetClearHoldMs + 500) == 0u && b.hasState(0), "a hold after that switch clears nothing");
    b.release(0);
    b.press(0, 5000);
    expect(b.pollHold(5000 + kPresetClearHoldMs) == 1u && !b.hasState(0), "a hold on the state already playing clears it");
    b.release(0);
}

void aHoldIsCancelledByAnotherPress() {
    PresetButtons b;
    storeArrangement(b, 5, 0x1u, 0);
    b.press(5, 2000, false, false, 0x1u);
    b.interruptHolds(6);
    tap(b, 6, 2300);
    expect(b.pollHold(2000 + kPresetClearHoldMs + 500) == 0u && b.hasArrangement(5), "another arrangement button pressed during the hold cancels it");
    b.release(5);
    b.press(5, 4000, false, false, 0x1u);
    b.interruptHolds(-1);
    expect(b.pollHold(4000 + kPresetClearHoldMs + 500) == 0u && b.hasArrangement(5), "a loop pad or any other button pressed during the hold cancels it");
    b.release(5);
    b.press(5, 6000, false, false, 0x1u);
    b.abandonPresses();
    expect(b.pollHold(6000 + kPresetClearHoldMs + 500) == 0u && b.hasArrangement(5), "a lost controller cancels the hold");
    tap(b, 7, 8000, 0x1u);
    b.press(7, 8100, false, false, 0x1u);
    b.abandonPresses();
    expect(b.takeDueStore(9000).slot < 0 && !b.hasArrangement(7), "a lost controller forgets a pending double tap");
}

void sustainAndAPressStoreASamplerState() {
    PresetButtons b;
    expect(b.press(0, 0, true, true) == PresetPress::StoreState, "sustain and a press store the sampler state");
    expect(presetLedColor(b.light(0)) == PresetLedColor::Green, "a stored sampler state reads green, not an arrangement's red");
    expect(b.pollHold(5000) == 0u, "a long store press does not clear the slot it just filled");
    b.release(0);
    expect(b.press(0, 6000) == PresetPress::SwitchState && !b.hasArrangement(0), "a plain press switches to the state at the press and applies no arrangement");
    b.release(0);
    expect(b.press(1, 7000, true, false) == PresetPress::None && b.light(1) == PresetLight::Off, "an empty sampler is not stored");
    b.release(1);
}

void aSlotHoldsAStateAndAnArrangement() {
    PresetButtons b;
    storeArrangement(b, 2, 0x5u, 0);
    b.press(2, 1000, true, true);
    b.release(2);
    expect(presetLedColor(b.light(2)) == PresetLedColor::GreenBlink, "a slot with both blinks green");
    b.press(3, 2000, true, true);
    b.release(3);
    expect(tap(b, 2, 3000, 0x1u) == PresetPress::SwitchStateAndApply && b.mask(2) == 0x5u, "a press switches the sampler and applies the arrangement");
    tap(b, 3, 6000, 0x9u);
    tap(b, 3, 6200, 0x9u);
    settle(b, 6200 + kPresetDoubleTapMs + 1);
    expect(b.hasState(3) && b.mask(3) == 0x9u, "a double tap adds an arrangement to a slot with a state");
}

void aDrumAndAStateDoNotShareASlot() {
    PresetButtons b;
    storeDrum(b, 4, 7, 0);
    expect(b.press(4, 1000, true, true) == PresetPress::StoreState && b.drum(4) == -1, "a state replaces a stored drum");
    b.release(4);
    tap(b, 4, 2000, 0u, 9);
    tap(b, 4, 2200, 0u, 9);
    expect(settle(b, 3000).slot < 0 && b.hasState(4) && b.pendingDrum(4) == -1, "a drum never overwrites a stored state");
}

void clearingLoopsKeepsSamplesAndDropsArrangements() {
    PresetButtons b;
    storeDrum(b, 0, 3, 0);
    b.press(1, 0, true, true);
    b.release(1);
    storeArrangement(b, 2, 0x6u, 0);
    b.press(3, 0, true, true);
    b.release(3);
    storeArrangement(b, 3, 0x6u, 1000);
    b.forgetLooper(1);
    expect(b.mask(2) == 0x4u && b.mask(3) == 0x4u, "a cleared loop's bit leaves every arrangement");
    expect(b.slotsHolding(2) == ((1u << 2) | (1u << 3)), "the slots holding a loop are known for undo");
    b.forgetLooper(2);
    expect(b.light(2) == PresetLight::Off, "an arrangement with no loop left goes dark");
    expect(b.light(3) == PresetLight::SamplerState, "its slot keeps a sampler state it also held");
    b.restoreLooper(2, (1u << 2) | (1u << 3));
    expect(b.mask(2) == 0x4u && b.mask(3) == 0x4u, "an undone erase puts the loop back into those slots");
    storeArrangement(b, 5, 0x1u, 5000);
    b.press(6, 6000);
    b.clearArrangements();
    expect(b.drum(0) == 3 && b.hasState(1) && b.hasState(3), "clear all keeps stored drums and sampler states");
    expect(!b.hasArrangement(5) && b.light(5) == PresetLight::Off, "clear all drops every arrangement");
    expect(b.pollHold(6000 + kPresetClearHoldMs + 500) == 0u, "a button held through a clear never fires its hold");
    b.release(6);
}

void holdClearsAStateAndItsArrangement() {
    PresetButtons b;
    b.press(7, 0, true, true);
    b.release(7);
    b.press(7, 5000);
    expect(b.pollHold(5000 + kPresetClearHoldMs) == (1u << 7) && b.light(7) == PresetLight::Off, "a hold clears a sampler state");
    b.release(7);
    b.putBack(7, b.clearedSlot(7));
    expect(b.hasState(7) && b.light(7) == PresetLight::SamplerState, "an undo puts the cleared slot back");
}

void performanceButtonsLoadOnTheSecondPress() {
    PerformanceButtons p;
    expect(p.press(2, 0, true) == PerformancePress::Armed && p.armed(100) == 2, "SHIFT and a saved button arm it");
    p.release(2);
    expect(p.press(2, 1000, true) == PerformancePress::Load && p.armed(1000) == -1, "a second press within 3 s loads");
    p.release(2);
    p.press(3, 5000, true);
    p.release(3);
    expect(p.armed(5000 + kPerformanceLoadConfirmMs + 1) == -1, "the arm lapses after 3 s");
    expect(p.press(3, 5000 + kPerformanceLoadConfirmMs + 1, true) == PerformancePress::Armed, "a press after it arms again");
    p.release(3);
    p.interruptHold(-1);
    expect(p.armed(9000) == -1, "any other press disarms");
    p.press(4, 10000, true);
    p.release(4);
    expect(p.press(5, 10200, true) == PerformancePress::Armed && p.armed(10200) == 5, "another performance button arms itself instead");
    p.release(5);
    expect(p.press(6, 11000, false) == PerformancePress::None && p.heldLongEnoughToRemove(13000) == -1, "an empty button neither arms nor deletes");
    p.release(6);
}

void performanceButtonsDeleteOnAHold() {
    PerformanceButtons p;
    p.press(3, 0, true);
    expect(p.heldLongEnoughToRemove(kPresetClearHoldMs - 1) == -1, "a hold short of 1 s deletes nothing");
    expect(p.heldLongEnoughToRemove(kPresetClearHoldMs) == 3 && p.heldLongEnoughToRemove(kPresetClearHoldMs + 1) == -1, "a 1 s hold deletes once");
    expect(p.armed(kPresetClearHoldMs) == -1, "and leaves nothing armed");
    p.release(3);
    p.press(3, 5000, true);
    p.cancelHold();
    expect(p.heldLongEnoughToRemove(7000) == -1, "SHIFT let go during the hold cancels the delete");
    p.release(3);
    p.press(3, 9000, true);
    p.interruptHold(-1);
    expect(p.heldLongEnoughToRemove(11000) == -1, "another press during the hold cancels the delete");
    p.release(3);
    p.press(3, 13000, true);
    p.abandon();
    expect(p.heldLongEnoughToRemove(15000) == -1 && !p.holds(3), "a lost controller cancels the delete");
}

}

int main() {
    oneTapStaysYellowWithoutKeep();
    twoTapsInsideWindowKeepTheMaskFromBeforeTheFirst();
    aThirdTapCancelsTheStore();
    aFinishedDoubleTapIsNotLostToALaterTap();
    tapsOutsideWindowDoNotKeep();
    releasedTapIsNeverAHold();
    holdClearsFromYellowAndRed();
    ledReadsRedForStoredAndYellowForSingleTap();
    doubleTapWithDrumHeldStoresDrumAndReadsRed();
    singleTapOnStoredDrumPlaysItOnThePress();
    twoHitsOnADrumButtonKeepTheDrum();
    failedDrumStoreKeepsPreviousLooperSet();
    holdFreesStoredDrum();
    anArrangementOverwriteStoresThePreTapMask();
    aHoldAfterASwitchClearsNothing();
    aHoldIsCancelledByAnotherPress();
    sustainAndAPressStoreASamplerState();
    aSlotHoldsAStateAndAnArrangement();
    aDrumAndAStateDoNotShareASlot();
    clearingLoopsKeepsSamplesAndDropsArrangements();
    holdClearsAStateAndItsArrangement();
    performanceButtonsLoadOnTheSecondPress();
    performanceButtonsDeleteOnAHold();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

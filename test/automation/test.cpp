#include "../press-times/settled.h"
#include "desk.h"

namespace {
void nothingPretendsBeforeTheSoundIsThere() {
    Desk d;
    d.record(0, 2000);
    d.tap(kAutomationPad);
    d.set(kPump, 0.7f);
    check(!d.grid->liveIsAutomated() && d.hostsInUse() == 0, "without the sound side AUTOMATION changes nothing");
    d.down(kAutomationPad);
    check(!MomentaryDials::there(*d.grid->heldRow(), kPump, d.ps), "and its dials are dark");
    d.up(kAutomationPad);
}

void aPadUnderAutomationIsOnlyMeant() {
    Desk d;
    d.record(0, 2000);
    const bool plays = d.grid->looperPlaying(0), first = d.grid->inputRecordable(0);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.down(kApcLooperNote(3));
    check(d.grid->automationTargets() == ((1u << 0) | (1u << 3)), "the pads held under AUTOMATION are in hand");
    d.set(kGate, 0.6f);
    d.wait(2500);
    check(d.grid->looperPlaying(0) == plays && d.loops() == 1u && !d.grid->looperRecording(3), "they mute, arm and erase nothing, however long");
    check(d.heard(0, kGate) == 0.6f && d.hostsInUse() == 1u, "the loop has it, the empty pad and the live input have not");
    d.up(kAutomationPad);
    d.set(kGate, 0.4f);
    check(d.heard(0, kGate) == 0.4f && !d.grid->liveIsAutomated(), "AUTOMATION let go first: the pad still means its loop");
    d.up(kApcLooperNote(0));
    d.up(kApcLooperNote(3));
    check(d.grid->looperPlaying(0) == plays && !d.grid->looperRecording(3) && !d.grid->automationIsHeld() && !d.grid->liveIsAutomated(), "letting go presses nothing");
    d.wait(300);
    check(d.heard(0, kGate) > 0.3f, "and the loop keeps its effect");
    d.down(kAutomationPad);
    d.down(kApcInputRoutePadNotes[0]);
    d.set(kPump, 0.5f);
    d.up(kApcInputRoutePadNotes[0]);
    d.up(kAutomationPad);
    check(d.grid->inputRecordable(0) == first && d.heard(kFirstInputEffectsHost, kPump) == 0.5f && d.heard(kFirstInputEffectsHost + 1, kPump) == 0.0f, "an input's pad: that input alone, and it is not switched");
    d.tap(kApcLooperNote(0));
    check(d.grid->looperPlaying(0) != plays, "without AUTOMATION the pad mutes as always");
}

void theApcsFifthKnobReachesSwell() {
    Desk d;
    d.tap(kAutomationPad);
    d.send(kControlChange, 52, 60);
    d.send(kControlChange, 52, 90);
    check(d.heard(kLiveEffectsHost, kSwell) > 0.0f && d.ps.get("fx/pitchbend_engaged") == 0.0f, "the APC's fifth knob turns SWELL under AUTOMATION, not the pitch");
    Desk e;
    e.tap(kApcLiveLedNote);
    const auto pitch = [&] { return e.ps.get("fx/pitchbend"); };
    e.send(kControlChange, 52, 80);
    const float heard = pitch();
    check(heard > 2.0f, "without a hold it is the pitch");
    e.wait(500);
    e.tap(kAutomationPad);
    for (int place = 81; place <= 110; place++) e.send(kControlChange, 52, place);
    check(pitch() == heard, "which stands still while the knob is SWELL");
    e.tap(kAutomationPad);
    float last = heard, widest = 0.0f;
    for (int place = 109; place >= 64; place--) {
        e.send(kControlChange, 52, place);
        widest = std::max(widest, std::fabs(pitch() - last));
        last = pitch();
    }
    check(widest < 0.5f && widest > 0.0f, "after the next tap the knob is the pitch at once, and goes on without a jump");
    for (int place = 63; place >= 0; place--) e.send(kControlChange, 52, place);
    e.send(kControlChange, 52, 64);
    check(pitch() == 0.0f, "and its middle is the middle again");
}

void theKeyboardsLinkMeansTheSame() {
    Desk d;
    d.record(0, 2000);
    d.grid->followTheMap(true);
    const auto link = [&](int channel, uint8_t type, int number, int value) {
        MidiMsg out;
        if (routeOnTheMap(MidiMsg{ type, (uint8_t)channel, (uint8_t)number, (uint8_t)value }, out) == MapRoute::Nothing) return false;
        currentPressMicros() = d.now;
        dispatchGridMessage(*d.grid, out, d.ms(), d.ps, nullptr, nullptr, nullptr);
        d.step();
        return true;
    };
    const auto turn = [&](int dial, int steps) { return link(kRawFunctionsChannel, kControlChange, kMapDialFirstCc + dial, kDialTurnCentre + steps); };
    check(link(kRawFunctionsChannel, kNoteOn, kMapAutomationHeldNote, 127) && link(kLinkedPadsChannel, kNoteOn, kMapLoopMeantFirstNote, 127), "the keyboard's AUTOMATION and its meant loop arrive");
    for (int i = 0; i < 10; i++) {
        turn(kGate, 50);
        d.wait(30);
    }
    check(std::fabs(d.grid->playedDialValue(kGate, d.ps, nullptr, nullptr) - 500.0f / 1024.0f) < 0.01f, "and its picture gets the value");
    check(std::fabs(d.heard(0, kGate) - 500.0f / 1024.0f) < 0.01f && d.hostsInUse() == 1u && d.grid->looperPlaying(0), "its knobs turn that loop alone, and the pad mutes nothing");
    d.wait(4500);
    check(d.grid->automation().moves().repeats(0, kGate), "the move repeats");
    link(kRawFunctionsChannel, kNoteOn, kMapWholeLoopHeldNote, 127);
    turn(kGate, 10);
    check(!d.grid->automation().moves().repeats(0, kGate), "with its whole-loop key the loop is set flat");
    link(kRawFunctionsChannel, kNoteOff, kMapWholeLoopHeldNote, 0);
    link(kRawFunctionsChannel, kNoteOff, kMapAutomationHeldNote, 0);
    check(d.grid->automationTargets() == 1u && !d.grid->liveIsAutomated(), "AUTOMATION let go first: no tap, the loop stays meant");
    link(kLinkedPadsChannel, kNoteOff, kMapLoopMeantFirstNote, 0);
    check(!d.grid->automationIsHeld() && d.grid->looperPlaying(0), "and is let go without a press");
    link(kRawFunctionsChannel, kNoteOn, kMapSwitchFirstNote + (int)StageSwitch::Automation, 127);
    check(d.grid->liveIsAutomated(), "its tap switches the live input's effects");
}

struct LinkedKeyboard {
    Desk d;
    uint32_t loopsBefore = 0;

    LinkedKeyboard() {
        d.record(0, 2000);
        d.record(1, 2000);
        d.grid->followTheMap(true);
        loopsBefore = d.loops();
    }
    void sends(int channel, uint8_t type, int number, int value) {
        MidiMsg out;
        if (routeOnTheMap(MidiMsg{ type, (uint8_t)channel, (uint8_t)number, (uint8_t)value }, out) == MapRoute::Nothing) return;
        currentPressMicros() = d.now;
        dispatchGridMessage(*d.grid, out, d.ms(), d.ps, nullptr, nullptr, nullptr);
    }
    void button(bool down) { sends(kRawFunctionsChannel, down ? kNoteOn : kNoteOff, kMapAutomationHeldNote, down ? 127 : 0); }
    void pad(bool down) { sends(kLinkedPadsChannel, down ? kNoteOn : kNoteOff, kMapLoopMeantFirstNote, down ? 127 : 0); }
    void fader() {
        for (int i = 0; i < 10; i++) {
            sends(kRawFunctionsChannel, kControlChange, kMapDialFirstCc + kGate, kDialTurnCentre + 50);
            d.wait(20);
        }
    }
    bool everyLoopSoundsOn() const { return d.loops() == loopsBefore && d.grid->looperPlaying(0) && d.grid->looperPlaying(1) && !d.grid->looperRecording(0); }
    bool onlyTheTouchedLoopMoved() const { return d.heard(0, kGate) > 0.4f && d.hostsInUse() == 1u; }
};

void aTouchedPadUnderTheKeyboardsButtonOnlyPicksItsLoop(bool planted) {
    {
        LinkedKeyboard k;
        k.button(true);
        k.d.wait(200);
        k.pad(true);
        k.d.wait(kLoopEraseMs + 200);
        k.fader();
        k.pad(false);
        k.d.wait(100);
        k.button(false);
        k.d.wait(500);
        check(k.everyLoopSoundsOn() && k.onlyTheTouchedLoopMoved(), "FADER BANK, pad, fader, pad up, button up: the loop sounds on, its fader moved");
    }
    {
        LinkedKeyboard k;
        k.button(true);
        k.pad(true);
        k.fader();
        k.pad(false);
        k.button(false);
        k.d.wait(500);
        check(k.everyLoopSoundsOn() && k.onlyTheTouchedLoopMoved(), "the same with button and pad in one packet, and both releases in one");
    }
    {
        LinkedKeyboard k;
        k.pad(true);
        k.d.wait(4);
        k.button(true);
        k.d.wait(50);
        k.fader();
        k.button(false);
        k.pad(false);
        k.d.wait(500);
        check(k.everyLoopSoundsOn() && k.onlyTheTouchedLoopMoved(), "the pad 4 ms before the button still picks its loop, not the live input");
    }
    {
        LinkedKeyboard k;
        k.pad(true);
        if (planted) k.d.tap(kApcLooperNote(0));
        k.d.wait(kLoopEraseMs + 200);
        k.fader();
        k.pad(false);
        k.d.wait(500);
        check(k.everyLoopSoundsOn() && k.d.grid->automationTargets() == 0u, "with the button's message lost the pad presses nothing and holds nothing");
        k.button(true);
        k.d.wait(20);
        check((k.d.grid->automationTargets() & 1u) == 0u, "and a pad already let go is not picked by the next press of the button");
    }
}

void aTapIsTheLiveInput() {
    Desk d;
    d.record(0, 2000);
    d.tap(kAutomationPad);
    check(d.grid->liveIsAutomated() && volumeEffects().liveIsOn(), "a tap switches the live input's effects on");
    d.set(kSwell, 0.8f);
    d.wait(100);
    check((d.hostsInUse() & kOnlyLoops) == 0 && d.heard(kLiveEffectsHost, kSwell) == 0.8f, "the dials work on the live input, no loop is touched");
    d.tap(kAutomationPad);
    check(!volumeEffects().liveIsOn(), "the next tap takes them off");
    const float reverb = d.ps.get("fx/reverb");
    d.set(0, 0.5f);
    check(d.ps.get("fx/reverb") != reverb, "and the dials are the station's again");
    d.down(kAutomationPad);
    d.wait(900);
    d.up(kAutomationPad);
    check(!d.grid->liveIsAutomated(), "held only to look, it switches nothing");
}

void aMoveRepeatsWithItsLoop() {
    for (const int length : { 60, 400, 1500 }) {
        Desk d;
        d.record(0, 2000);
        d.untilPlace(0, 0.25);
        d.down(kAutomationPad);
        d.down(kApcLooperNote(0));
        std::vector<float> hand(200, -1.0f);
        for (int i = 0; i <= length / 5; i++) {
            d.set(kGate, 0.2f + 0.7f * (float)i * 5.0f / (float)length);
            hand[(size_t)std::min(199, (int)(d.place(0) * 200.0))] = d.heard(0, kGate);
            d.wait(4);
        }
        d.up(kApcLooperNote(0));
        d.up(kAutomationPad);
        const std::string what = "a move of " + std::to_string(length) + " ms";
        d.wait(200);
        check(std::fabs(d.heard(0, kGate) - 0.9f) < 0.02f, what + ": the hand's last value stands");
        d.wait(2200);
        const auto first = d.aPass(0, kGate, 0), second = d.aPass(0, kGate, 0);
        const float allowed = 0.7f * 25.0f / (float)length + 0.02f;
        check(span(first) > 0.5f && apart(first, second) < allowed, what + ": repeats, every pass the same");
        check(apart(first, hand) < allowed, what + ": at the place where the hand made it");
        d.tap(kApcLooperNote(0));
        d.wait(700);
        d.tap(kApcLooperNote(0));
        d.readPos[0] = 0.0f;
        d.wait(30);
        check(apart(d.aPass(0, kGate, 0), first) < allowed, what + ": and stays there after a stop and from the top");
        d.speed = 0.5;
        d.wait(100);
        check(apart(d.aPass(0, kGate, 0), first) < allowed, what + ": and at half speed");
    }
}

void aNewTouchReplacesOnlyItsFader() {
    Desk d;
    d.record(0, 2000);
    const auto onTheLoop = [&](auto turn) {
        d.down(kAutomationPad);
        d.down(kApcLooperNote(0));
        turn();
        d.up(kApcLooperNote(0));
        d.up(kAutomationPad);
    };
    onTheLoop([&] { d.ride(kGate, 0.1f, 0.9f, 800); });
    d.wait(2500);
    onTheLoop([&] { d.ride(kPump, 0.2f, 0.6f, 300); });
    d.wait(2500);
    const auto gate = d.aPass(0, kGate, 0), pump = d.aPass(0, kPump, 0);
    check(span(gate) > 0.6f && span(pump) > 0.3f, "two faders, two moves");
    onTheLoop([&] {
        d.down(kApcBtnShift);
        d.set(kGate, 0.5f);
        d.up(kApcBtnShift);
    });
    check(d.ps.get("fx/monitorfold") == 0.0f, "SHIFT under AUTOMATION folds nothing");
    check(span(d.aPass(0, kGate, 0)) == 0.0f && d.heard(0, kGate) == 0.5f && apart(d.aPass(0, kPump, 0), pump) < 0.1f, "with SHIFT the whole loop has one value, the other move stays");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    d.wait(50);
    check(apart(d.aPass(0, kGate, 0), gate) < 0.1f, "undo brings the move back");
    onTheLoop([&] { d.ride(kGate, 0.3f, 0.35f, 5000); });
    d.wait(2500);
    const auto over = d.aPass(0, kGate, 0);
    check(span(over) > 0.01f && span(over) < 0.1f, "a hand that goes on longer than the loop writes over the oldest part");
}

void severalLoopsAtOnce() {
    Desk d;
    d.record(0, 2000);
    d.record(1, 4000);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.down(kApcLooperNote(1));
    d.ride(kPump, 0.0f, 0.8f, 400);
    d.up(kApcLooperNote(1));
    d.up(kApcLooperNote(0));
    d.up(kAutomationPad);
    d.wait(4500);
    check(d.grid->automation().moves().repeats(0, kPump) && d.grid->automation().moves().repeats(1, kPump), "held together, both loops have the move");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.hostsInUse() == 0, "and one undo takes it off both");
}

void aTakeInheritsTheLiveEffects() {
    Desk d;
    d.record(0, 2000);
    d.untilPlace(0, 0.0);
    d.tap(kAutomationPad);
    d.ride(kGate, 0.2f, 0.9f, 900);
    d.wait(2500);
    check(d.grid->automation().moves().repeats(kLiveEffectsHost, kGate), "a move on the live input repeats with the newest loop");
    d.untilPlace(0, 0.0);
    d.tap(kApcLooperNote(1));
    check(d.grid->looperRecording(1), "a take begins under live effects");
    d.wait(1938);
    d.tap(kApcLooperNote(1));
    d.wait(100);
    check(!d.grid->looperRecording(1) && std::fabs(d.wrapLen[1] - d.wrapLen[0]) < 1.0f, "and ends one loop later");
    d.tap(kAutomationPad);
    check(!volumeEffects().liveIsOn() && d.grid->automation().moves().repeats(1, kGate), "the live effects are off, the loop has them as its own");
    std::vector<float> loops, live;
    for (int i = 0; i < 400; i++) {
        d.wait(10);
        loops.push_back(d.heard(1, kGate));
        live.push_back(d.heard(kLiveEffectsHost, kGate));
    }
    check(span(live) > 0.5f && apart(loops, live) < 0.05f, "at the same places");
    check(volumeEffects().inUse(0) == 0, "the other loop has none");

    Desk e;
    e.tap(kAutomationPad);
    e.set(kPump, 0.7f);
    e.record(2, 2000);
    check(e.heard(2, kPump) == 0.7f && !e.grid->automation().moves().repeats(2, kPump), "a setting becomes the loop's setting");
    e.down(kAutomationPad);
    e.down(kApcLooperNote(2));
    e.down(kApcBtnShift);
    e.set(kPump, 0.0f);
    check(e.hostsInUse() == 1u << kLiveEffectsHost, "it can be taken off the loop, the live input keeps its own");
}

void aRunningTakeCanBeMeant() {
    Desk d;
    d.tap(kApcLooperNote(0));
    d.wait(500);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.ride(kGate, 0.0f, 0.8f, 500);
    d.up(kApcLooperNote(0));
    d.up(kAutomationPad);
    check(d.grid->looperRecording(0), "a pad that is recording goes on recording");
    d.wait(900);
    d.tap(kApcLooperNote(0));
    d.wait(50);
    check(d.grid->automation().moves().repeats(0, kGate) && !d.grid->liveIsAutomated(), "and what was moved meanwhile is the loop's own move");
    const auto pass = d.aPass(0, kGate, 0);
    check(pass[20] < 0.05f && pass[180] > 0.75f, "at its place");
}

struct Everything {
    Automation::Moves::AllLanes lanes;
    bool live;
    bool operator==(const Everything& o) const { return lanes == o.lanes && live == o.live; }
};
Everything everythingOf(const Desk& d) { return { d.grid->automation().moves().all(), d.grid->liveIsAutomated() }; }

void clearAllTakesEverythingAndUndoReturnsIt() {
    Desk d;
    d.send(kControlChange, 48, 100);
    const Everything clean = everythingOf(d);
    d.record(0, 2000);
    d.record(1, 2000);
    d.down(kAutomationPad);
    for (int effect = 0; effect < kVolumeEffects; effect++) {
        d.down(kApcLooperNote(effect % 2));
        d.ride(effect, 0.1f, 0.3f + 0.05f * (float)effect, 100);
        d.up(kApcLooperNote(effect % 2));
        d.down(kApcInputRoutePadNotes[effect % 2]);
        d.set(effect, 0.4f);
        d.up(kApcInputRoutePadNotes[effect % 2]);
    }
    d.up(kAutomationPad);
    for (int effect = 0; effect < kVolumeEffects; effect++) d.ride(effect, 0.0f, 0.9f, 60);
    d.down(kApcBtnShift);
    d.set(kGate, 0.33f);
    d.up(kApcBtnShift);
    d.wait(2500);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.poll();
    const Everything before = everythingOf(d);
    bool allUsed = before.live;
    for (int effect = 0; effect < kVolumeEffects; effect++) allUsed = allUsed && volumeEffects().inUse(kLiveEffectsHost) >> effect & 1u;
    check(allUsed, "everything is in use at once");
    d.down(kApcBtnPlay);
    d.up(kApcBtnPlay);
    check(everythingOf(d) == clean && d.hostsInUse() == 0 && !volumeEffects().liveIsOn(), "PLAY clears every effect, move and setting, also while a pad is held");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    const Everything back = everythingOf(d);
    bool same = back.live == before.live;
    for (int host = 0; host < kVolumeEffectHosts; host++)
        for (int effect = 0; effect < kVolumeEffects; effect++) same = same && back.lanes[(size_t)host][(size_t)effect].cells == before.lanes[(size_t)host][(size_t)effect].cells;
    check(same && volumeEffects().liveIsOn(), "SHIFT and PLAY give back exactly what was there");
    d.up(kApcLooperNote(0));
    d.up(kAutomationPad);

    d.tap(kApcLooperNote(5));
    d.wait(700);
    d.down(kApcBtnPlay);
    d.up(kApcBtnPlay);
    d.record(5, 2000);
    check(d.hostsInUse() == 0 && everythingOf(d) == clean, "after PLAY during a take under live effects, the next loop is as after power-on");
    d.down(kAutomationPad);
    d.down(kApcLooperNote(5));
    d.send(kControlChange, 48, 101);
    check(d.heard(5, kPump) > 0.0f && d.heard(5, kPump) < 0.08f, "and a dial goes from rest without a jump");
}

void erasingALoopTakesItsOwn() {
    Desk d;
    d.record(0, 2000);
    d.record(1, 2000);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.down(kApcLooperNote(1));
    d.ride(kGate, 0.1f, 0.8f, 300);
    d.up(kApcLooperNote(0));
    d.up(kApcLooperNote(1));
    d.up(kAutomationPad);
    d.wait(2500);
    const auto cells = d.grid->automation().moves().all()[0][kGate].cells;
    d.down(kApcLooperNote(0));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    check(!d.grid->looperHasContent(0) && volumeEffects().inUse(0) == 0 && !cells.empty() && d.grid->automation().moves().repeats(1, kGate), "erasing a loop takes its effects, the other keeps them");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.grid->looperHasContent(0) && d.grid->automation().moves().all()[0][kGate].cells == cells, "undo returns both together");
}

void backToBaseTakesThemToo() {
    Desk d;
    d.record(0, 2000);
    d.tap(kAutomationPad);
    d.ride(kGate, 0.1f, 0.8f, 300);
    d.wait(2500);
    const Everything before = everythingOf(d);
    d.grid->everythingToBase(d.ps, nullptr, nullptr);
    check(d.hostsInUse() == 0 && !d.grid->liveIsAutomated(), "back to base leaves no effect");
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(everythingOf(d).lanes[kLiveEffectsHost][kGate].cells == before.lanes[kLiveEffectsHost][kGate].cells && d.grid->liveIsAutomated(), "and undo brings them back");
}

void aLostControllerHoldsNothing() {
    Desk d;
    d.record(0, 2000);
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.set(kGate, 0.6f);
    d.grid->abandonGestures(d.ms());
    d.up(kApcLooperNote(0));
    d.up(kAutomationPad);
    check(!d.grid->automationIsHeld() && !d.grid->liveIsAutomated() && d.grid->looperPlaying(0) && d.heard(0, kGate) == 0.6f, "a controller lost in the hold: nothing hangs, nothing switches, the loop keeps its setting");
}
}

int main(int argc, char** argv) {
    const bool planted = argc > 1 && std::string(argv[1]) == "--a-touched-pad-also-presses";
    nothingPretendsBeforeTheSoundIsThere();
    volumeEffects().audioPlaysThem();
    aPadUnderAutomationIsOnlyMeant();
    aTapIsTheLiveInput();
    theKeyboardsLinkMeansTheSame();
    aTouchedPadUnderTheKeyboardsButtonOnlyPicksItsLoop(planted);
    theApcsFifthKnobReachesSwell();
    aMoveRepeatsWithItsLoop();
    aNewTouchReplacesOnlyItsFader();
    severalLoopsAtOnce();
    aTakeInheritsTheLiveEffects();
    aRunningTakeCanBeMeant();
    clearAllTakesEverythingAndUndoReturnsIt();
    erasingALoopTakesItsOwn();
    backToBaseTakesThemToo();
    aLostControllerHoldsNothing();
    std::printf("%s\n", failures ? "automation: FAILED" : "automation: ALL PASSED");
    return failures ? 1 : 0;
}

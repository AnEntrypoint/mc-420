#include "grid_dispatch.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <cmath>
#include <cstdio>
#include <memory>

using namespace aloop;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}
}

namespace aloop {
int activeSampleRate() { return 48000; }
PerformanceStore* AudioThread::performances() { return nullptr; }
int AudioThread::blockSizeSamples() const { return 64; }
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const { return {}; }
Sampler* AudioThread::sampler() const { return nullptr; }
SurgeSynth* AudioThread::synth() const { return nullptr; }
Lv2Host* AudioThread::homeFx() const { return nullptr; }
void LinkBridge::imposeTempo(double) {}
void LinkBridge::resetTempoAuthority() {}
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const { return {}; }
LinkSnapshot LinkBridge::audioRead() const { return {}; }
bool PerformanceStore::save(const PerformanceControls&) { return false; }
void PerformanceStore::refreshList() {}
bool PerformanceStore::load(int) { return false; }
bool PerformanceStore::remove(int) { return false; }
bool PerformanceStore::restoreRemoved() { return false; }
void PerformanceStore::adopt(const LooperParamSlots&) {}
void PerformanceStore::acknowledgeFailedLoad() {}
Lv2Host::ControlHandle Lv2Host::resolveControl(const std::string&) const { return {}; }
}

namespace {
constexpr int kClearAll = 0x5B;
constexpr int kKnobCc[8] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr int kHighpass = 3;
float g_noTelemetry[kLooperCount] = {};

struct Desk {
    ParamStore ps;
    std::unique_ptr<ApcGrid> grid;
    int64_t now = 20000000;

    Desk() {
        ApcGrid::bindAll(ps);
        grid = std::make_unique<ApcGrid>();
        keptLoops().erased.store(0);
        keptLoops().cleared.store(0);
    }
    unsigned ms() const { return (unsigned)(now / 1000); }
    float highpass() { return ps.get("fx/hp"); }
    void step() {
        now += 1000;
        LooperCommand c;
        while (looperCommands().pop(c)) if (c.kind == LooperCommand::Kind::ClearAll) keptLoops().cleared.store(~0u);
        grid->pollHolds(ms(), GridTelemetry{ g_noTelemetry, g_noTelemetry, g_noTelemetry, 0.0f }, ps, nullptr, nullptr);
        grid->followCaughtMoves({ true, (double)now / 500000.0, 120.0, now }, ps, nullptr, nullptr);
    }
    void beats(double n) { for (int k = 0; k < (int)(n * 500.0); k++) step(); }
    void send(uint8_t type, int d1, int d2) {
        currentPressMicros() = now;
        dispatchGridMessage(*grid, MidiMsg{ type, 0, (uint8_t)d1, (uint8_t)d2 }, ms(), ps, nullptr, nullptr, nullptr);
    }
    void tap(int note) {
        send(kNoteOn, note, 127);
        beats(0.1);
        send(kNoteOff, note, 0);
        beats(0.1);
    }
    void recordFourBeats() {
        tap(kApcLooperNote(0));
        beats(3.8);
        tap(kApcLooperNote(0));
        beats(0.5);
    }
    void knob(int dial, int value) { send(kControlChange, kKnobCc[dial], value); }
    void sweep(int dial, int from, int to, double overBeats) {
        const int steps = std::abs(to - from);
        for (int k = 0; k <= steps; k++) {
            knob(dial, from + (to > from ? k : -k));
            beats(overBeats / (steps + 1));
        }
    }
    float reach(double overBeats) {
        float low = 2.0f, high = -1.0f;
        for (int k = 0; k < (int)(overBeats * 500.0); k++) {
            step();
            low = std::min(low, highpass());
            high = std::max(high, highpass());
        }
        return high - low;
    }
    void undo() {
        send(kNoteOn, kApcBtnShift, 127);
        tap(kClearAll);
        send(kNoteOff, kApcBtnShift, 0);
        beats(0.1);
    }
};

void aTurnedDialRepeatsWithTheLoop() {
    Desk d;
    d.sweep(kHighpass, 0, 100, 4.4);
    d.beats(2.0);
    check(d.grid->caughtMoves() == 0 && d.reach(8.0) == 0.0f, "without a loop a dial only turns");
    d.knob(kHighpass, 0);
    d.recordFourBeats();
    d.sweep(kHighpass, 0, 100, 4.4);
    d.beats(1.5);
    check(d.grid->caughtMoves() == 1 && d.reach(4.0) > 0.7f && d.reach(4.0) > 0.7f, "over a loop the filter move repeats with nothing armed");
    check(d.grid->dialsWithAMove() == 1 << kHighpass && d.grid->keyboardDialsWithAMove() == 1 << kHighpass, "its dial, and no other, shows that a move is running");
    d.tap(kApcBtnBuild);
    check(d.grid->dialsWithAMove() == 1 << kHighpass, "also on another station that has the same filter");
    d.tap(kApcBtnDubFx);
    d.tap(kApcLooperNote(0));
    d.beats(1.0);
    check(d.grid->dialsWithAMove() == 0, "with the loop muted nothing runs and nothing shows");
    d.tap(kApcLooperNote(0));
    d.beats(1.0);
    check(d.grid->dialsWithAMove() == 1 << kHighpass, "and with the loop back it shows again");
    d.knob(kHighpass, 101);
    d.beats(2.0);
    check(d.grid->caughtMoves() == 0 && d.reach(8.0) == 0.0f, "one touch takes the dial back");
    check(d.grid->dialsWithAMove() == 0, "and its sign goes");
    d.undo();
    check(d.grid->caughtMoves() == 1 && d.reach(4.0) > 0.7f, "SHIFT and PLAY bring the move back");
}

void clearAllTakesTheMovesAndUndoReturnsThem() {
    Desk d;
    d.recordFourBeats();
    d.sweep(kHighpass, 0, 100, 4.4);
    d.beats(1.5);
    d.tap(kClearAll);
    check(d.grid->caughtMoves() == 0 && d.reach(8.0) == 0.0f, "CLEAR ALL takes the caught moves with the loops");
    d.undo();
    check(d.grid->caughtMoves() == 1 && d.reach(4.0) > 0.7f, "its undo returns both");
}

void oneHoldIsBackToBase() {
    Desk d;
    d.recordFourBeats();
    d.sweep(kHighpass, 0, 100, 4.4);
    d.sweep(0, 0, 90, 0.3);
    d.beats(1.5);
    const float reverb = d.ps.get("fx/reverb");
    d.send(kNoteOn, kApcBtnShift, 127);
    d.send(kNoteOn, kApcBtnDubFx, 127);
    d.beats(1.6);
    check(d.grid->caughtMoves() == 1 && d.ps.get("fx/reverb") == reverb, "SHIFT and DUB held for 0.8 s change nothing");
    d.beats(1.0);
    d.send(kNoteOff, kApcBtnDubFx, 0);
    d.send(kNoteOff, kApcBtnShift, 0);
    check(d.grid->caughtMoves() == 0 && d.highpass() == 0.0f && d.ps.get("fx/reverb") == 0.0f && d.ps.get("fx/lp") == 1.0f && d.ps.get("fx/time") == 0.5f,
          "SHIFT and DUB held for a second bring every effect to its base and let the moves go");
    check(d.reach(8.0) == 0.0f && d.grid->looperPlaying(0), "nothing moves afterwards and the loop plays on");
    d.undo();
    check(d.grid->caughtMoves() == 1 && d.ps.get("fx/reverb") == reverb && d.reach(4.0) > 0.7f, "one undo brings dials and moves back");
    d.send(kNoteOn, kApcBtnShift, 127);
    d.send(kNoteOn, kApcBtnDubFx, 127);
    d.beats(0.5);
    d.knob(0, 95);
    d.beats(3.0);
    d.send(kNoteOff, kApcBtnDubFx, 0);
    d.send(kNoteOff, kApcBtnShift, 0);
    check(d.grid->caughtMoves() == 1 && d.ps.get("fx/reverb") > 0.1f, "a dial turned meanwhile cancels the hold");
    d.grid->pressesComeByRadio(true);
    d.send(kNoteOn, kApcBtnShift, 127);
    d.send(kNoteOn, kApcBtnDubFx, 127);
    d.grid->pressesComeByRadio(false);
    d.beats(4.0);
    check(d.grid->caughtMoves() == 1, "a release lost by radio resets nothing");
}

void stuckMovesGoAndDialsStay() {
    Desk d;
    d.recordFourBeats();
    d.sweep(kHighpass, 0, 100, 4.4);
    d.beats(1.5);
    const float stands = d.highpass();
    d.grid->beginBackToBase();
    d.grid->letCaughtMovesGo();
    check(d.grid->caughtMoves() == 0 && d.reach(8.0) == 0.0f && d.highpass() == stands, "all moves let go, every dial where it stood");
    d.undo();
    check(d.grid->caughtMoves() == 1 && d.reach(4.0) > 0.7f, "and undo returns them");
}

void aBaseThatIsTurnedAwayFromIsNoMove() {
    Desk d;
    d.recordFourBeats();
    d.knob(kHighpass, 10);
    d.knob(kHighpass, 80);
    d.beats(2.5);
    d.grid->beginBackToBase();
    d.grid->playedDialToBase(kHighpass, d.ps, nullptr, nullptr);
    check(d.highpass() == 0.0f, "back to base");
    d.sweep(kHighpass, 80, 100, 0.3);
    d.beats(2.0);
    check(d.grid->caughtMoves() == 0, "a quick turn after it is a setting, not a repeated drop");
}

void aBigMoveNeverRepeats() {
    Desk d;
    d.recordFourBeats();
    d.tap(kApcBtnBuild);
    for (const int dial : { 6, 7 }) {
        d.sweep(dial, 0, 100, 1.0);
        d.sweep(dial, 100, 0, 1.0);
    }
    d.beats(1.5);
    check(d.grid->caughtMoves() == 2, "both dials repeat when each is turned on its station");
    d.grid->onBigMovesPress();
    d.sweep(7, 64, 127, 2.5);
    d.sweep(7, 127, 64, 2.5);
    d.sweep(3, 64, 10, 2.5);
    d.sweep(3, 10, 64, 2.5);
    d.beats(1.5);
    d.grid->onBigMovesRelease(d.ps, nullptr, nullptr);
    check(d.grid->caughtMoves() == 0, "a big move is never caught, and takes the old moves of its dials off");
    d.undo();
    check(d.grid->caughtMoves() == 2, "one undo returns both");
}

void cleaningAlsoTakesAMoveThatPassesItsBase() {
    Desk d;
    d.recordFourBeats();
    d.tap(kApcBtnBuild);
    d.sweep(1, 0, 100, 1.0);
    d.sweep(1, 100, 0, 1.0);
    d.beats(1.5);
    check(d.grid->caughtMoves() == 1, "a dial of BUILD is caught");
    d.grid->onBigMovesPress();
    for (int k = 0; k < 4000 && d.grid->dialValue(1, d.ps, nullptr, nullptr) > 0.0f; k++) d.step();
    check(d.grid->dialValue(1, d.ps, nullptr, nullptr) == 0.0f, "it passes its base");
    d.grid->onBigMovesRelease(d.ps, nullptr, nullptr);
    check(d.grid->caughtMoves() == 0, "a tap then cleans it all the same");
    d.undo();
    check(d.grid->caughtMoves() == 1, "and undo returns it");
}

void theEffectsForTheWholeMixRepeatToo() {
    Desk d;
    d.recordFourBeats();
    d.grid->onEffectsPress();
    d.sweep(1, 64, 127, 1.0);
    d.sweep(1, 127, 64, 1.0);
    d.beats(1.5);
    check(d.grid->caughtMoves() == 1, "a turn of the feedback under FX repeats");
    check(d.grid->keyboardDialsWithAMove() == 1 << 1, "and shows on its dial while FX is held");
    d.grid->onEffectsRelease(d.ps, nullptr, nullptr);
    float high = 0.0f;
    for (int k = 0; k < 2000; k++) {
        d.step();
        high = std::max(high, d.ps.get("fx/feedback"));
    }
    check(high > 0.8f && high < 0.95f, "but never lets the echoes grow while nobody holds FX");
    d.send(kNoteOn, kApcBtnDubFx, 127);
    d.beats(4.0);
    d.send(kNoteOff, kApcBtnDubFx, 0);
    check(d.grid->caughtMoves() == 1, "DUB held alone resets nothing, however long");
    d.send(kNoteOn, kApcBtnShift, 127);
    d.send(kNoteOn, kApcBtnDubFx, 127);
    d.beats(2.6);
    d.send(kNoteOff, kApcBtnDubFx, 0);
    d.send(kNoteOff, kApcBtnShift, 0);
    check(d.grid->caughtMoves() == 0 && d.ps.get("fx/feedback") == 0.5f, "SHIFT and DUB held bring the whole mix to its base too");
}

void theSynthHasOneMovePerValueWhereverItIsTurned() {
    Desk d;
    SurgeSynth synth;
    d.grid->attachSynth(&synth);
    const auto turn = [&](float by) {
        currentPressMicros() = d.now;
        d.grid->turnSynthParameter(synthpatch::Cutoff, by);
    };
    const auto reach = [&] {
        float low = 2.0f, high = -1.0f;
        for (int k = 0; k < 2000; k++) {
            d.step();
            low = std::min(low, synth.patchDial(synthpatch::Cutoff));
            high = std::max(high, synth.patchDial(synthpatch::Cutoff));
        }
        return high - low;
    };
    d.recordFourBeats();
    for (int k = 0; k < 50; k++) {
        turn(-0.01f);
        d.beats(0.09);
    }
    d.beats(1.5);
    check(d.grid->caughtMoves() == 1 && reach() > 0.3f, "a synth value turned on the keyboard's own page repeats");
    check(d.grid->synthParameterHasAMove(synthpatch::Cutoff) && !d.grid->synthParameterHasAMove(synthpatch::Resonance), "and that value alone shows it");
    turn(0.02f);
    d.beats(2.0);
    check(d.grid->caughtMoves() == 0 && reach() == 0.0f, "one touch takes it back");
    d.undo();
    check(d.grid->caughtMoves() == 1 && reach() > 0.3f, "undo returns it");
    d.grid->synthAsItCame();
    d.beats(0.1);
    check(d.grid->caughtMoves() == 0 && reach() == 0.0f && synth.patchDial(synthpatch::Cutoff) == synth.patchDialBase(synthpatch::Cutoff), "the sound as it came has no moves over it");
    d.undo();
    check(d.grid->caughtMoves() == 1, "undo returns them");
    d.grid->synthParameterToBase(synthpatch::Cutoff);
    d.beats(0.1);
    check(d.grid->caughtMoves() == 0 && reach() == 0.0f && synth.patchDial(synthpatch::Cutoff) == synth.patchDialBase(synthpatch::Cutoff), "a value at its base stays there");
}

void theFirstMoveOfAnUnknownKnobOnlyTellsItsPlace() {
    Desk d;
    d.recordFourBeats();
    d.grid->firstMovesAreOnlyPlaces(0);
    d.knob(kHighpass, 90);
    check(d.highpass() == 0.0f, "the first step of a dial after connecting moves nothing");
    d.sweep(kHighpass, 91, 127, 4.2);
    d.beats(1.5);
    check(d.grid->caughtMoves() == 1, "and the move after it is caught");
}

void thePlayPageHasNoJump() {
    Desk d;
    NoteSequencer sequencer;
    d.grid->followPattern(&sequencer, d.ps, nullptr, nullptr);
    d.knob(1, 20);
    d.tap(kApcParametersPadNote);
    const float before = d.grid->play().dialValue(1);
    d.knob(1, 21);
    check(std::fabs(d.grid->play().dialValue(1) - before) < 0.02f, "a dial on the parameters page goes on from its value");
}
}

int main() {
    aTurnedDialRepeatsWithTheLoop();
    clearAllTakesTheMovesAndUndoReturnsThem();
    oneHoldIsBackToBase();
    stuckMovesGoAndDialsStay();
    aBaseThatIsTurnedAwayFromIsNoMove();
    aBigMoveNeverRepeats();
    cleaningAlsoTakesAMoveThatPassesItsBase();
    theEffectsForTheWholeMixRepeatToo();
    theSynthHasOneMovePerValueWhereverItIsTurned();
    theFirstMoveOfAnUnknownKnobOnlyTellsItsPlace();
    thePlayPageHasNoJump();
    return failures ? 1 : 0;
}

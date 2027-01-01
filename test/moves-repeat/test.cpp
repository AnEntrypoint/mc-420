#include "../press-times/settled.h"
#include "../automation/desk.h"
#include "../../src/dsp/loop_journal.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <thread>

namespace {
constexpr int kLevel = 0;
constexpr int kKnobCc[8] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr int kSynthCutoffDial = 4;
constexpr float kOpenCutoff = 0.7f;

struct Player : Desk {
    SurgeSynth synth;

    Player() { grid->attachSynth(&synth); }
    void engageSynth() {
        grid->onSynthGesture(ps);
        step();
    }
    void knob(int dial, int value) { send(kControlChange, kKnobCc[dial], value); }
    void sweep(int dial, int from, int to, int milliseconds) {
        const int steps = std::abs(to - from);
        for (int k = 0; k <= steps; k++) {
            knob(dial, from + (to > from ? k : -k));
            wait(std::max(1, milliseconds / (steps + 1)));
        }
    }
    float level(int looper) const { return ps.get("looper" + std::to_string(looper) + "/vol"); }
    float cutoff() const { return synth.dial(0, kSynthCutoffDial); }
    template <class Read>
    std::vector<float> pass(int looper, Read read) {
        std::vector<float> heard(200, -1.0f);
        const int steps = (int)(wrapLen[looper] / kSamplesPerStep / speed);
        for (int i = 0; i < steps; i++) {
            step();
            heard[(size_t)std::min(199, (int)(place(looper) * 200.0))] = read();
        }
        return heard;
    }
    std::vector<float> levels(int looper) { return pass(looper, [&] { return level(looper); }); }
    std::vector<float> cutoffs(int looper) { return pass(looper, [&] { return cutoff(); }); }
    void undo() {
        down(kApcBtnShift);
        tap(kApcBtnPlay);
        up(kApcBtnShift);
        wait(20);
    }
};

void aHeldLoopsLevelRepeats() {
    Player d;
    d.record(0, 2000);
    d.knob(kLevel, 100);
    d.wait(600);
    d.down(kApcLooperNote(0));
    check(!d.grid->looperPlaying(0), "a loop's pad mutes at the press as always");
    d.sweep(kLevel, 99, 40, 300);
    check(d.grid->looperPlaying(0) && d.grid->heldRow() == &holdRow(Hold::Loop), "the first turn takes the mute back, the eight dials are the loop's");
    d.wait(2500);
    d.up(kApcLooperNote(0));
    check(d.grid->looperHasContent(0) && d.grid->looperPlaying(0), "however long it is held after a turn, nothing is erased or muted");
    const auto first = d.levels(0), second = d.levels(0);
    check(span(first) > 0.3f && apart(first, second) < 0.05f, "a move of 0.3 s repeats with the loop");
    d.down(kApcLooperNote(0));
    d.wait(20);
    d.down(kApcBtnShift);
    d.sweep(kLevel, 41, 45, 50);
    d.up(kApcBtnShift);
    d.up(kApcLooperNote(0));
    check(span(d.levels(0)) == 0.0f, "with SHIFT the whole loop has one level");
    d.undo();
    check(apart(d.levels(0), first) < 0.05f, "undo brings the move back");
    d.tap(kApcLooperNote(0));
    check(!d.grid->looperPlaying(0), "a tap without a turn mutes");
}

void aHandAlreadyTurningKeepsItsJob() {
    Player d;
    d.record(0, 2000);
    d.sweep(kLevel, 20, 40, 200);
    const float reverb = d.ps.get("fx/reverb");
    d.down(kApcLooperNote(0));
    d.sweep(kLevel, 41, 60, 200);
    d.up(kApcLooperNote(0));
    check(!d.grid->looperPlaying(0) && d.level(0) == 1.0f && d.ps.get("fx/reverb") > reverb, "a pad muted during a sweep mutes, and the sweep goes on");
    d.tap(kApcLooperNote(0));
    d.down(kApcLooperNote(0));
    d.wait(500);
    d.sweep(kLevel, 61, 40, 200);
    d.up(kApcLooperNote(0));
    check(d.level(0) < 1.0f && d.grid->looperPlaying(0), "after a rest the same knob is the loop's");
}

void twoHeldPadsMoveTogether() {
    Player d;
    d.record(0, 2000);
    d.record(1, 2000);
    d.down(kApcLooperNote(0));
    d.down(kApcLooperNote(1));
    d.sweep(kLevel, 100, 50, 300);
    d.wait(1500);
    d.up(kApcLooperNote(0));
    d.up(kApcLooperNote(1));
    d.wait(2500);
    check(d.loops() == 3u && d.grid->looperPlaying(0) && d.grid->looperPlaying(1) && span(d.levels(0)) > 0.2f && span(d.levels(1)) > 0.2f, "two pads held: both loops move, none is erased");
    d.undo();
    check(span(d.levels(0)) == 0.0f && span(d.levels(1)) == 0.0f, "one undo for both");
}

void theFaderForAllLoopsLeavesTheMoveItsShape() {
    Player d;
    d.record(0, 2000);
    d.record(1, 2000);
    d.send(kControlChange, kApcAllLoopsVolumeCc, 127);
    d.wait(20);
    d.send(kControlChange, kApcTouchedLoopVolumeCc, 127);
    for (int v = 126; v >= 64; v--) {
        d.send(kControlChange, kApcTouchedLoopVolumeCc, v);
        d.wait(5);
    }
    d.wait(2500);
    const auto full = d.levels(1);
    check(span(full) > 0.3f, "the fader of the loop touched last repeats too");
    for (int v = 126; v >= 64; v--) d.send(kControlChange, kApcAllLoopsVolumeCc, v);
    const auto half = d.levels(1);
    check(std::fabs(span(half) / span(full) - 0.5f) < 0.06f, "all loops turned to half: the move is half as large and keeps its shape");
    for (int v = 63; v >= 0; v--) d.send(kControlChange, kApcAllLoopsVolumeCc, v);
    check(span(d.levels(1)) == 0.0f && d.level(1) == 0.0f, "at nothing it is silent");
    for (int v = 1; v <= 127; v++) d.send(kControlChange, kApcAllLoopsVolumeCc, v);
    check(apart(d.levels(1), full) < 0.05f, "and back up it is what it was");
}

void theSynthsDialsRepeatAndTheGlobalOnesDoNot() {
    Player d;
    d.record(0, 2000);
    for (const int station : { kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud }) {
        d.tap(station);
        for (int dial = 0; dial < 8; dial++) d.sweep(dial, 10, 90, 100);
        d.wait(500);
        const auto before = [&] { std::vector<float> all; d.ps.forEachKept([&](const std::string& name, int slot) { if (name.compare(0, 6, "looper")) all.push_back(d.ps.getBySlot(slot)); }); return all; };
        const auto stands = before();
        bool moved = false;
        for (int i = 0; i < 400; i++) {
            d.wait(10);
            moved = moved || before() != stands;
        }
        check(!moved && d.grid->dialsWithAMove() == 0, "a station's dials follow the hand and never repeat");
    }
    d.engageSynth();
    d.synth.setDial(0, kSynthCutoffDial, kOpenCutoff);
    d.untilPlace(0, 0.3);
    d.sweep(kSynthCutoffDial, 100, 40, 200);
    d.wait(2500);
    const auto first = d.cutoffs(0), second = d.cutoffs(0);
    check(span(first) > 0.3f && apart(first, second) < 0.05f && d.grid->dialsWithAMove() == 1u << kSynthCutoffDial, "a short turn of a synth dial repeats over the loop, and its dial shows it");
    d.speed = 0.5;
    d.wait(200);
    check(apart(d.cutoffs(0), first) < 0.05f, "also at half speed");
    d.speed = 1.0;
    d.tap(kApcLooperNote(0));
    d.wait(100);
    check(d.grid->dialsWithAMove() == 0 && span(d.pass(0, [&] { return d.cutoff(); })) == 0.0f, "with no loop playing it stands still");
    d.tap(kApcLooperNote(0));
    d.wait(1000);
    const bool allBeats = d.grid->quantAllBeats();
    d.down(kApcQuantModePadNote);
    d.sweep(kSynthCutoffDial, 41, 45, 60);
    d.up(kApcQuantModePadNote);
    check(span(d.cutoffs(0)) == 0.0f && d.grid->quantAllBeats() == allBeats, "with QUANT held the dial is set flat, and QUANT itself stays as it was");
    d.undo();
    check(apart(d.cutoffs(0), first) < 0.05f, "undo brings the move back");
    d.tap(kApcQuantModePadNote);
    check(d.grid->quantAllBeats() != allBeats, "a tap on QUANT still switches it");
}

void aCatalogSoundTurnsItsOwnBankAndKeepsItsMoveName() {
    Player d;
    d.record(0, 2000);
    d.engageSynth();
    d.grid->stepSynthSound(kPlaceOfSound[synthpatch::kCanonicalSoundCount]);
    check(d.synth.soundName() == std::string("MODAL PLK") && d.grid->synthKnobName(0, 4) == std::string("CUTOFF") && d.grid->synthKnobName(0, 7) == std::string("SPACE"),
          "the first catalog sound brings its own bank of dial names");
    d.synth.setDial(0, 4, kOpenCutoff);
    d.untilPlace(0, 0.3);
    d.sweep(4, 100, 40, 200);
    d.wait(2500);
    const auto read = [&] { return d.pass(0, [&] { return d.synth.dial(0, 4); }); };
    const auto first = read(), second = read();
    check(span(first) > 0.3f && apart(first, second) < 0.05f && d.grid->dialsWithAMove() == 1u << 4, "a catalog patch's banked knob repeats over the loop");
    const StoredMoves saved = d.grid->storedMoves();
    const bool named = std::any_of(saved.lanes.begin(), saved.lanes.end(), [](const StoredLane& lane) { return lane.name == "SYNTH CUTOFF"; });
    check(saved.synthSound == "MODAL PLK" && named, "a banked move is saved under its sound and its layer-qualified dial name");
    d.down(kApcQuantModePadNote);
    d.sweep(4, 41, 45, 60);
    d.up(kApcQuantModePadNote);
    check(span(read()) == 0.0f, "with QUANT held a banked knob is set flat");
    d.undo();
    check(apart(read(), first) < 0.05f, "undo brings a catalog move back");
}

void aShapeIsKeptWithItsMoves() {
    Player d;
    d.record(0, 2000);
    d.engageSynth();
    d.synth.recallSound(70, 2);
    d.sweep(4, 100, 40, 200);
    d.wait(2500);
    StoredMoves saved = d.grid->storedMoves(), read;
    check(saved.synthShape == "SOFT" && movesFrom(movesJson(saved), kLooperCount, read) && read.synthShape == saved.synthShape && read.synthKnobsAreSweet && read.lanes == saved.lanes, "a performance keeps the shape of its synth sound");
    StoredMoves old = saved;
    old.synthShape.clear();
    old.synthKnobsAreSweet = false;
    check(movesFrom(movesJson(old), kLooperCount, read = {}) && read.synthShape.empty() && !read.synthKnobsAreSweet && read.synthSound == saved.synthSound, "one from before the shapes reads as it always did");
}

void aSynthMoveGoesWithItsLoop() {
    Player d;
    d.record(0, 2000);
    d.engageSynth();
    d.synth.setDial(0, kSynthCutoffDial, kOpenCutoff);
    d.sweep(kSynthCutoffDial, 100, 40, 200);
    d.wait(2500);
    const auto move = d.cutoffs(0);
    d.down(kApcLooperNote(0));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    check(!d.grid->looperHasContent(0) && !d.grid->synthMoves().anyRepeats(), "its loop erased, the synth's move is gone");
    d.undo();
    check(apart(d.cutoffs(0), move) < 0.05f && span(move) > 0.3f, "undo returns both");
    d.tap(kApcBtnPlay);
    const float stands = d.cutoff();
    d.wait(100);
    check(!d.grid->synthMoves().anyRepeats() && d.cutoff() == stands, "CLEAR ALL takes it, and the dial stands");
    d.undo();
    check(apart(d.cutoffs(0), move) < 0.05f, "its undo returns it");
    d.grid->everythingToBase(d.ps, nullptr, nullptr);
    check(!d.grid->synthMoves().anyRepeats() && d.grid->looperPlaying(0), "back to base lets it go, the loop plays on");
    d.undo();
    check(apart(d.cutoffs(0), move) < 0.05f, "and undo returns it");
    d.grid->synthAsItCame();
    d.wait(50);
    check(!d.grid->synthMoves().anyRepeats() && span(d.cutoffs(0)) == 0.0f, "the sound as it came has no move over it");
}

void aSavedPerformanceSoundsTheSame() {
    Player d;
    d.record(0, 2000);
    d.record(3, 4000);
    d.down(kApcLooperNote(3));
    d.sweep(kLevel, 100, 30, 700);
    d.up(kApcLooperNote(3));
    d.down(kAutomationPad);
    d.down(kApcLooperNote(0));
    d.ride(kGate, 0.1f, 0.8f, 500);
    d.down(kApcBtnShift);
    d.set(kPump, 0.4f);
    d.up(kApcBtnShift);
    std::vector<StoredLane> midway;
    d.grid->storeLoopLanes(0, midway);
    check(midway.size() == 2 && !midway[1].cells.empty(), "a save in the middle of a move carries it");
    d.up(kApcLooperNote(0));
    d.up(kAutomationPad);
    d.wait(4500);
    const StoredMoves saved = d.grid->storedMoves();
    StoredMoves read;
    check(saved.lanes.size() == 3 && saved.synthDials.empty() && movesFrom(movesJson(saved), kLooperCount, read) && read == saved, "moves and flat settings are written and read to the last bit");
    const auto gate = d.aPass(0, kGate, 0), level = d.levels(3);

    Player e;
    e.record(0, 2000);
    e.record(3, 4000);
    e.grid->bringLoopLanes(read.lanes, e.ps);
    e.wait(50);
    check(e.heard(0, kPump) == 0.4f && apart(e.aPass(0, kGate, 0), gate) < 0.05f && apart(e.levels(3), level) < 0.05f && span(level) > 0.3f, "loaded, every loop has its own back");
    StoredMoves none;
    check(movesFrom("{}", kLooperCount, none) && none.empty() && !movesFrom("{\"moves\": [{\"looper\": 99}]}", kLooperCount, none) && !movesFrom("{\"moves\": [{\"looper\": 1, \"value_and_count\": [0.5, 999999]}]}", kLooperCount, none),
          "a file without moves is fine, a broken one is refused");
}

void aCrashBringsTheMovesBackWithTheLoops() {
    const std::string pool = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/moves-repeat-" + std::to_string(getpid());
    const std::string kept = pool + "-moves";
    setenv("ALOOP_SHARED_POOL", pool.c_str(), 1);
    const auto fileComes = [&] {
        for (int i = 0; i < 500 && access(kept.c_str(), F_OK) != 0; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return access(kept.c_str(), F_OK) == 0;
    };
    std::vector<float> level, gate, cutoff;
    float loopLength = 0.0f, beats = 0.0f, elsewhere = 0.0f, send = 0.0f;
    {
        Player d;
        d.wait(1000);
        check(!std::filesystem::exists(kept), "without a loop nothing is written");
        d.record(0, 2000);
        d.engageSynth();
        d.sweep(1, 60, 90, 100);
        d.sweep(kSynthCutoffDial, 100, 40, 200);
        d.down(kApcLooperNote(0));
        d.sweep(kLevel, 100, 40, 300);
        d.sweep(2, 0, 60, 50);
        d.up(kApcLooperNote(0));
        d.wait(kSettledMs);
        d.down(kAutomationPad);
        d.down(kApcLooperNote(0));
        d.ride(kGate, 0.1f, 0.8f, 300);
        d.up(kApcLooperNote(0));
        d.up(kAutomationPad);
        d.wait(3000);
        level = d.levels(0);
        gate = d.aPass(0, kGate, 0);
        cutoff = d.cutoffs(0);
        elsewhere = d.synth.dial(0, 1);
        loopLength = d.wrapLen[0];
        beats = d.ps.get("cmd/recorded_beats");
        send = d.grid->loopMoves().value(0, 2);
        check(fileComes(), "the moves lie beside the shared pool");
    }
    RestoredLoops& back = restoredLoops();
    back.loops.store(1u);
    back.playing.store(1u);
    back.masterLen.store((long)loopLength);
    back.generation.fetch_add(1u);
    Player e;
    e.wrapLen[0] = loopLength;
    e.ps.publishBySlot(e.ps.getSlot("cmd/master_len"), loopLength);
    e.ps.publishBySlot(e.ps.getSlot("cmd/recorded_beats"), beats);
    e.wait(50);
    check(e.grid->looperPlaying(0) && span(level) > 0.3f && apart(e.levels(0), level) < 0.05f && span(gate) > 0.3f && apart(e.aPass(0, kGate, 0), gate) < 0.05f,
          "after a crash the loop has its level move and its volume effect back");
    check(span(cutoff) > 0.3f && apart(e.cutoffs(0), cutoff) < 0.05f && std::fabs(e.synth.dial(0, 1) - elsewhere) < 1e-6f, "and the synth its move, on the sound it was made with");
    check(send > 0.3f && e.grid->loopMoves().value(0, 2) == send, "and a send stands where the hand left it");
    unlink(kept.c_str());
    back.loops.store(0u);
    unsetenv("ALOOP_SHARED_POOL");
}

void aSendFollowsTheHand() {
    Player d;
    d.record(0, 2000);
    check(loopStrip().loopsAwayFromRest() == 0u, "a fresh loop has nothing for the sound side to do");
    d.down(kApcLooperNote(0));
    d.sweep(kLevel, 100, 60, 50);
    check(loopStrip().loopsAwayFromRest() == 0u, "its level does not count");
    d.sweep(2, 0, 60, 300);
    check(loopStrip().loopsAwayFromRest() == 1u, "a loop with a value of its own is marked");
    d.sweep(3, 0, 60, 300);
    d.up(kApcLooperNote(0));
    const float delay = d.grid->loopMoves().value(0, 2), reverb = d.grid->loopMoves().value(0, 3);
    d.wait(5000);
    check(delay > 0.3f && reverb > 0.3f && !d.grid->loopMoves().repeats(0, 2) && !d.grid->loopMoves().repeats(0, 3) && loopStrip().now(0, LoopValue::Delay) == delay && loopStrip().now(0, LoopValue::Reverb) == reverb,
          "a loop's DELAY and REVERB stay where the hand left them and never repeat");
    d.tap(kApcBtnPlay);
    check(loopStrip().loopsAwayFromRest() == 0u, "and CLEAR ALL takes the mark off");
}

void anyDialKeepsTheHeldLoop() {
    Player d;
    d.record(0, 2000);
    d.sweep(6, 20, 40, 200);
    d.down(kApcLooperNote(0));
    d.sweep(6, 41, 50, 100);
    d.wait(((int)kEraseShownMs + (int)kLoopEraseMs) / 2);
    check(!d.grid->eraseIsNear(0), "nothing blinks");
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    check(d.grid->looperHasContent(0), "a dial that moves while the pad is held, whatever it turns, switches the erase off for that hold");
    d.wait(500);
    d.down(kApcLooperNote(0));
    d.wait(((int)kEraseShownMs + (int)kLoopEraseMs) / 2);
    check(d.grid->eraseIsNear(0), "the next hold blinks");
    d.send(kControlChange, 52, 80);
    d.wait(50);
    check(!d.grid->eraseIsNear(0), "until the pitch knob moves");
    d.up(kApcLooperNote(0));
}

void aNewLoopIsAsAfterPowerOn() {
    const auto everything = [](Player& d) {
        std::vector<float> all;
        d.ps.forEachKept([&](const std::string&, int slot) { all.push_back(d.ps.getBySlot(slot)); });
        for (int host = 0; host < kVolumeEffectHosts; host++) for (int e = 0; e < kVolumeEffects; e++) all.push_back(d.heard(host, e));
        for (int lp = 0; lp < kLooperCount; lp++) for (int v = 0; v < kLoopValues; v++) all.push_back(loopStrip().now(lp, (LoopValue)v));
        return all;
    };
    for (int v = 0; v < kLoopValues; v++) loopStrip().audioPlays((LoopValue)v);
    Player fresh;
    fresh.record(4, 2000);
    const auto wanted = everything(fresh);
    Player d;
    d.record(0, 2000);
    d.record(4, 2000);
    for (const int lp : { 0, 4 }) {
        d.down(kApcLooperNote(lp));
        d.wait(450);
        for (int dial = 0; dial < kLoopValues; dial++) d.sweep(dial, 90, 20, 100);
        d.up(kApcLooperNote(lp));
        d.wait(450);
    }
    d.wait(2500);
    int repeating = 0;
    for (int v = 0; v < kLoopValues; v++) repeating += d.grid->loopMoves().repeats(4, v) ? 1 : 0;
    check(repeating == kLoopValues - 2, "each of a held loop's eight but the two sends repeats once the sound side has it");
    const auto before = everything(d);
    d.tap(kApcBtnPlay);
    d.undo();
    const auto after = everything(d);
    check(before.size() == after.size() && d.grid->loopMoves().repeats(0, 1) && d.grid->loopMoves().repeats(4, 7), "CLEAR ALL and its undo bring them all back");
    d.tap(kApcBtnPlay);
    d.record(4, 2000);
    check(everything(d) == wanted, "after CLEAR ALL a new loop is bit for bit as after power-on, in every value there is");
    d.down(kApcLooperNote(4));
    d.wait(450);
    d.sweep(2, 21, 90, 100);
    d.up(kApcLooperNote(4));
    d.down(kApcLooperNote(4));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(4));
    d.record(4, 2000);
    check(everything(d) == wanted, "the same after the loop alone was erased");
}
}

int main() {
    volumeEffects().audioPlaysThem();
    aHeldLoopsLevelRepeats();
    aHandAlreadyTurningKeepsItsJob();
    twoHeldPadsMoveTogether();
    theFaderForAllLoopsLeavesTheMoveItsShape();
    theSynthsDialsRepeatAndTheGlobalOnesDoNot();
    aCatalogSoundTurnsItsOwnBankAndKeepsItsMoveName();
    aShapeIsKeptWithItsMoves();
    aSynthMoveGoesWithItsLoop();
    aSavedPerformanceSoundsTheSame();
    aNewLoopIsAsAfterPowerOn();
    aSendFollowsTheHand();
    anyDialKeepsTheHeldLoop();
    aCrashBringsTheMovesBackWithTheLoops();
    std::printf("%s\n", failures ? "moves-repeat: FAILED" : "moves-repeat: ALL PASSED");
    return failures ? 1 : 0;
}

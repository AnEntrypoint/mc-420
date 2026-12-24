#include "grid_dispatch.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

using namespace aloop;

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
int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}

constexpr int kAutomationPad = kApcPadAutomation;
constexpr int kPump = 0, kGate = 1, kSwell = 6;
constexpr int64_t kStepMicros = 1000;
constexpr double kSamplesPerStep = 48.0;
constexpr uint32_t kOnlyLoops = (1u << kLooperCount) - 1u;

struct Desk {
    ParamStore ps;
    std::unique_ptr<ApcGrid> grid;
    int64_t now = 20000000;
    double beganAt[kLooperCount] = {};
    float writeIdx[kLooperCount] = {}, flags[kLooperCount] = {}, wrapLen[kLooperCount] = {}, readPos[kLooperCount] = {};
    double speed = 1.0;

    Desk() {
        ApcGrid::bindAll(ps);
        bindInputLevels(ps);
        for (int host = 0; host < kVolumeEffectHosts; host++) for (int e = 0; e < kVolumeEffects; e++) volumeEffects().set(host, e, 0.0f);
        volumeEffects().switchLive(false);
        grid = std::make_unique<ApcGrid>();
        keptLoops().erased.store(0);
        keptLoops().cleared.store(0);
        LooperCommand c;
        while (looperCommands().pop(c)) {}
    }
    unsigned ms() const { return (unsigned)(now / 1000); }
    void step() {
        now += kStepMicros;
        LooperCommand c;
        while (looperCommands().pop(c)) {
            if (c.kind == LooperCommand::Kind::Arm) writeIdx[c.looper] = 0.0f;
            if (c.kind == LooperCommand::Kind::Finish) {
                wrapLen[c.looper] = c.target;
                readPos[c.looper] = std::fmod(writeIdx[c.looper], c.target);
            }
            if (c.kind == LooperCommand::Kind::Erase) keptLoops().erased.fetch_or(1u << c.looper);
            if (c.kind == LooperCommand::Kind::ClearAll) keptLoops().cleared.store(~0u);
        }
        for (int lp = 0; lp < kLooperCount; lp++) {
            writeIdx[lp] += (float)kSamplesPerStep;
            if (wrapLen[lp] > 0.0f) readPos[lp] = std::fmod(readPos[lp] + (float)(kSamplesPerStep * speed), wrapLen[lp]);
        }
        if (now / kStepMicros % 10 == 0) poll();
    }
    void poll() { grid->pollHolds(ms(), GridTelemetry{ writeIdx, flags, wrapLen, 0.0f, readPos, now }, ps, nullptr, nullptr); }
    void wait(int milliseconds) { for (int i = 0; i < milliseconds; i++) step(); }
    void send(uint8_t type, int d1, int d2) {
        currentPressMicros() = now;
        dispatchGridMessage(*grid, MidiMsg{ type, 0, (uint8_t)d1, (uint8_t)d2 }, ms(), ps, nullptr, nullptr, nullptr);
    }
    void down(int note) { send(kNoteOn, note, 127); step(); }
    void up(int note) { send(kNoteOff, note, 0); step(); }
    void tap(int note) { down(note); wait(60); up(note); }
    void record(int looper, int milliseconds) {
        tap(kApcLooperNote(looper));
        wait(milliseconds - 62);
        tap(kApcLooperNote(looper));
        wait(30);
    }
    void set(int dial, float v) {
        currentPressMicros() = now;
        grid->setDial(dial, v, ps, nullptr, nullptr);
        step();
    }
    void ride(int dial, float from, float to, int milliseconds) {
        for (int i = 0; i <= milliseconds / 5; i++) {
            set(dial, from + (to - from) * (float)(i * 5) / (float)milliseconds);
            wait(4);
        }
    }
    float heard(int host, int effect) const { return volumeEffects().amount(host, effect); }
    double place(int looper) const { return (double)readPos[looper] / (double)wrapLen[looper]; }
    void untilPlace(int looper, double at) {
        while (std::fabs(place(looper) - at) > 0.01) step();
    }
    std::vector<float> aPass(int host, int effect, int looper) {
        std::vector<float> pass(200, -1.0f);
        const int steps = (int)(wrapLen[looper] / kSamplesPerStep / speed);
        for (int i = 0; i < steps; i++) {
            step();
            pass[(size_t)std::min(199, (int)(place(looper) * 200.0))] = heard(host, effect);
        }
        return pass;
    }
    uint32_t hostsInUse() const {
        uint32_t hosts = 0;
        for (int host = 0; host < kVolumeEffectHosts; host++) if (volumeEffects().inUse(host)) hosts |= 1u << host;
        return hosts;
    }
    uint32_t loops() const {
        uint32_t state = 0;
        for (int lp = 0; lp < kLooperCount; lp++) state |= (grid->looperHasContent(lp) ? 1u : 0u) << lp;
        return state;
    }
};

float apart(const std::vector<float>& a, const std::vector<float>& b) {
    float worst = 0.0f;
    const size_t count = a.size();
    for (size_t i = 0; i < count; i++) {
        if (a[i] < 0.0f || b[i] < 0.0f) continue;
        float low = 1.0f, high = 0.0f;
        for (const size_t beside : { i + count - 2, i + count - 1, i, i + 1, i + 2 }) {
            const float v = b[beside % count];
            if (v < 0.0f) continue;
            low = std::min(low, v);
            high = std::max(high, v);
        }
        worst = std::max({ worst, low - a[i], a[i] - high });
    }
    return worst;
}
float span(const std::vector<float>& a) {
    float low = 1.0f, high = 0.0f;
    for (const float v : a) if (v >= 0.0f) { low = std::min(low, v); high = std::max(high, v); }
    return high - low;
}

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
    d.wait(1300);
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

int main() {
    nothingPretendsBeforeTheSoundIsThere();
    volumeEffects().audioPlaysThem();
    aPadUnderAutomationIsOnlyMeant();
    aTapIsTheLiveInput();
    theKeyboardsLinkMeansTheSame();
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

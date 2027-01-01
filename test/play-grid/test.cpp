#include "../press-times/settled.h"
#include "apc_leds.h"
#include "grid_dispatch.h"
#include "input_delivery.h"
#include "input_edges.h"
#include "keyboard_map.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/sequencer_voices.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace aloop;

namespace {
Sampler* g_testSampler = nullptr;
SurgeSynth* g_testSynth = nullptr;
Lv2Host* g_testHome = nullptr;
std::map<std::string, float> g_engineCells;
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}
void check(bool ok, const std::string& what) { if (!ok) check(false, what.c_str()); }
}

namespace aloop {
int activeSampleRate() { return 48000; }
PerformanceStore* AudioThread::performances() { return nullptr; }
int AudioThread::blockSizeSamples() const { return 64; }
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const { return {}; }
Sampler* AudioThread::sampler() const { return g_testSampler; }
SurgeSynth* AudioThread::synth() const { return g_testSynth; }
Lv2Host* AudioThread::homeFx() const { return g_testHome; }
static bool g_linkKeepsItsTempo = false;
static double g_linkTempo = 0.0;
void LinkBridge::imposeTempo(double bpm) { if (g_linkKeepsItsTempo) g_linkTempo = bpm; }
LinkBridge::LinkBridge() {}
LinkBridge::~LinkBridge() {}
void LinkBridge::resetTempoAuthority() {}
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const {
    BeatNow now{};
    if (g_linkKeepsItsTempo) now.bpm = g_linkTempo;
    return now;
}
LinkSnapshot LinkBridge::audioRead() const { return {}; }
bool PerformanceStore::save(const PerformanceControls&) { return false; }
void PerformanceStore::refreshList() {}
bool PerformanceStore::load(int) { return false; }
bool PerformanceStore::remove(int) { return false; }
bool PerformanceStore::restoreRemoved() { return false; }
void PerformanceStore::adopt(const LooperParamSlots&) {}
void PerformanceStore::acknowledgeFailedLoad() {}
Lv2Host::ControlHandle Lv2Host::resolveControl(const std::string& symbol) const { return { { &g_engineCells[symbol] } }; }
}

namespace {
constexpr int kFrames = 64;
constexpr int kDrumButton = 66;
constexpr int kStateButton = 0;
constexpr int kKnobCc[8] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr double kBeatFrames = 24000.0;

constexpr int kPlayButton = 0x5B;
constexpr int kSampleButton = 65;
float g_noTelemetry[kLooperCount] = {};

std::unordered_map<uint32_t, std::string> shippedControls() {
    const std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind("test/play-grid")) + "config/controls.conf");
    std::unordered_map<uint32_t, std::string> nameOfKey;
    for (std::string control, name; file >> control >> name;) {
        const bool isNote = control.rfind("note", 0) == 0;
        nameOfKey[controlMapKey(isNote, std::atoi(control.c_str() + (isNote ? 4 : 2)))] = name;
    }
    return nameOfKey;
}

struct Desk {
    std::unique_ptr<ParamStore> params = std::make_unique<ParamStore>();
    InputEdges edges;
    int source = edges.open();
    AudioThread* via = nullptr;
    LinkBridge* link = nullptr;
    std::vector<LooperCommand> commands;
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();
    std::unique_ptr<SequencerVoices> voices = std::make_unique<SequencerVoices>();
    std::unique_ptr<ApcGrid> grid;
    ApcLeds leds;
    AudioThread audio;
    std::map<int, int> light;
    long block = 0;
    int strikes = 0;
    int endings = 0;
    std::set<int> struck;
    double loudest = 0.0;

    std::array<int16_t, kMidiKeyCount> slotOfKey{};

    Desk() {
        bindControls(*params, shippedControls(), {}, slotOfKey.data());
        ApcGrid::bindAll(*params);
        bindInputLevels(*params);
        grid = std::make_unique<ApcGrid>();
        g_testSampler = sampler.get();
        via = &audio;
        keptLoops().erased.store(0);
        keptLoops().cleared.store(0);
        collect();
        commands.clear();
    }
    unsigned ms() const { return 10000u + (unsigned)(block * kFrames / 48); }
    double beat() const { return (double)block * kFrames / kBeatFrames; }

    void run(double beats) {
        const double until = beat() + beats;
        while (beat() < until - 1e-9) step();
    }
    void step() {
        grid->pollHolds(ms(), GridTelemetry{ g_noTelemetry, g_noTelemetry, g_noTelemetry, 0.0f }, *params, nullptr, via);
        collect();
        grid->followPattern(&voices->sequencer(), *params, sampler.get(), nullptr);
        float out[kFrames] = {};
        BeatSource now;
        now.haveLoop = true;
        now.loopJustCreated = block == 0;
        now.loopBeats = 16.0;
        now.loopPhaseBeats = std::fmod(beat(), 16.0);
        now.loopBeatsPerSample = 1.0 / kBeatFrames;
        voices->run(now, kFrames, *sampler, (SurgeSynth*)nullptr);
        for (int i = 0; i < voices->noteCount(); i++) {
            (voices->notes()[i].on ? strikes : endings)++;
            if (voices->notes()[i].on) struck.insert(voices->notes()[i].note);
        }
        sampler->renderInto(out, kFrames, voices->notes(), voices->noteCount());
        for (const float v : out) loudest = std::max(loudest, 32768.0 * std::fabs((double)v));
        block++;
    }
    void wait(unsigned milliseconds) { run((double)milliseconds * 48.0 / kBeatFrames); }
    void collect() {
        LooperCommand c;
        while (looperCommands().pop(c)) commands.push_back(c);
    }
    int sent(LooperCommand::Kind kind, int looper = -2) const {
        int n = 0;
        for (const LooperCommand& c : commands) n += c.kind == kind && (looper == -2 || c.looper == looper) ? 1 : 0;
        return n;
    }
    void send(uint8_t type, uint8_t channel, int d1, int d2) {
        const MidiMsg m{ type, channel, (uint8_t)d1, (uint8_t)d2 };
        currentPressMicros() = (int64_t)ms() * 1000;
        deliverInput(edges, *grid, source, m, InputEdges::kKeyLane, ms(), [this](const MidiMsg& meant) { dispatchGridMessage(*grid, meant, ms(), *params, link, via, slotOfKey.data()); });
        collect();
        step();
    }
    void down(int note, uint8_t channel = 0) { send(kNoteOn, channel, note, 127); }
    void up(int note, uint8_t channel = 0) { send(kNoteOff, channel, note, 0); }
    void tap(int note) {
        down(note);
        wait(40);
        up(note);
    }
    void tapsAt(int note, std::initializer_list<unsigned> offsets) {
        const unsigned start = ms();
        for (unsigned at : offsets) {
            while (ms() < start + at) step();
            tap(note);
        }
    }
    void closeSource() {
        grid->abandonGestures(ms());
        edges.close(source, [this](const MidiMsg& m) { dispatchGridMessage(*grid, m, ms(), *params, nullptr, via, slotOfKey.data()); });
        collect();
        source = edges.open();
    }
    void recordLoop(int looper, unsigned lengthMs) {
        tap(kApcLooperNote(looper));
        wait(lengthMs);
        tap(kApcLooperNote(looper));
        wait(50);
    }
    bool loopsIntact(uint32_t mask) const {
        for (int lp = 0; lp < kLooperCount; lp++)
            if ((mask >> lp & 1u) && !grid->looperHasContent(lp)) return false;
        return true;
    }
    float transposeGates() const {
        float sum = 0.0f;
        char name[24];
        for (int v = 0; v < kTransposeVoices; v++) {
            std::snprintf(name, sizeof name, "fx/xpose%d/gate", v);
            sum += params->get(name);
        }
        return sum;
    }
    void makePattern() {
        recordInto(0);
        recordInto(-1);
        pad(kApcPlayModePadNote);
        pad(kApcPlayModePadNote);
        key(48, 0.2);
        run(1.0);
    }
    void pad(int note) {
        grid->onPadPress(note, ms(), *params, nullptr, &audio);
        run(0.04);
        grid->onPadRelease(note, ms(), *params, nullptr, &audio);
    }
    void key(int note, double beats) {
        grid->onKeybedNoteOn(note, 100, *params, sampler.get());
        run(beats);
        grid->onKeybedNoteOff(note, *params, sampler.get());
    }
    void recordInto(int target) {
        sampler->pushEvent(Sampler::EV_REC_START, target, 0);
        step();
        std::vector<int> in(kFrames);
        for (int b = 0; b < 80; b++) {
            for (int i = 0; i < kFrames; i++) in[(size_t)i] = (int)(8000.0 * std::cos(0.05 * (b * kFrames + i)));
            sampler->captureBlock(in.data(), kFrames);
        }
        sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
        step();
    }
    void drumButton() {
        grid->onSamplerBtn66Press(ms(), sampler.get());
        wait(60);
        grid->onSamplerBtn66Release(ms(), sampler.get());
    }
    int drums() const {
        int n = 0;
        for (int k = 0; k < Sampler::NUM_DRUM; k++) n += sampler->drumLoaded(k) ? 1 : 0;
        return n;
    }
    void knob(int dial, int value) { grid->onFxKnobCC(kKnobCc[dial], (uint8_t)value, *params, sampler.get(), nullptr); }
    int lightNow(int note) {
        leds.refresh(ms(), *grid, grid->liveEngaged(), [this](int n, uint8_t velocity) { light[n] = velocity; return true; });
        return light[note];
    }
    void turn(int dial, int steps) {
        grid->turnDialBy(dial, steps, *params, sampler.get(), g_testHome);
        run(0.02);
    }
    float dialShown(int dial) { return grid->dialValue(dial, *params, sampler.get(), nullptr); }
    int padLight(int note) {
        for (int i = 0; i < 2; i++) {
            leds.refresh(ms(), *grid, grid->liveEngaged(), [this](int n, uint8_t velocity) { light[n] = velocity; return true; });
            wait(2100);
        }
        leds.refresh(ms(), *grid, grid->liveEngaged(), [this](int n, uint8_t velocity) { light[n] = velocity; return true; });
        return light[note];
    }
};

void theDrumButtonClearsOnADoubleTap() {
    Desk d;
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    d.recordInto(-1);
    check(d.drums() == 25 && d.sampler->playsNote(90), "25 drums and a keys sample are recorded");
    d.drumButton();
    d.wait(kSettledMs);
    d.drumButton();
    d.wait(100);
    check(d.drums() == 25, "two slow presses clear nothing");
    d.wait(kSettledMs);
    d.grid->onSamplerBtn66Press(d.ms(), d.sampler.get());
    d.key(50, 0.2);
    d.grid->onSamplerBtn66Release(d.ms(), d.sampler.get());
    d.drumButton();
    d.wait(50);
    check(d.drums() >= 24, "a drum recorded between two quick presses is never cleared by them");
}

void aDoubleTapEmptiesAllTwentyFive() {
    Desk d;
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    d.recordInto(-1);
    d.drumButton();
    d.wait(100);
    d.drumButton();
    d.wait(50);
    check(d.drums() == 25, "a double tap waits out its window before it clears");
    d.wait((int)kPlayDoubleTapMs + 50);
    check(d.drums() == 0, "a double tap empties all 25 drums");
    check(d.sampler->playsNote(90), "the keys sample stays");
    d.loudest = 0.0;
    d.key(90, 0.5);
    check(d.loudest > 100.0, "and still sounds");
}

void padsKeysAndDials() {
    Desk d;
    d.recordInto(0);
    d.recordInto(-1);
    d.key(48, 1.0);
    check(d.strikes == 0, "red: a key goes straight to the sampler");
    check(d.padLight(kApcPlayModePadNote) == kLedRed && d.padLight(kApcParametersPadNote) == kLedOff, "the mode pad is red and the parameters pad dark");
    d.pad(kApcParametersPadNote);
    check(d.padLight(kApcParametersPadNote) == kLedYellow, "the parameters pad is yellow while the dials are on its page");
    d.pad(kApcParametersPadNote);
    d.wait(kSettledMs);
    d.pad(kApcPlayModePadNote);
    d.run(std::ceil(d.beat()) - d.beat() - 0.1);
    d.key(48, 4.0);
    check(d.strikes == 16, "yellow: a held drum pad repeats on sixteenths");
    d.run(0.5);
    check(d.strikes == 16 && d.endings == 16, "and stops when it is let go");
    check(d.padLight(kApcPlayModePadNote) == kLedYellow, "the mode pad is yellow");

    const float reverb = d.params->get("fx/reverb");
    d.pad(kApcParametersPadNote);
    bool arpReached = true;
    for (int dial = 0; dial < kPlayDials; dial++) {
        d.knob(dial, 100);
        d.run(0.02);
        arpReached = arpReached && d.voices->sequencer().pattern().dial[kArpPage][dial] == packUnit(100.0f / 127.0f);
    }
    check(arpReached && d.params->get("fx/reverb") == reverb, "every dial reaches its arp parameter and leaves the effects alone");
    d.pad(kApcPlayModePadNote);
    bool sequenceReached = true;
    for (int dial = 0; dial < kPlayDials; dial++) {
        d.knob(dial, 0);
        d.knob(dial, 90);
        d.run(0.02);
        sequenceReached = sequenceReached && d.voices->sequencer().pattern().dial[kSequencePage][dial] == packUnit(90.0f / 127.0f);
    }
    check(sequenceReached, "every dial reaches its sequence parameter");
    check(d.padLight(kApcPlayModePadNote) == kLedGreen && d.padLight(kApcParametersPadNote) != kLedOff, "the mode pad is green and the parameters pad lit");

    d.wait(kSettledMs);
    d.down(kApcBtnShift);
    d.pad(kApcParametersPadNote);
    d.up(kApcBtnShift);
    d.wait(100);
    NotePattern defaults;
    resetPattern(defaults);
    check(std::memcmp(d.voices->sequencer().pattern().dial, defaults.dial, sizeof defaults.dial) == 0, "SHIFT and the parameters pad restore all sixteen");
    if (d.grid->play().dialsOnPage()) {
        d.wait(kSettledMs);
        d.pad(kApcParametersPadNote);
        d.wait(kSettledMs);
    }

    d.key(48, 0.2);
    d.knob(0, 127);
    d.run(0.5);
    d.knob(0, 20);
    d.run(0.5);
    const float last = d.params->get("fx/reverb");
    d.params->setByName("fx/reverb", 0.0f);
    d.strikes = 0;
    d.run(16.0);
    check(d.strikes == 1, "green: a key comes back once in the next 16 beats");
    check(std::fabs(d.params->get("fx/reverb") - last) < 1e-4f && last > 0.0f, "and so does the reverb dial");

    d.grid->onSustainPedal(true, *d.params, d.sampler.get());
    d.pad(kStateButton);
    d.grid->onSustainPedal(false, *d.params, d.sampler.get());
    d.wait(50);
    check(d.grid->play().statePattern(0).noteCount == 1, "sustain and an arrangement button store the pattern with the sampler state");
    d.wait(kSettledMs);
    d.down(kApcBtnShift);
    d.pad(kApcParametersPadNote);
    d.up(kApcBtnShift);
    d.wait(100);
    d.strikes = 0;
    d.run(16.0);
    check(d.strikes == 0 && !d.grid->play().hasPattern(), "SHIFT and the parameters pad empty the pattern");
    d.pad(kStateButton);
    d.wait(50);
    d.strikes = 0;
    d.run(16.0);
    check(d.strikes == 1, "the state's button brings its pattern back");

    d.grid->onStopImmediate(d.ms(), *d.params);
    d.strikes = 0;
    d.run(16.0);
    check(d.strikes == 0 && d.grid->play().hasPattern(), "stop all silences the pattern and keeps it");
}

void repeatedNoteOnsChangeNothing() {
    Desk d;
    d.makePattern();
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    check(d.drums() == 25 && d.grid->play().hasPattern(), "repeats: 25 drums and a pattern to lose");
    d.down(kDrumButton);
    d.wait(150);
    d.down(kDrumButton);
    d.wait(60);
    d.up(kDrumButton);
    d.wait(kSettledMs);
    check(d.drums() == 25, "a repeated note-on 150 ms into a press of 66 clears no drum");
    const bool pageBefore = d.grid->play().dialsOnPage();
    d.down(kApcParametersPadNote);
    d.wait(150);
    d.down(kApcParametersPadNote);
    d.wait(60);
    d.up(kApcParametersPadNote);
    d.wait(kSettledMs);
    d.run(2.0);
    check(d.grid->play().hasPattern() && d.grid->play().dialsOnPage() != pageBefore, "a repeated note-on on pad 38 turns the page once and keeps the pattern");
    d.down(kSampleButton);
    d.step();
    std::vector<int> in(kFrames, 4000);
    for (int b = 0; b < 20; b++) d.sampler->captureBlock(in.data(), kFrames);
    const int recorded = d.sampler->recLen();
    d.wait(150);
    d.down(kSampleButton);
    d.step();
    for (int b = 0; b < 20; b++) d.sampler->captureBlock(in.data(), kFrames);
    check(d.sampler->recording() && d.sampler->recLen() == recorded + 20 * kFrames, "a repeated note-on on 65 does not restart the take");
    d.up(kSampleButton);
    d.wait(50);
}

void aTakeOnTrialKeepsTheOldSampleUntilItIsKept() {
    constexpr int kTakeBlocks = 80;
    Desk d;
    d.recordInto(-1);
    auto keysLength = [&d] { Sampler::Bank live; d.sampler->shareLiveBank(live); return live.chrom.len; };
    auto feed = [&d](int blocks) {
        std::vector<int> in(kFrames, 4000);
        for (int b = 0; b < blocks; b++) d.sampler->captureBlock(in.data(), kFrames);
    };
    auto take = [&d](uint8_t type, uint8_t note) { d.send(type, kKeysTakeChannel, note, type == 0x90 ? 127 : 0); d.step(); };
    const int old = keysLength();
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    d.drumButton(); d.wait(100); d.drumButton(); d.wait((int)kPlayDoubleTapMs + 100);
    check(d.drums() == 0 && d.grid->undoAvailable(), "trial: a drum clear can be undone");
    take(0x90, kKeysTakeOnTrialNote);
    check(d.sampler->recording(), "a press records at once");
    feed(kTakeBlocks);
    check(keysLength() == old, "the old keys sample stays while the take is on trial");
    take(0x80, kKeysTakeOnTrialNote);
    check(!d.sampler->recording() && keysLength() == old, "letting go early throws the take away and keeps the old sample");
    check(d.grid->undoAvailable(), "and leaves the undo of the drum clear alone");
    take(0x90, kKeysTakeOnTrialNote);
    feed(kTakeBlocks);
    take(0x90, kKeysTakeKeepNote);
    feed(kTakeBlocks);
    take(0x80, kKeysTakeKeepNote);
    check(d.sampler->recording(), "a kept take records on until the press ends");
    take(0x80, kKeysTakeOnTrialNote);
    check(keysLength() == 2 * kTakeBlocks * kFrames, "a kept take holds the sound from the press on");
    d.down(kSampleButton);
    feed(kTakeBlocks);
    take(0x90, kKeysTakeOnTrialNote);
    feed(kTakeBlocks / 2);
    take(0x80, kKeysTakeOnTrialNote);
    d.up(kSampleButton);
    d.step();
    check(keysLength() == kTakeBlocks * kFrames * 3 / 2, "a take from the button itself is never put on trial");
    d.down(kSampleButton);
    feed(kTakeBlocks);
    d.up(kSampleButton);
    d.step();
    check(keysLength() == kTakeBlocks * kFrames, "the button still replaces the sample on release");
}

void musicalRateTapsClearNothing() {
    Desk d;
    d.makePattern();
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    d.tapsAt(kDrumButton, {0, 150, 300, 450});
    d.wait(kSettledMs);
    check(d.drums() == 25, "taps on 66 at 0/150/300/450 ms clear no drum");
    d.tapsAt(kApcParametersPadNote, {0, 150, 300, 450});
    d.wait(kSettledMs);
    d.run(2.0);
    check(d.grid->play().hasPattern(), "taps on pad 38 at 0/150/300/450 ms keep the pattern");
    d.tapsAt(kDrumButton, {0, 150});
    d.wait(kSettledMs);
    check(d.drums() == 0, "a clean double tap on 66 clears the drums");
    d.tapsAt(kApcParametersPadNote, {0, 150});
    d.wait(kSettledMs);
    d.run(2.0);
    check(d.grid->play().hasPattern(), "a clean double tap on pad 38 keeps the pattern too");
    d.down(kApcBtnShift);
    d.pad(kApcParametersPadNote);
    d.up(kApcBtnShift);
    d.wait(100);
    check(!d.grid->play().hasPattern(), "SHIFT and pad 38 clear it");
    d.down(kApcBtnShift);
    d.pad(kApcParametersPadNote);
    d.up(kApcBtnShift);
    d.wait(100);

    d.down(kApcBtnShift);
    d.tap(kPlayButton);
    d.up(kApcBtnShift);
    d.run(2.0);
    check(d.grid->play().hasPattern(), "SHIFT+PLAY brings the cleared pattern back");
}

void aClosedSourceLeavesNoGestureBehind() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    d.recordLoop(1, 2000);
    check(d.loopsIntact(0b11), "two loops recorded");
    d.commands.clear();
    d.down(kApcLooperNote(0));
    d.wait(200);
    d.closeSource();
    d.wait(kErasesALoopMs);
    check(d.sent(LooperCommand::Kind::Erase) == 0 && d.sent(LooperCommand::Kind::ClearAll) == 0 && d.loopsIntact(0b11),
          "a source closed while a loop pad is held erases nothing for as long as a hold erases");
    d.down(kApcBtnShift);
    d.wait(200);
    d.closeSource();
    d.wait(kErasesALoopMs);
    check(!d.grid->shiftHeld() && d.commands.empty() && d.loopsIntact(0b11), "a source closed while SHIFT is held lets SHIFT go and pushes nothing");
    d.down(kPlayButton);
    check(d.sent(LooperCommand::Kind::ClearAll) == 1, "PLAY clears all on its press");
    d.wait(200);
    d.closeSource();
    d.commands.clear();
    d.recordLoop(2, 2000);
    d.wait(kErasesALoopMs);
    check(d.sent(LooperCommand::Kind::Erase) == 0 && d.sent(LooperCommand::Kind::ClearAll) == 0 && d.loopsIntact(0b100)
          && d.params->get("cmd/clearall") == 0.0f,
          "a source closed while PLAY is held leaves no clear behind: the next loop stands for as long as a hold erases");
}

void loopPadGestures() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    d.commands.clear();
    d.down(kApcLooperNote(0));
    check(!d.grid->looperPlaying(0), "mute lands on the press");
    d.wait(40);
    d.up(kApcLooperNote(0));
    d.down(kApcLooperNote(0));
    check(d.grid->looperPlaying(0), "unmute lands on the press");
    d.wait(40);
    d.up(kApcLooperNote(0));
    d.tap(kApcLooperNote(1));
    d.wait(1500);
    d.commands.clear();
    d.down(kApcLooperNote(1));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(1));
    check(d.sent(LooperCommand::Kind::Erase) == 0 && d.sent(LooperCommand::Kind::Finish, 1) == 1 && d.loopsIntact(0b11),
          "FINISH held for as long as a hold erases pushes no Erase");
    d.down(kApcLooperNote(0));
    d.wait(300);
    d.tap(kApcLooperNote(1));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    check(d.sent(LooperCommand::Kind::Erase) == 0 && d.loopsIntact(0b11), "another press during the hold cancels the erase");
    const bool playingBefore = d.grid->looperPlaying(0);
    d.down(kApcLooperNote(0));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    check(d.sent(LooperCommand::Kind::Erase, 0) == 1 && !d.grid->looperHasContent(0), "a plain mute press held long enough erases the loop");
    keptLoops().erased.store(1u);
    d.down(kApcBtnShift);
    d.down(kPlayButton);
    check(d.sent(LooperCommand::Kind::Restore, 0) == 1 && d.grid->looperHasContent(0) && d.grid->looperPlaying(0) == playingBefore,
          "SHIFT+PLAY after a hold erase restores that loop as it played before the press");
    d.up(kPlayButton);
    d.up(kApcBtnShift);
    keptLoops().erased.store(0);
}

void shiftPlayUndoesClearAll() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    d.recordLoop(3, 2000);
    d.tap(kApcLooperNote(3));
    d.commands.clear();
    d.tap(kPlayButton);
    check(d.sent(LooperCommand::Kind::ClearAll, LooperCommand::kEveryLooper) == 1 && !d.grid->looperHasContent(0) && !d.grid->looperHasContent(3),
          "PLAY clears every loop");
    keptLoops().cleared.store(0b1001u);
    d.down(kApcBtnShift);
    check(d.grid->undoAvailable() && d.padLight(kPlayButton) == kLedGreen, "under SHIFT the PLAY light shows an undo is there");
    d.tap(kPlayButton);
    check(d.sent(LooperCommand::Kind::Restore, LooperCommand::kEveryLooper) == 1, "SHIFT+PLAY after PLAY pushes Restore(every)");
    check(d.loopsIntact(0b1001) && d.grid->looperPlaying(0) && !d.grid->looperPlaying(3) && d.params->get("cmd/master_len") > 0.0f,
          "and the loops come back with their mutes and the master length");
    d.up(kApcBtnShift);
    keptLoops().cleared.store(0);
    d.down(kApcBtnShift);
    check(!d.grid->undoAvailable() && d.padLight(kPlayButton) == kLedOff, "the step is spent once used");
    d.up(kApcBtnShift);
}

void keybedNoteOffsFollowTheirNoteOn() {
    Desk d;
    d.down(100, 1);
    d.run(0.1);
    check(d.transposeGates() == 1.0f, "a key with no sample opens a transpose gate");
    d.down(kDrumButton);
    d.run(0.1);
    const uint32_t handled = d.sampler->handledEvents();
    d.up(100, 1);
    d.run(0.1);
    check(d.transposeGates() == 0.0f && d.sampler->handledEvents() == handled + 1, "key down, 66 down, key up: EV_NOTE_OFF and the transpose gate closes");
    d.up(kDrumButton);
}

}

void knobsPickUpWhereTheyStand() {
    Desk d;
    d.tap(kApcBtnBuild);
    d.knob(6, 64);
    d.knob(6, 0);
    d.tap(kApcBtnDubFx);
    d.params->setByName("fx/pitch", 5.0f);
    d.knob(6, 1);
    const float pitch = d.params->get("fx/pitch");
    std::printf("knob 7 left at 0 on BUILD, then DUB and one step: fx/pitch 5 -> %.0f\n", pitch);
    check(pitch == 5.0f, "another station with the knob left at 0 moves its dial by at most one step, which is less than a semitone");

    d.knob(0, 90);
    d.params->setByName("fx/reverb", 1.0f);
    const float reverbHeld = d.params->get("fx/reverb");
    d.knob(0, 91);
    const float reverbStep = std::fabs(d.params->get("fx/reverb") - reverbHeld);
    check(std::fabs(reverbHeld - 1.0f) < 0.05f && reverbStep <= 2.0f * 2.0f / 127.0f, "a store reset under a resting knob is picked up, not jumped to");

    d.down(kApcBtnShift);
    d.tap(kApcBtnDubFx);
    d.up(kApcBtnShift);
    int raw = 64;
    d.knob(7, raw);
    d.params->setByName("fx/lpslope", (float)raw / 127.0f);
    float worstStep = 0.0f;
    bool clockwiseRises = true;
    for (int detent = 0; detent < 20; detent++) {
        const float before = d.params->get("fx/lpslope");
        d.knob(7, ++raw);
        const float after = d.params->get("fx/lpslope");
        clockwiseRises = clockwiseRises && after >= before;
        worstStep = std::max(worstStep, std::fabs(after - before));
    }
    bool anticlockwiseFalls = true;
    for (int detent = 0; detent < 20; detent++) {
        const float before = d.params->get("fx/lpslope");
        d.knob(7, --raw);
        const float after = d.params->get("fx/lpslope");
        anticlockwiseFalls = anticlockwiseFalls && after <= before;
        worstStep = std::max(worstStep, std::fabs(after - before));
    }
    std::printf("LP slope over 40 mk2 detents from 64/127: worst step %.5f (one CC step %.5f)\n", worstStep, 1.0f / 127.0f);
    check(clockwiseRises && anticlockwiseFalls && worstStep <= 1.0f / 127.0f + 1e-5f, "the LP slope follows each detent by one CC step in its direction");
}

void theSurfaceShowsWhatItDoes() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    check(d.grid->looperPlaying(0), "a loop plays before stop all");
    d.tap(kApcBtnStopAll);
    check(!d.grid->looperPlaying(0) && d.grid->looperHasContent(0), "stop all without SHIFT stops the loops, keeps them and says so");

    d.commands.clear();
    d.tap(kApcLooperNote(1));
    d.wait(1900);
    d.tap(kApcBtnStopAll);
    check(d.grid->looperHasContent(1) && !d.grid->looperPlaying(1) && d.sent(LooperCommand::Kind::Finish, 1) == 1, "stop all finishes a recording loop and keeps the take");
    d.wait(3000);
    d.tap(kApcLooperNote(1));
    check(d.sent(LooperCommand::Kind::Arm, 1) == 1 && d.sent(LooperCommand::Kind::Finish, 1) == 1, "and the next press plays it instead of recording over it");

    Desk dials;
    dials.makePattern();
    dials.tap(kApcParametersPadNote);
    dials.wait(kSettledMs);
    dials.knob(1, 0);
    dials.knob(1, 127);
    const float turned = dials.grid->dialValue(1, *dials.params, dials.sampler.get(), nullptr);
    dials.down(kApcBtnShift);
    dials.pad(kApcParametersPadNote);
    dials.up(kApcBtnShift);
    dials.wait(kSettledMs + 100);
    if (!dials.grid->play().dialsOnPage()) dials.tap(kApcParametersPadNote);
    dials.wait(kSettledMs);
    const float cleared = dials.grid->dialValue(1, *dials.params, dials.sampler.get(), nullptr);
    check(turned > 0.99f && cleared < 0.99f, "clearing the pattern puts the shown dials back too");

    Desk sound;
    sound.down(kApcBtnShift);
    sound.tap(kApcBtnBuild);
    sound.up(kApcBtnShift);
    Sampler::Envelopes e;
    e.filterAttackMs = 500.0f;
    e.ampSustain = 0.25f;
    sound.sampler->setEnvelopes(e);
    check(std::fabs(sound.grid->dialValue(0, *sound.params, sound.sampler.get(), nullptr) - 0.25f) < 1e-4f
          && std::fabs(sound.grid->dialValue(6, *sound.params, sound.sampler.get(), nullptr) - 0.25f) < 1e-4f, "the envelope page shows the sampler's envelopes");
}

void anEndlessKnobTurnsFromWhereTheDialStands() {
    Desk d;
    int turnedByTen = 0;
    for (int dial = 0; dial < kPlayDials; dial++) {
        d.knob(dial, 64);
        const float before = d.dialShown(dial);
        d.turn(dial, 10);
        if (std::fabs(d.dialShown(dial) - before - 10.0f / 127.0f) < 0.01f) turnedByTen++;
    }
    std::printf("%d of %d dials moved by ten steps\n", turnedByTen, kPlayDials);
    check(turnedByTen >= 6, "the first turn moves a dial from where it stands, without a jump");
    d.recordInto(0);
    d.recordInto(-1);
    d.pad(kApcPlayModePadNote);
    d.pad(kApcParametersPadNote);
    bool ends = true;
    for (int dial = 0; dial < kPlayDials; dial++) {
        for (int step = 0; step < 127; step++) d.turn(dial, 1);
        ends = ends && d.dialShown(dial) > 0.98f;
        for (int step = 0; step < 127; step++) d.turn(dial, -1);
        ends = ends && d.dialShown(dial) < 0.02f;
    }
    check(ends, "single steps reach both ends of every play parameter");
}

void loopVolumeAndRadioHolds() {
    Desk d;
    d.via = nullptr;
    const int volume = d.params->getSlot("looper3/vol");
    check(volume >= 0 && d.params->getBySlot(volume, 0.0f) == 1.0f, "a loop's volume exists and starts full");
    d.recordLoop(3, 2000);
    d.params->publishBySlot(volume, 0.25f);
    check(d.params->getBySlot(volume, 1.0f) == 0.25f, "and can be turned down");
    d.grid->pressesComeByRadio(true);
    d.down(kApcLooperNote(3));
    d.wait(((int)kLoopEraseMs + (int)kRadioLoopEraseMs) / 2);
    check(d.grid->looperHasContent(3), "over Bluetooth a hold outlasts the time a lost link takes to show");
    d.wait((int)(kRadioLoopEraseMs - kLoopEraseMs));
    check(!d.grid->looperHasContent(3), "then it erases");
    d.up(kApcLooperNote(3));
    d.grid->pressesComeByRadio(false);
    d.tap(kApcLooperNote(3));
    check(d.params->getBySlot(volume, 0.0f) == 1.0f, "a new take starts at full volume");
}

void formantTurnsWithoutAHole() {
    bool rises = true, mirrors = true;
    float largest = 0.0f;
    for (int raw = 1; raw < 128; raw++) {
        const float step = formantAtDial((float)raw / 127.0f) - formantAtDial((float)(raw - 1) / 127.0f);
        rises = rises && step >= 0.0f;
        largest = std::max(largest, step);
        const float octaves = formantAtDial((float)raw / 127.0f);
        mirrors = mirrors && std::fabs(formantAtDial(dialAtFormant(octaves)) - octaves) < 1e-5f;
    }
    check(rises && largest < 0.026f, "FORMANT climbs evenly over the whole dial, without a jump beside the centre");
    check(formantAtDial(63.0f / 127.0f) == 0.0f && formantAtDial(64.0f / 127.0f) == 0.0f && formantAtDial(65.0f / 127.0f) == 0.0f && formantAtDial(66.0f / 127.0f) > 0.0f, "the centre and one step beside it are exactly off");
    check(formantAtDial(0.0f) == -1.5f && std::fabs(formantAtDial(1.0f) - 1.5f) < 1e-5f && mirrors, "both ends stay where they were and the dial shows what is set");

    Desk d;
    d.grid->onLiveEngageToggle(*d.params);
    int dial = 0;
    while (dial < kPlayDials && kKnobCc[dial] != 53) dial++;
    check(dial < kPlayDials && d.dialShown(dial) == kFormantDialCentre, "FORMANT rests at its centre");
    for (int i = 0; i < 3; i++) d.turn(dial, 1);
    check(d.params->get("fx/formant") > 0.0f && std::fabs(d.dialShown(dial) - 67.0f / 127.0f) < 1e-4f, "single steps leave the centre and are shown");
    for (int i = 0; i < 3; i++) d.turn(dial, -1);
    check(d.params->get("fx/formant") == 0.0f && std::fabs(d.dialShown(dial) - kFormantDialCentre) < 1e-4f, "and come back to exactly off");
}

void fadersSetLoopVolumes() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    d.recordLoop(1, 2000);
    auto volume = [&](int looper) { return d.params->get("looper" + std::to_string(looper) + "/vol"); };
    auto touched = [&](int value) { d.send(kControlChange, 0, kApcTouchedLoopVolumeCc, value); };
    auto all = [&](int value) { d.send(kControlChange, 0, kApcAllLoopsVolumeCc, value); };
    touched(40);
    check(volume(1) == 1.0f && volume(0) == 1.0f, "the first word of a fader only tells where it stands");
    touched(20);
    check(std::fabs(volume(1) - 0.5f) < 1e-3f && volume(0) == 1.0f, "then it takes the loop touched last along from its own volume");
    touched(0);
    check(volume(1) == 0.0f, "its lower end is silence");
    touched(127);
    check(volume(1) == 1.0f, "its upper end is full");
    touched(90);
    touched(64);
    const float balance = volume(1);
    all(100);
    all(20);
    all(100);
    check(volume(0) == 1.0f && volume(1) == balance, "the other fader does not jump either");
    all(70);
    all(50);
    check(balance < 0.6f && std::fabs(volume(0) - 0.5f) < 1e-3f && std::fabs(volume(1) - 0.5f * balance) < 1e-3f, "all loops go down together and keep their balance");
    d.recordLoop(2, 2000);
    check(volume(2) == 1.0f, "a take recorded over quiet loops plays as it was played");
    all(10);
    all(0);
    check(volume(0) == 0.0f && volume(1) == 0.0f && volume(2) == 0.0f, "down to silence");
    all(127);
    check(volume(0) == 1.0f && std::fabs(volume(1) - balance) < 1e-3f && volume(2) == 1.0f, "and back to the balance they had");
    check(d.loopsIntact(0b111), "faders erase nothing");
    d.grid->forgetFaderPlaces(0);
    touched(90);
    check(std::fabs(volume(1) - balance) < 1e-3f, "after a reconnect the first word sets no volume again");
    d.down(kApcLooperNote(1));
    touched(60);
    d.wait(kErasesALoopMs);
    check(d.grid->looperHasContent(1), "moving the fader while its pad is held keeps the loop");
    d.up(kApcLooperNote(1));
}

void theFaderForAllLoopsNeverTraps() {
    Desk d;
    d.via = nullptr;
    auto volume = [&](int looper) { return d.params->get("looper" + std::to_string(looper) + "/vol"); };
    auto put = [&](int looper, float v) { d.params->publishBySlot(d.params->getSlot("looper" + std::to_string(looper) + "/vol"), v); };
    auto all = [&](int value) { d.send(kControlChange, 0, kApcAllLoopsVolumeCc, value); };
    auto touched = [&](int value) { d.send(kControlChange, 0, kApcTouchedLoopVolumeCc, value); };
    auto near = [](float a, float b) { return std::fabs(a - b) < 2e-3f; };
    auto eraseLoop = [&](int looper) { d.down(kApcLooperNote(looper)); d.wait(kErasesALoopMs); d.up(kApcLooperNote(looper)); };
    auto fadeOut = [&] { for (int v : { 127, 90, 45, 10, 0 }) all(v); };
    auto fadeIn = [&] { for (int v : { 10, 45, 90, 127 }) all(v); };
    d.recordLoop(0, 2000);
    fadeOut();
    d.recordLoop(1, 2000);
    check(volume(0) == 0.0f && volume(1) == 1.0f, "a take made while the others are faded out is full");
    for (int i = 0; i < 5; i++) { all(1); all(0); }
    check(volume(1) == 1.0f && volume(0) == 0.0f, "brushing the resting fader does not touch it");
    all(10);
    check(volume(1) == 1.0f && near(volume(0), 10.0f / 127.0f), "bringing the others back does not push it down");
    fadeIn();
    check(volume(0) == 1.0f && volume(1) == 1.0f, "the top is full for both");
    fadeOut();
    check(volume(0) == 0.0f && volume(1) == 0.0f, "and the bottom is silence for both");
    fadeIn();
    all(90);
    all(60);
    d.recordLoop(2, 2000);
    const float quiet = volume(0);
    for (int i = 0; i < 10; i++) { all(59); all(60); }
    check(near(volume(2), 1.0f) && near(volume(0), quiet), "small moves up and down leave every loop where it was");
    all(20);
    check(volume(2) < 0.5f, "a louder new take goes down with the others");
    fadeIn();
    check(volume(0) == 1.0f && volume(2) == 1.0f, "and all come back full");

    fadeOut();
    d.tap(kApcLooperNote(1));
    touched(40);
    touched(80);
    const float lifted = volume(1);
    check(lifted > 0.3f && volume(0) == 0.0f, "one loop can be lifted alone");
    all(2);
    check(volume(1) == lifted, "and stays when the others start to come");
    fadeIn();

    put(0, 1.0f);
    put(1, 0.2f);
    all(126);
    eraseLoop(0);
    check(!d.grid->looperHasContent(0), "the loud loop is erased");
    all(125);
    all(90);
    all(60);
    keptLoops().erased.store(0b1u);
    d.down(kApcBtnShift);
    d.tap(kPlayButton);
    d.up(kApcBtnShift);
    keptLoops().erased.store(0);
    check(d.grid->looperHasContent(0) && near(volume(0), 5.0f * volume(1)), "and brought back as loud as the others now are");
    fadeIn();
    check(near(volume(0), 1.0f) && near(volume(1), 0.2f), "undoing the erase keeps the balance");

    fadeOut();
    d.grid->onClearAll(d.ms(), true, *d.params, nullptr, nullptr);
    d.wait(100);
    d.collect();
    d.recordLoop(0, 2000);
    d.recordLoop(1, 2000);
    put(1, 0.3f);
    all(10);
    all(45);
    fadeIn();
    check(volume(0) == 1.0f && near(volume(1), 0.3f), "after clear all the new loops keep the balance they were given");
    for (int v : { 90, 64, 32, 64, 90, 127 }) all(v);
    check(volume(0) == 1.0f, "and a full loop comes back full");

    Desk restarted;
    restarted.via = nullptr;
    restarted.recordLoop(0, 2000);
    restarted.recordLoop(1, 2000);
    auto again = [&](int value) { restarted.send(kControlChange, 0, kApcAllLoopsVolumeCc, value); };
    auto level = [&](int looper) { return restarted.params->get("looper" + std::to_string(looper) + "/vol"); };
    restarted.params->publishBySlot(restarted.params->getSlot("looper0/vol"), 0.2f);
    restarted.params->publishBySlot(restarted.params->getSlot("looper1/vol"), 0.1f);
    again(20);
    again(60);
    check(level(0) > 0.45f && near(level(1), 0.5f * level(0)), "loops that come back quiet after a restart can be raised in their balance");
    restarted.grid->fadersAreOf(5);
    again(100);
    check(level(0) > 0.45f && level(0) < 0.6f, "another keyboard's fader only tells its place first");
    restarted.grid->fadersAreOf(0);
    again(61);
    check(level(0) < 0.6f, "and the first one's place is kept");
    check(d.loopsIntact(0b11) && restarted.loopsIntact(0b11), "nothing is erased");
}

void theBalanceOutlivesSilence() {
    auto volumeOf = [](Desk& d, int looper) { return d.params->get("looper" + std::to_string(looper) + "/vol"); };
    auto put = [](Desk& d, int looper, float v) { d.params->publishBySlot(d.params->getSlot("looper" + std::to_string(looper) + "/vol"), v); };
    auto all = [](Desk& d, std::initializer_list<int> values) { for (int v : values) d.send(kControlChange, 0, kApcAllLoopsVolumeCc, v); };
    auto near = [](float a, float b) { return std::fabs(a - b) < 2e-3f; };
    constexpr float kLevels[3] = { 1.0f, 0.4f, 0.15f };
    for (const int restAt : { 0, 30 }) {
        Desk before;
        before.via = nullptr;
        for (int lp = 0; lp < 3; lp++) before.recordLoop(lp, 2000);
        for (int lp = 0; lp < 3; lp++) put(before, lp, kLevels[lp]);
        all(before, { 127, 100, 60, 30 });
        if (restAt == 0) all(before, { 0 });
        const PerformanceControls saved = before.grid->performanceControls(*before.params, before.sampler.get());
        check(saved.balance.known() && near(saved.balance.allLoops, (float)restAt / 127.0f), "a performance is saved with its balance, faded out or not");
        LoopBalance live;
        uint32_t version = 0;
        check(liveLoopBalance().read(live, version) && live.allLoops == saved.balance.allLoops && live.ride[1].volume == saved.balance.ride[1].volume, "the journal sees the same balance");

        const float faded[3] = { volumeOf(before, 0), volumeOf(before, 1), volumeOf(before, 2) };

        if (restAt != 0) all(before, { 0 });
        before.grid->onClearAll(before.ms(), true, *before.params, nullptr, nullptr);
        before.wait(100);
        before.collect();
        check(!before.grid->performanceControls(*before.params, before.sampler.get()).balance.known(), "after clear all there is no balance to keep");
        keptLoops().cleared.store(0b111u);
        before.down(kApcBtnShift);
        before.tap(kApcBtnClearAllNote);
        before.up(kApcBtnShift);
        keptLoops().cleared.store(0);
        check(before.loopsIntact(0b111), "undoing it brings the loops back");
        all(before, { 45, 90, 127 });
        for (int lp = 0; lp < 3; lp++) check(near(volumeOf(before, lp), kLevels[lp]), "and their balance");

        Desk after;
        after.via = nullptr;
        after.wait(50);
        RestoredLoops& back = restoredLoops();
        back.loops.store(0b111);
        back.playing.store(0b111);
        back.masterLen.store(96000);
        back.balance.write(live);
        back.generation.fetch_add(1);
        for (int lp = 0; lp < 3; lp++) put(after, lp, faded[lp]);
        after.wait(50);
        for (int lp = 0; lp < 3; lp++) check(volumeOf(after, lp) == faded[lp], "a restart changes no volume by itself");
        all(after, { restAt });
        for (int lp = 0; lp < 3; lp++) check(volumeOf(after, lp) == faded[lp], "nor does the first word of the fader");
        all(after, { 45, 90, 127 });
        for (int lp = 0; lp < 3; lp++) check(near(volumeOf(after, lp), kLevels[lp]), "after a restart the faded loops come back in the balance they had");
        back.generation.store(0);
    }
}

void aLostKeyboardErasesNothing() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 2000);
    for (int drop = 0; drop < 3; drop++) {
        d.down(kApcLooperNote(0));
        d.wait(500);
        d.closeSource();
        d.wait((int)kRadioLoopEraseMs + 600);
        check(d.grid->looperHasContent(0) && d.sent(LooperCommand::Kind::Erase) == 0, "a link that drops with a loop's pad held erases nothing");
        d.up(kApcLooperNote(0));
        d.wait(100);
        check(d.grid->looperHasContent(0), "nor does the release that comes after its return");
    }
}

void aRecordingOutlivesTheKeyboard() {
    enum class Finishes { SamePad, AnotherControllerWhileAway };
    for (const bool heldAtTheDrop : { false, true }) for (const Finishes finishes : { Finishes::SamePad, Finishes::AnotherControllerWhileAway }) {
        Desk d;
        d.via = nullptr;
        d.recordLoop(0, 2000);
        const int pad = kApcLooperNote(1);
        d.down(pad);
        d.wait(40);
        if (!heldAtTheDrop) d.up(pad);
        d.wait(1000);
        check(d.grid->looperRecording(1), "a loop records");
        const bool firstPlays = d.grid->looperPlaying(0);
        const size_t commandsBefore = d.commands.size();
        d.closeSource();
        d.wait(15000);
        check(d.grid->looperRecording(1) && d.commands.size() == commandsBefore, "the keyboard is gone: the recording goes on and the engine is told nothing");
        check(firstPlays && d.grid->looperPlaying(0) && d.grid->looperHasContent(0), "and the other loop keeps playing");
        if (finishes == Finishes::AnotherControllerWhileAway) {
            const int away = d.source;
            d.source = d.edges.open();
            d.tap(pad);
            d.source = away;
            check(!d.grid->looperRecording(1) && d.grid->looperHasContent(1), "the same pad on another controller finishes it meanwhile");
        }
        const bool stillRecords = d.grid->looperRecording(1);
        const size_t commandsAtReturn = d.commands.size();
        d.up(pad);
        d.wait(2000);
        check(d.grid->looperRecording(1) == stillRecords && d.commands.size() == commandsAtReturn, "a release that comes after the return changes nothing");
        if (stillRecords) {
            d.tap(pad);
            check(!d.grid->looperRecording(1) && d.grid->looperPlaying(1) && d.grid->looperHasContent(1), "after the return the same pad finishes it");
        }
        check(d.sent(LooperCommand::Kind::Erase) == 0, "nothing was erased");
    }
}

void onePressDoesIt() {
    Desk d;
    d.via = nullptr;
    d.tap(kApcPunchNote);
    d.wait(1900);
    check(d.grid->looperRecording(0), "PUNCH records into the first empty loop at the press");
    d.tap(kApcPunchNote);
    d.wait(50);
    check(!d.grid->looperRecording(0) && d.grid->looperHasContent(0), "and finishes it with the next");
    d.tap(kApcPunchNote);
    check(d.grid->looperRecording(1) && d.grid->looperPlaying(0), "the third punches into the next loop while the first plays on");
    d.wait(1900);
    d.tap(kApcLooperNote(1));
    check(!d.grid->looperRecording(1), "the loop's own pad finishes it as well");
    d.down(kApcLooperNote(0));
    d.wait(kErasesALoopMs);
    d.up(kApcLooperNote(0));
    keptLoops().erased.store(1u);
    check(!d.grid->looperHasContent(0) && d.grid->newestUndo() == ApcGrid::Undoable::LoopErase && d.grid->erasedLooper() == 0, "a held pad erases");
    d.tap(kApcUndoNote);
    check(d.grid->looperHasContent(0) && d.grid->looperPlaying(0), "one press on UNDO brings the loop back as it was");
    keptLoops().erased.store(0);
}

void aRunningPartnerKeepsItsTempo() {
    for (const bool partner : { false, true }) {
        Desk d;
        d.via = nullptr;
        d.grid->partnerKeepsTempo(partner);
        d.recordLoop(0, 1900);
        const float bpm = d.params->get("cmd/recorded_bpm"), beats = d.params->get("cmd/recorded_beats");
        check(partner ? std::fabs(bpm - 120.0f) < 0.01f && beats == 4.0f : bpm > 122.0f, partner ? "a first loop fits the tempo of the keyboard that plays" : "without one the first loop sets the tempo");
    }
}

void theFixedDialsNeverChangePlace() {
    Desk d;
    ParamStore& ps = *d.params;
    const auto turn = [&](int first, int dial, int steps) { d.send(kControlChange, kApcPadChannel, first + dial, kDialTurnCentre + steps); };
    for (const int bank : { kApcBtnDubFx, kApcBtnBuild, kApcBtnCloud }) {
        d.tap(bank);
        const float before = ps.get("fx/reverb");
        turn(kApcPlayedDialTurnFirstCc, 0, 5);
        check(ps.get("fx/reverb") > before + 0.07f, "knob 1 is the reverb on every page");
    }
    turn(kApcPlayedDialFineFirstCc, 2, 1);
    check(std::fabs(ps.get("fx/time") - 0.5f - kFineDialTurn) < 1e-5f, "a fine step moves the time by a 1024th");
    turn(kApcPlayedDialTurnFirstCc, 3, 40);
    check(ps.get("fx/hp") > 0.2f && ps.get("fx/lp") == 1.0f, "knob 4 is the high-pass");
    turn(kApcPlayedDialTurnFirstCc, 4, 20);
    check(ps.get("fx/lpres") > 0.1f, "knob 5 is the resonance");
    turn(kApcPlayedDialTurnFirstCc, 5, -40);
    check(ps.get("fx/lp") < 0.8f && ps.get("fx/hp") > 0.2f, "knob 6 is the low-pass and leaves the high-pass alone");
    d.grid->beginBackToBase();
    d.grid->playedDialToBase(3, ps, nullptr, nullptr);
    d.grid->bankToBase(kApcBtnDubFx, ps, nullptr, nullptr);
    check(ps.get("fx/hp") == 0.0f && ps.get("fx/reverb") == 0.0f && ps.get("fx/time") == 0.5f && ps.get("fx/lp") == 1.0f, "back to base");
    d.tap(kApcUndoNote);
    check(ps.get("fx/hp") > 0.2f && ps.get("fx/reverb") > 0.2f, "one undo brings all of them back");
}

void oneFilterOnEveryStation() {
    Desk d;
    ParamStore& ps = *d.params;
    d.knob(3, 10);
    d.knob(3, 60);
    d.knob(5, 120);
    d.knob(5, 80);
    const float highpass = ps.get("fx/hp"), lowpass = ps.get("fx/lp");
    check(highpass > 0.2f && lowpass < 0.9f, "DUB sets the filter");
    for (const int station : { kApcBtnBuild, kApcBtnCloud }) {
        d.tap(station);
        check(ps.get("fx/hp") == highpass && ps.get("fx/lp") == lowpass && d.dialShown(3) == highpass && d.dialShown(5) == lowpass, "another station shows the same filter and changes nothing in it");
    }
    d.turn(3, 10);
    check(ps.get("fx/hp") > highpass + 0.05f, "and its dials turn that filter");
    d.tap(kApcBtnDubFx);
    check(d.dialShown(3) == ps.get("fx/hp"), "DUB shows what CLOUD turned");
}

void aTapDropsAndBringsBack() {
    Desk d;
    ParamStore& ps = *d.params;
    d.tap(kApcBtnBuild);
    check(d.grid->dialPage() == (int)SoundBank::Build, "a tap selects BUILD");
    check(d.padLight(kApcBtnBuild) == kLedOff, "BUILD at rest is dark");
    d.turn(0, 40);
    d.turn(3, 50);
    d.turn(7, 60);
    const float reverb = d.dialShown(0), highpass = ps.get("fx/hp"), pump = d.dialShown(7);
    check(reverb > 0.3f && highpass > 0.3f && pump > 0.4f && d.padLight(kApcBtnBuild) == kLedGreen, "its dials are up and the pad is lit");
    d.down(kApcBtnBuild);
    check(ps.get("fx/hp") == highpass, "pressing it changes nothing");
    d.up(kApcBtnBuild);
    check(d.dialShown(0) == 0.0f && d.dialShown(7) == 0.0f && ps.get("fx/hp") == 0.0f && d.padLight(kApcBtnBuild) == kLedOff, "letting go drops it to clean, filter and all");
    d.tap(kApcBtnBuild);
    check(d.dialShown(0) == reverb && d.dialShown(7) == pump && ps.get("fx/hp") == highpass, "the next tap brings it back");
    d.tap(kApcBtnBuild);
    d.turn(1, 80);
    d.tap(kApcBtnBuild);
    check(d.dialShown(1) == 0.0f && d.dialShown(0) == 0.0f, "a dial turned after the drop starts anew, so the next tap drops again");
    d.tap(kApcBtnBuild);
    check(d.dialShown(1) > 0.5f && d.dialShown(0) == 0.0f, "and what came back is the new one");

    ps.setByName("fx/reverb", 1.0f);
    d.tap(kApcBtnCloud);
    d.turn(1, 90);
    check(d.dialShown(1) > 0.6f && d.padLight(kApcBtnCloud) == kLedGreen, "BLEND lights CLOUD");
    d.tap(kApcBtnCloud);
    check(d.dialShown(1) == 0.0f && ps.get("fx/reverb") == 1.0f, "dropping CLOUD leaves DUB's reverb alone");
    check(d.dialShown(2) == 0.65f && d.dialShown(6) == 0.5f, "TIME and PITCH rest where they sound good");
}

void aHeldStationLendsItsSecondLayer() {
    Desk d;
    ParamStore& ps = *d.params;
    d.turn(0, 30);
    const float reverb = ps.get("fx/reverb");
    d.down(kApcBtnBuild);
    check(d.grid->dialPage() == (int)SoundBank::BuildHold, "held, the dials are BUILD's second layer");
    d.knob(5, 20);
    d.knob(5, 90);
    const float drive = d.dialShown(5);
    d.wait((int)kHoldEraseMs);
    d.up(kApcBtnBuild);
    check(drive > 0.4f && d.grid->dialPage() == (int)SoundBank::Dub && ps.get("fx/reverb") == reverb && ps.get("fx/lp") == 1.0f, "let go after a turn, DUB is back and nothing of it moved");
    d.knob(5, 89);
    check(ps.get("fx/lp") > 0.98f, "and the knob goes on from where DUB's dial stands");
    Desk loops;
    loops.via = nullptr;
    loops.recordLoop(0, 1900);
    loops.wait(300);
    loops.down(kApcBtnBuild);
    loops.tap(kApcLooperNote(0));
    loops.up(kApcBtnBuild);
    check(loops.grid->looperIsSidechainSource(0) && loops.grid->looperPlaying(0) && loops.grid->dialPage() == (int)SoundBank::Dub, "a loop pad under the hold chooses the sidechain source and nothing else");

    g_testSampler = d.sampler.get();
    d.down(kApcBtnCloud);
    d.turn(3, 64);
    d.up(kApcBtnCloud);
    check(d.sampler->granulatorEnabled() && d.padLight(kApcBtnCloud) == kLedGreen, "CLOUD held and KEYS up: the keys play grains");
    d.down(kApcBtnCloud);
    const float keys = d.dialShown(3);
    d.turn(3, -127);
    d.up(kApcBtnCloud);
    check(keys > 0.45f && keys < 0.55f && !d.sampler->granulatorEnabled(), "KEYS shows its place and at 0 the keys are the keys");
}

void theBigMovesDropTogether() {
    Desk d;
    ParamStore& ps = *d.params;
    d.down(kApcHoldBigMovesNote);
    check(d.grid->dialPage() == ApcGrid::kBigMovesPage, "the strongest dials of both stations under one hold");
    for (const int dial : { 0, 1, 3, 7 }) d.turn(dial, 60);
    d.up(kApcHoldBigMovesNote);
    d.knob(3, 0);
    d.knob(3, 60);
    const float highpass = ps.get("fx/hp");
    check(d.grid->stationSounds(FxBank::Build) && d.grid->stationSounds(FxBank::Cloud) && d.grid->dialPage() == (int)SoundBank::Dub, "they reach both and leave the station");
    d.tap(kApcHoldBigMovesNote);
    check(!d.grid->stationSounds(FxBank::Build) && !d.grid->stationSounds(FxBank::Cloud) && ps.get("fx/hp") == highpass, "a tap drops both and leaves the fixed filter dials");
    d.tap(kApcHoldBigMovesNote);
    check(!d.grid->stationSounds(FxBank::Build) && !d.grid->stationSounds(FxBank::Cloud), "a second tap does no harm");
    d.tap(kApcUndoNote);
    check(d.grid->stationSounds(FxBank::Build) && d.grid->stationSounds(FxBank::Cloud), "undo brings both back");
}

void aHeldStationGivesTheLowKeysTheMoments() {
    static constexpr const char* kWhite[] = { "throw/reverb", "throw/delay", "punch/freeze", "punch/lowcut", "punch/sweep", nullptr, "punch/tapestop" };
    static constexpr int kWhiteKeys[] = { 0, 2, 4, 5, 7, 9, 11 }, kBlackKeys[] = { 1, 3, 6, 8, 10 };
    for (const int pad : { (int)kApcBtnDubFx, (int)kApcBtnBuild, (int)kApcBtnCloud }) {
        Desk d;
        for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
        d.recordInto(-1);
        ParamStore& ps = *d.params;
        const auto sounds = [&](int n) { return kWhite[n] ? ps.get(kWhite[n]) == 1.0f : d.grid->stationSounds(FxBank::Build); };
        const int page = pad == kApcBtnDubFx ? (int)SoundBank::Dub : d.grid->dialPage();
        d.down(pad);
        const int before = d.strikes;
        for (int n = 0; n < 7; n++) {
            d.down(48 + kWhiteKeys[n], 1);
            check(sounds(n), "a white low key holds its moment while a station pad is down");
            d.up(48 + kWhiteKeys[n], 1);
            check(!sounds(n), "and lets it go");
        }
        for (int n = 0; n < 5; n++) {
            d.down(48 + kBlackKeys[n], 1);
            check(ps.get("fx/microrepeat_div") == (float)(1 << n), "a black low key repeats, shorter to the right");
            d.up(48 + kBlackKeys[n], 1);
            check(ps.get("fx/microrepeat_div") == 0.0f, "until it is let go");
        }
        check(d.strikes == before, "no drum sounds with them");
        d.down(48, 1);
        d.up(pad);
        check(sounds(0) && d.grid->dialPage() == page, "the pad first: the moment stays with its key and the pad was no tap");
        d.up(48, 1);
        check(!sounds(0), "and ends with it");
        d.down(pad);
        d.down(48 + 4, 1);
        d.down(48 + 1, 1);
        d.closeSource();
        check(!sounds(2) && ps.get("fx/microrepeat_div") == 0.0f, "a controller pulled out lets every moment go");
        d.down(48, 1);
        check(!sounds(0), "and its low keys are keys again");
        d.up(48, 1);
    }
    Desk d;
    d.down(kApcBtnDubFx);
    d.wait((int)kDrumsComeFirstMs + 100);
    d.down(48 + 4, 1);
    d.wait((int)kHoldEraseMs + 500);
    const bool stays = d.params->get("punch/freeze") == 1.0f;
    d.up(48 + 4, 1);
    d.up(kApcBtnDubFx);
    check(stays, "a moment held under DUB for longer than a second lasts");
}

void theRulesUnderAHeldStation() {
    Desk d;
    for (int k = 0; k < Sampler::NUM_DRUM; k++) d.recordInto(k);
    d.recordInto(-1);
    ParamStore& ps = *d.params;
    d.down(48 + 11, 1);
    d.up(48 + 11, 1);
    d.wait((int)kStillDrummingMs - 200);
    const int before = d.strikes;
    d.down(kApcBtnBuild);
    d.down(48 + 11, 1);
    check(ps.get("punch/tapestop") == 0.0f, "who was drumming goes on drumming through a tap on BUILD");
    d.wait((int)kDrumsComeFirstMs + 50);
    check(ps.get("punch/tapestop") == 0.0f, "a drum that is down stays a drum");
    d.up(48 + 11, 1);
    d.down(48 + 11, 1);
    check(ps.get("punch/tapestop") == 1.0f, "after a fifth of a second the key is the tape");
    d.up(48 + 11, 1);
    d.up(kApcBtnBuild);
    check(before == d.strikes || before + 1 == d.strikes, "with one drum at most between them");

    d.wait(kSettledMs);
    d.down(kApcBtnShift);
    d.down(kApcBtnBuild);
    d.down(48, 1);
    check(ps.get("throw/reverb") == 0.0f, "with SHIFT the low keys are no moments");
    d.up(48, 1);
    d.up(kApcBtnBuild);
    d.up(kApcBtnShift);

    d.wait(kSettledMs);
    d.grid->momentKeysOf(3, 48);
    d.grid->momentKeysOf(4, ApcGrid::kNoMomentKeys);
    d.grid->momentKeysOf(5, 60);
    d.down(kApcBtnCloud);
    d.grid->fadersAreOf(3);
    d.down(48, 1);
    check(ps.get("throw/reverb") == 0.0f, "another controller's keys stay keys while this one has its own");
    d.up(48, 1);
    d.up(kApcBtnCloud);
    d.wait(kSettledMs);
    d.grid->fadersAreOf(4);
    d.down(kApcBtnCloud);
    d.down(50, 1);
    check(ps.get("throw/delay") == 0.0f, "a drum machine on DIN never plays a moment");
    d.up(50, 1);
    d.grid->fadersAreOf(5);
    d.down(62, 1);
    check(ps.get("throw/delay") == 1.0f, "a pad controller without keys lends the hold to a keyboard, from its lowest key on");
    d.up(62, 1);
    check(ps.get("throw/delay") == 0.0f, "and the key ends it");
    d.up(kApcBtnCloud);
    d.grid->fadersAreOf(0);
}

void aHoldByRadioNeverKeepsStopFromStopping() {
    Desk d;
    d.via = nullptr;
    ParamStore& ps = *d.params;
    d.recordLoop(0, 2000);
    d.wait(2500);
    d.grid->pressesComeByRadio(true);
    d.down(kApcBtnBuild);
    d.down(48, 1);
    check(ps.get("throw/reverb") == 0.0f, "by radio, where a release can be lost, the low keys stay keys");
    d.up(48, 1);
    d.tap(kApcBtnStopAll);
    check(ps.get("punch/cut") == 0.0f && !d.grid->looperPlaying(0), "and STOP ALL always stops");
}

struct Held {
    std::string name;
    std::function<void(Desk&)> press, letGo;
};

std::map<std::string, float> everyParameter(const Desk& d) {
    std::map<std::string, float> all;
    d.params->forEach([&](const std::string& name, int slot) { all[name] = d.params->getBySlot(slot); });
    return all;
}

std::vector<Held> everyNoteThatHoldsAParameter() {
    std::vector<Held> all;
    for (const uint8_t channel : { kApcPadChannel, kMapChannel })
        for (int note = 0; note < 128; note++) {
            const auto send = [=](Desk& d, uint8_t type) {
                d.grid->followTheMap(channel == kMapChannel);
                d.send(type, channel, note, type == kNoteOn ? 127 : 0);
                d.grid->followTheMap(false);
            };
            Desk d;
            d.recordLoop(0, 500);
            const auto before = everyParameter(d);
            send(d, kNoteOn);
            const auto during = everyParameter(d);
            send(d, kNoteOff);
            const auto after = everyParameter(d);
            const bool holds = std::any_of(before.begin(), before.end(), [&](const auto& p) { return during.at(p.first) != p.second && after.at(p.first) == p.second; });
            if (holds) all.push_back({ "note " + std::to_string(note) + " channel " + std::to_string(channel + 1), [=](Desk& on) { send(on, kNoteOn); }, [=](Desk& on) { send(on, kNoteOff); } });
        }
    return all;
}

std::vector<Held> everythingThatCanBeHeld() {
    std::vector<Held> all;
    for (int key = 0; key < kEffectKeys; key++)
        all.push_back({ "effect key " + std::to_string(key),
                        [key](Desk& d) { d.grid->onEffectKey(key, true, *d.params, g_testHome); d.step(); },
                        [key](Desk& d) { d.grid->onEffectKey(key, false, *d.params, g_testHome); d.step(); } });
    for (int note = kApcBtnMicrorepeatFirst; note < kApcBtnMicrorepeatFirst + 5; note++)
        all.push_back({ "repeat button " + std::to_string(note), [note](Desk& d) { d.down(note); }, [note](Desk& d) { d.up(note); } });
    for (int key = 0; key < 12; key++)
        all.push_back({ "moment " + std::to_string(key),
                        [key](Desk& d) { d.down(kApcBtnDubFx); d.down(48 + key, 1); d.up(kApcBtnDubFx); },
                        [key](Desk& d) { d.up(48 + key, 1); } });
    all.push_back({ "cut by STOP ALL", [](Desk& d) { d.down(kApcBtnDubFx); d.down(kApcBtnStopAll); d.up(kApcBtnDubFx); }, [](Desk& d) { d.up(kApcBtnStopAll); } });
    for (const Held& note : everyNoteThatHoldsAParameter()) all.push_back(note);
    return all;
}

std::vector<float> everyDial(Desk& d) {
    std::vector<float> all;
    for (int bank = 0; bank < kSoundBanks; bank++)
        for (int dial = 0; dial < kFxKnobCount; dial++) all.push_back(d.grid->heldDialValue((SoundBank)bank, dial, *d.params, d.sampler.get(), g_testHome));
    return all;
}

void nothingHeldIsEverKept() {
    const auto clear = [](Desk& d) { d.tap(kApcBtnPlay); };
    const auto undo = [](Desk& d) { d.down(kApcBtnShift); d.tap(kApcBtnPlay); d.up(kApcBtnShift); };
    const auto base = [](Desk& d) { d.down(kApcBtnShift); d.down(kApcBtnDubFx); d.wait((int)kHoldEraseMs + 200); d.up(kApcBtnDubFx); d.up(kApcBtnShift); };
    const auto selectBuild = [](Desk& d) { d.tap(kApcBtnBuild); };
    const auto loseTheController = [](Desk& d) { d.closeSource(); };
    using Step = std::function<void(Desk&)>;
    const struct { const char* name; std::vector<Step> held, after; bool dialsReturn; bool losesIt; } ways[] = {
        { "let go", {}, {}, true, false },
        { "clear", { clear }, {}, false, false },
        { "clear, let go, undo", { clear }, { undo }, true, false },
        { "clear, undo, let go", { clear, undo }, {}, true, false },
        { "back to base", { base }, {}, false, false },
        { "back to base, let go, undo", { base }, { undo }, true, false },
        { "back to base, undo, let go", { base, undo }, {}, true, false },
        { "BUILD dropped, let go, brought back", { selectBuild, selectBuild }, { selectBuild }, true, false },
        { "BUILD dropped, brought back, let go", { selectBuild, selectBuild, selectBuild }, {}, true, false },
        { "the controller lost", { loseTheController }, {}, true, true },
        { "clear, the controller lost, undo", { clear, loseTheController }, { undo }, true, true },
    };
    int tried = 0;
    static Lv2Host home;
    for (const bool throughTheEngine : { false, true })
    for (const Held& h : everythingThatCanBeHeld()) {
        for (const auto& way : ways) {
            const bool ownKey = h.name.rfind("effect key", 0) == 0;
            if (way.losesIt && ownKey) continue;
            Desk d;
            g_testHome = throughTheEngine ? &home : nullptr;
            for (auto& [symbol, cell] : g_engineCells) cell = 0.0f;
            if (!throughTheEngine) d.via = nullptr;
            d.recordLoop(0, 500);
            d.grid->setDial(0, 0.4f, *d.params, d.sampler.get(), g_testHome);
            d.down(kApcBtnDubFx);
            d.turn(1, 6);
            d.up(kApcBtnDubFx);
            d.tap(kApcBtnBuild);
            d.turn(6, 6);
            d.tap(kApcBtnDubFx);
            d.wait(100);
            const auto rest = everyParameter(d);
            const auto dials = everyDial(d);
            const auto dialsAreBack = [&] {
                const auto now = everyDial(d);
                return std::equal(now.begin(), now.end(), dials.begin(), [](float a, float b) { return std::fabs(a - b) < 1e-4f; });
            };
            const auto engine = g_engineCells;
            h.press(d);
            const std::string what = h.name + ", " + way.name + (throughTheEngine ? ", heard" : "");
            if (throughTheEngine && h.name == "moment 9") check(g_engineCells.at("build/gate") == 1.0f, what + ": the gate is heard");
            check(dialsAreBack(), what + ": a held control never shows as a dial's value");
            const auto held = everyParameter(d);
            d.params->forEachKept([&](const std::string& name, int) { check(held.at(name) == rest.at(name), what + ": " + name + " is moved by a hold, so it must be bound as held"); });
            for (const Step& step : way.held) step(d);
            if (!way.losesIt) h.letGo(d);
            for (const Step& step : way.after) step(d);
            d.wait(50);
            const auto now = everyParameter(d);
            d.params->forEach([&](const std::string& name, int slot) {
                if (d.params->belongsToWhoeverHoldsIt[(size_t)slot]) check(now.at(name) == rest.at(name), what + ": " + name + " is at rest when nobody holds it");
            });
            if (way.dialsReturn) check(dialsAreBack(), what + ": every dial is where it was");
            if (way.dialsReturn && throughTheEngine) for (const auto& [symbol, cell] : engine) check(std::fabs(g_engineCells.at(symbol) - cell) < 1e-4f, what + ": " + symbol + " is heard as before");
            tried++;
        }
    }
    g_testHome = nullptr;
    std::printf("%d ways to hold and let go\n", tried);
    const auto notes = everyNoteThatHoldsAParameter();
    const auto isHeldBy = [&](int note) { return std::any_of(notes.begin(), notes.end(), [&](const Held& h) { return h.name == "note " + std::to_string(note) + " channel 1"; }); };
    check(tried > 700 && isHeldBy(kApcBtnHalfSpeed) && isHeldBy(kApcBtnDoubleSpeed), "every hold was found and tried in every way");
    for (const Held& h : notes) std::printf("  %s\n", h.name.c_str());
}

void fromTheTopIsNoStateToBringBack() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 1900);
    const auto press = [&] { d.grid->onStageSwitch((int)StageSwitch::FromTheTop, *d.params); };
    press();
    d.tap(kApcBtnPlay);
    check(d.params->get("cmd/from_top") == 1.0f, "clearing presses nothing");
    press();
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.params->get("cmd/from_top") == 2.0f, "and neither does its undo");
}

void runawayFeedbackNeverComesBackByItself() {
    Desk d;
    d.via = nullptr;
    d.recordLoop(0, 1900);
    d.down(kApcBtnDubFx);
    for (int n = 0; n < 12; n++) d.turn(1, 63);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnDubFx);
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    d.up(kApcBtnShift);
    check(d.params->get("fx/feedback") < 0.95f, "undo brings feedback back only as far as it stays calm");
}

std::map<std::string, float> everythingHeard(Desk& d) {
    std::map<std::string, float> all;
    d.params->forEach([&](const std::string& name, int slot) { all[name] = d.params->heardBySlot(slot); });
    return all;
}

void everyHoldMovesOnlyAsLongAsItIsHeld() {
    using Step = std::function<void(Desk&)>;
    const Step clear = [](Desk& d) { d.tap(kApcBtnPlay); };
    const Step base = [](Desk& d) { d.grid->everythingToBase(*d.params, d.sampler.get(), nullptr); };
    const Step lost = [](Desk& d) { d.closeSource(); };
    const struct { const char* name; Step then; bool keepsTheRest, losesIt; } ends[] = {
        { "let go", [](Desk&) {}, true, false },
        { "the controller lost", lost, true, true },
        { "CLEAR ALL, let go", clear, false, false },
        { "back to base, let go", base, false, false },
    };
    const struct { const char* name; std::function<void(Desk&, int, bool)> move; } hands[] = {
        { "a knob", [](Desk& d, int dial, bool up) { d.send(kControlChange, 0, kFxKnobCcNumbers[dial], up ? 110 : 20); } },
        { "the page", [](Desk& d, int dial, bool up) { d.grid->setDial(dial, up ? 0.9f : 0.1f, *d.params, d.sampler.get(), nullptr); d.step(); } },
        { "an endless knob", [](Desk& d, int dial, bool up) { d.grid->turnDialBy(dial, up ? 40 : -40, *d.params, d.sampler.get(), nullptr); d.step(); } },
    };
    int tried = 0;
    int returning = 0;
    for (const HoldRow& row : kHoldTable) {
        if (!row.returns) continue;
        returning++;
        const std::string hold = row.name;
        {
            Desk d;
            const auto before = everythingHeard(d);
            const bool live = d.grid->liveEngaged();
            d.down(row.button);
            d.wait(kSettledMs);
            check(d.grid->heldRow() == &row, hold + ": the button's own row is in hand");
            check((everythingHeard(d) == before || row.held == Hold::Half || row.held == Hold::Double || row.held == Hold::Repeat) && d.grid->liveEngaged() == live, hold + ": held to look, it changes nothing but its own job");
            d.up(row.button);
            d.wait(kSettledMs);
            check(everythingHeard(d) == before && d.grid->liveEngaged() == live && !d.grid->heldRow() && d.commands.empty(), hold + ": and nothing after");
        }
        for (int dial = 0; dial < kDialsOfAHold; dial++)
            for (const auto& hand : hands)
                for (const bool up : { false, true })
                    for (const auto& end : ends) {
                        Desk d;
                        d.via = nullptr;
                        d.recordLoop(0, 500);
                        for (int k = 0; k < kFxKnobCount; k++) d.send(kControlChange, 0, kFxKnobCcNumbers[k], 64);
                        d.wait(kSettledMs);
                        const std::string what = hold + " held, " + hand.name + " on dial " + std::to_string(dial + 1) + (up ? " up, " : " down, ") + end.name;
                        const auto kept = everyParameter(d);
                        const bool there = MomentaryDials::there(row, dial, *d.params);
                        d.down(row.button);
                        const auto heard = everythingHeard(d), keptMeanwhile = everyParameter(d);
                        const float rest = d.grid->heldDialRest(dial, *d.params);
                        check(d.grid->dialValue(dial, *d.params, d.sampler.get(), nullptr) == (there ? rest : 0.0f), what + ": it starts from the value the sound has");
                        hand.move(d, dial, up);
                        const bool atItsEnd = there && std::string(hand.name) != "the page" && (up ? rest >= 1.0f : rest <= 0.0f);
                        check((everythingHeard(d) != heard) == (there && !atItsEnd), what + ": it is heard, and a dark dial does nothing");
                        check(everyParameter(d) == keptMeanwhile, what + ": what is kept does not move");
                        check(d.grid->isAway(row.held) == there, what + ": the button shows that something is away");
                        check(!d.grid->undoAvailable() || !there || everyParameter(d) == keptMeanwhile, what + ": nothing to undo");
                        end.then(d);
                        if (!end.losesIt) d.up(row.button);
                        d.wait(MomentaryDials::kGlideMs + 20);
                        const auto after = everyParameter(d);
                        check(everythingHeard(d) == after && !d.grid->isAway(row.held), what + ": everything is heard as it is kept again");
                        if (end.keepsTheRest) check(after == kept, what + ": every value is back");
                        const float standing = d.grid->dialValue(dial, *d.params, d.sampler.get(), nullptr);
                        d.send(kControlChange, 0, kFxKnobCcNumbers[dial], up ? 109 : 21);
                        if (std::string(hand.name) == "a knob" && end.keepsTheRest) check(std::fabs(d.grid->dialValue(dial, *d.params, d.sampler.get(), nullptr) - standing) < 0.05f, what + ": touched normally afterwards the dial does not jump");
                        tried++;
                    }
    }
    std::printf("%d dials moved in a hold\n", tried);
    check(tried == returning * kDialsOfAHold * 24, "every hold and every dial was tried");
}

void aHoldGlidesBackAndTwoHoldsKeepApart() {
    Desk d;
    ParamStore& ps = *d.params;
    const auto heard = [&](const char* name) { return ps.heardBySlot(ps.getSlot(name)); };
    const auto page = [&](int dial, float v) { d.grid->setDial(dial, v, ps, d.sampler.get(), nullptr); d.step(); };
    d.down(kDrumButton);
    page(0, 0.2f);
    check(std::fabs(heard("drums/level") - 0.2f) < 1e-4f, "DRUM and the first dial: the drums go down");
    d.down(64);
    page(4, 1.0f);
    page(1, 0.0f);
    check(heard("fx/pitch") == 12.0f && heard("fx/lp") == 0.0f && std::fabs(heard("drums/level") - 0.2f) < 1e-4f, "LIVE held as well: its dials move, the drums stay down");
    page(1, 0.9f);
    check(heard("fx/lp") == ps.get("fx/lp") && heard("fx/hp") > 0.7f, "one filter dial closes from either side");
    d.up(kDrumButton);
    d.wait(MomentaryDials::kGlideMs / 2);
    check(heard("drums/level") > 0.3f && heard("drums/level") < 0.95f, "let go, the drums glide back");
    d.wait(MomentaryDials::kGlideMs);
    check(heard("drums/level") == ps.get("drums/level") && heard("fx/pitch") == 12.0f, "to where they were, while LIVE still holds its own");
    d.up(64);
    d.wait(MomentaryDials::kGlideMs + 20);
    check(heard("fx/pitch") == 0.0f && heard("fx/hp") == ps.get("fx/hp"), "and LIVE's come back with LIVE");
}

void theHeldMetronomeTurnsTheTempo() {
    g_linkKeepsItsTempo = true;
    g_linkTempo = 120.0;
    {
        Desk d;
        ParamStore& ps = *d.params;
        const auto page = [&](int dial, float v) { d.grid->setDial(dial, v, ps, d.sampler.get(), nullptr); d.step(); };
        const int before = d.grid->shuffleMode();
        LinkBridge link;
        d.via = nullptr;
        d.link = &link;
        d.down(kApcBeatPadNotes[0]);
        check(d.grid->heldRow() == &holdRow(Hold::Metronome) && std::fabs(d.grid->dialValue(0, ps, d.sampler.get(), nullptr) - 0.5f) < 1e-3f, "the metronome held without a loop: the first dial stands at the tempo");
        page(0, 0.25f);
        page(3, 0.9f);
        check(std::fabs(g_linkTempo - 90.0) < 0.11 && ps.get("fx/hp") == 0.0f, "a turn sets the tempo, the other dials rest");
        d.up(kApcBeatPadNotes[0]);
        check(d.grid->shuffleMode() == before && !d.grid->heldRow(), "and the press was no tap");
        d.tap(kApcBeatPadNotes[0]);
        check(d.grid->shuffleMode() != before, "a tap still is one");
        d.recordLoop(0, 1900);
        const double playing = g_linkTempo;
        d.down(kApcBeatPadNotes[0]);
        check(!d.grid->heldRow(), "with a loop the dials keep their job");
        page(0, 0.9f);
        check(g_linkTempo == playing, "and the tempo is the loop's");
        d.up(kApcBeatPadNotes[0]);
    }
    g_linkKeepsItsTempo = false;
    g_linkTempo = 0.0;
}

void twoHoldsShareADial() {
    Desk d;
    ParamStore& ps = *d.params;
    const auto heard = [&](const char* name) { return ps.heardBySlot(ps.getSlot(name)); };
    const auto page = [&](int dial, float v) { d.grid->setDial(dial, v, ps, d.sampler.get(), nullptr); d.step(); };
    d.down(64);
    page(3, 0.6f);
    d.down(kApcBtnHalfSpeed);
    check(d.grid->dialValue(3, ps, d.sampler.get(), nullptr) == 0.6f, "HALF pressed while LIVE holds the reverb: its dial starts from what is heard");
    page(3, 0.8f);
    d.up(64);
    d.wait(MomentaryDials::kGlideMs + 20);
    check(std::fabs(heard("throw/reverb") - 0.8f) < 1e-4f, "LIVE let go leaves the reverb to HALF");
    d.up(kApcBtnHalfSpeed);
    d.wait(MomentaryDials::kGlideMs + 20);
    check(heard("throw/reverb") == ps.get("throw/reverb"), "and it returns with HALF");
    d.down(kApcBtnMicrorepeatFirst);
    d.down(kApcBtnMicrorepeatFirst + 2);
    page(4, 1.0f);
    d.up(kApcBtnMicrorepeatFirst);
    d.wait(MomentaryDials::kGlideMs + 20);
    check(heard("fx/pitch") == 12.0f, "one of two repeats let go: the pitch stays");
    d.up(kApcBtnMicrorepeatFirst + 2);
    d.wait(MomentaryDials::kGlideMs + 20);
    check(heard("fx/pitch") == 0.0f, "with the last it returns");
    d.send(kControlChange, 0, kFxKnobCcNumbers[0], 20);
    d.send(kControlChange, 0, kFxKnobCcNumbers[0], 30);
    const float station = ps.get("fx/reverb");
    d.down(kApcBtnDoubleSpeed);
    d.send(kControlChange, 0, kFxKnobCcNumbers[0], 60);
    check(ps.get("fx/reverb") > station, "a hand that turns already keeps its dial when DOUBLE is pressed");
    d.up(kApcBtnDoubleSpeed);
}

void liveTapsAsBeforeAndLooksWhenHeld() {
    Desk d;
    d.down(64);
    check(d.grid->liveEngaged(), "LIVE answers on the press");
    d.up(64);
    check(d.grid->liveEngaged(), "a tap leaves it on");
    d.down(60, 1);
    const float sounding = d.transposeGates();
    d.down(64);
    d.grid->setDial(0, 0.8f, *d.params, d.sampler.get(), nullptr);
    d.wait((int)kLiveTapMs + 150);
    d.up(64);
    check(sounding == 1.0f && d.transposeGates() == 1.0f && d.grid->liveEngaged(), "a key that sounds through LIVE goes on when LIVE is held for its dials");
    d.tap(64);
    check(!d.grid->liveEngaged() && d.transposeGates() == 0.0f, "a tap still ends it");
}

void anInputPadHeldLevelsItsInput() {
    Desk d;
    ParamStore& ps = *d.params;
    const auto level = [&](int input) { return d.grid->inputLevel(input, ps); };
    const auto knob = [&](int value) { d.send(kControlChange, 0, 48, value); };
    const bool first = d.grid->inputRecordable(0), second = d.grid->inputRecordable(1);
    d.tap(14);
    check(d.grid->inputRecordable(0) == !first && level(0) == 0.5f, "a tap on an input's pad switches it, on the press");
    d.tap(14);
    knob(64);
    const float standing = ps.get("fx/reverb");
    d.down(14);
    check(d.grid->inputRecordable(0) == !first, "a press switches at once");
    knob(74);
    check(d.grid->inputRecordable(0) == first && level(0) > 0.5f && level(1) == 0.5f, "a knob turned while it is held puts the switch back and moves that input's level");
    check(ps.get("fx/reverb") == standing, "the knob's own dial stays");
    knob(54);
    check(level(0) == 0.5f, "on the way past the middle it stands at 0 dB");
    knob(44);
    check(level(0) < 0.5f, "and goes on from there");
    d.up(14);
    check(d.grid->inputRecordable(0) == first, "letting go changes nothing more");
    const float kept = level(0);
    knob(60);
    check(level(0) == kept && ps.get("fx/reverb") != standing, "then the knob is its own dial again");
    d.down(14);
    d.down(22);
    d.grid->turnPlayedDial(0, 0.1f, ps, nullptr, nullptr);
    check(level(0) > kept && level(1) == 0.6f, "both held: both levels move, also from endless knobs");
    d.up(14);
    d.up(22);
    check(d.grid->inputRecordable(0) == first && d.grid->inputRecordable(1) == second, "and both switches are as before");

    d.tap(kApcLooperNote(0));
    d.down(14);
    check(d.grid->inputRecordable(0) == first, "while a take runs the press does not switch");
    knob(90);
    d.up(14);
    check(d.grid->inputRecordable(0) == first && level(0) > kept, "a turn moves only the level: no hole in the take");
    d.tap(14);
    check(d.grid->inputRecordable(0) == !first, "a tap switches when it is let go");
    d.tap(14);
    d.wait(1500);
    d.tap(kApcLooperNote(0));
    d.wait(1500);

    d.down(14);
    d.closeSource();
    knob(30);
    const float lost = level(0);
    knob(100);
    check(level(0) == lost, "a controller pulled out lets go of the input");
    if (d.grid->inputRecordable(0) != first) d.tap(14);
    d.grid->onClearAll(d.ms(), true, ps, nullptr, d.via);
    d.wait(2500);
    d.grid->onClearAll(d.ms(), false, ps, nullptr, d.via);
    check(level(0) == lost && level(1) == 0.6f, "CLEAR ALL leaves the levels");
    d.grid->everythingToBase(ps, d.sampler.get(), nullptr);
    check(level(0) == 0.5f && level(1) == 0.5f, "back to base puts them at 0 dB");
    d.grid->onUndo(ps, nullptr, d.via);
    check(level(0) == lost && level(1) == 0.6f, "and its undo brings them back");
}

void twoControllersOnOneLowKeyHoldEachForItself() {
    Desk d;
    ParamStore& ps = *d.params;
    const int other = d.edges.open();
    d.grid->momentKeysOf(other, 48);
    int turns = 0;
    const auto dispatch = [&](const MidiMsg& meant) {
        turns += meant.channel == kMomentChannel ? 1 : 0;
        dispatchGridMessage(*d.grid, meant, d.ms(), ps, nullptr, d.via, nullptr);
    };
    const auto from = [&](int source, uint8_t type, uint8_t channel, int note) {
        d.grid->fadersAreOf(source);
        deliverInput(d.edges, *d.grid, source, MidiMsg{ type, channel, (uint8_t)note, (uint8_t)(type == kNoteOn ? 127 : 0) }, InputEdges::kKeyLane, d.ms(), dispatch);
        d.step();
    };
    from(d.source, kNoteOn, 0, kApcBtnDubFx);
    from(d.source, kNoteOn, 1, 52);
    from(d.source, kNoteOff, 0, kApcBtnDubFx);
    from(other, kNoteOn, 0, kApcBtnCloud);
    from(other, kNoteOn, 1, 52);
    check(ps.get("punch/freeze") == 1.0f && turns == 1, "a second controller on the same low key joins the moment and does not start it anew");
    from(other, kNoteOff, 1, 52);
    check(ps.get("punch/freeze") == 1.0f, "the second lets go first: the first still holds it");
    from(d.source, kNoteOff, 1, 52);
    check(ps.get("punch/freeze") == 0.0f && turns == 2, "and ends it");
    from(other, kNoteOff, 0, kApcBtnCloud);
    d.wait(kSettledMs);
    from(d.source, kNoteOn, 0, kApcBtnDubFx);
    from(d.source, kNoteOn, 1, 52);
    from(d.source, kNoteOff, 0, kApcBtnDubFx);
    from(other, kNoteOn, 1, 52);
    check(ps.get("punch/freeze") == 1.0f, "a second controller that plays the same key as a note does not end the moment");
    from(d.source, kNoteOff, 1, 52);
    check(ps.get("punch/freeze") == 0.0f, "the moment ends with the key that began it, not with the note");
    d.wait(kSettledMs);
    from(d.source, kNoteOn, 0, kApcBtnDubFx);
    from(d.source, kNoteOn, 1, 52);
    from(other, kNoteOff, 1, 52);
    check(ps.get("punch/freeze") == 1.0f, "a note let go on another controller leaves the moment alone");
    d.edges.letGo(d.source, dispatch);
    check(ps.get("punch/freeze") == 0.0f, "a controller that is lost takes its moment along");
    turns = 0;
    from(d.source, kNoteOn, 1, 52);
    check(turns == 0, "and its key is a key again");
}

void aMomentLastsUntilTheLastLetsGo() {
    Desk d;
    ParamStore& ps = *d.params;
    const int keyboard = d.edges.open();
    d.grid->momentKeysOf(keyboard, 60);
    const auto from = [&](int source, uint8_t type, uint8_t channel, int note) {
        const MidiMsg m{ type, channel, (uint8_t)note, (uint8_t)(type == kNoteOn ? 127 : 0) };
        d.grid->fadersAreOf(source);
        deliverInput(d.edges, *d.grid, source, m, InputEdges::kKeyLane, d.ms(), [&](const MidiMsg& meant) { dispatchGridMessage(*d.grid, meant, d.ms(), ps, nullptr, d.via, nullptr); });
        d.step();
    };
    from(d.source, kNoteOn, 0, kApcBtnDubFx);
    from(d.source, kNoteOn, 1, 52);
    from(d.source, kNoteOff, 0, kApcBtnDubFx);
    from(keyboard, kNoteOn, 0, kApcBtnCloud);
    from(keyboard, kNoteOn, 1, 64);
    from(d.source, kNoteOff, 1, 52);
    check(ps.get("punch/freeze") == 1.0f, "two controllers hold the freeze: one lets go and it lasts");
    from(keyboard, kNoteOff, 1, 64);
    check(ps.get("punch/freeze") == 0.0f, "the last one ends it");
    from(keyboard, kNoteOff, 0, kApcBtnCloud);
    from(d.source, kNoteOn, 0, kApcBtnDubFx);
    from(d.source, kNoteOn, 1, 52);
    from(d.source, kNoteOff, 0, kApcBtnDubFx);
    from(keyboard, kNoteOn, 0, kApcBtnCloud);
    from(keyboard, kNoteOn, 1, 64);
    d.grid->fadersAreOf(d.source);
    d.closeSource();
    check(ps.get("punch/freeze") == 1.0f, "a controller pulled out lets go of its own only");
    from(keyboard, kNoteOff, 1, 64);
    check(ps.get("punch/freeze") == 0.0f, "and nothing is left behind");
}

void noteRepeatLastsAsLongAsTheFinger() {
    Desk d;
    d.recordInto(0);
    const PlayMode before = d.grid->play().mode();
    d.down(kApcPlayModePadNote);
    check(d.grid->play().mode() == PlayMode::Repeat, "note repeat comes on the press");
    d.down(48, 1);
    d.wait(kSettledMs);
    d.up(48, 1);
    d.up(kApcPlayModePadNote);
    check(d.grid->play().mode() == before, "keys played while it was held: letting go returns to the mode before");
    d.tap(kApcPlayModePadNote);
    check(d.grid->play().mode() == PlayMode::Repeat, "a tap stays");
    d.down(kApcPlayModePadNote);
    d.down(48, 1);
    d.closeSource();
    check(d.grid->play().mode() == PlayMode::Repeat, "a controller pulled out ends the visit");
}

void undoTakesATakeAndThePadBringsItBack() {
    Desk d;
    d.via = nullptr;
    d.padLight(0);
    d.recordLoop(0, 2000);
    d.wait(300);
    d.recordLoop(1, 2000);
    d.wait(300);
    d.tap(kApcLooperNote(2));
    d.wait(300);
    d.down(kApcBtnShift);
    d.tap(kApcBtnPlay);
    check(!d.grid->looperRecording(2) && !d.grid->looperHasContent(2) && d.grid->looperHasContent(1), "SHIFT and PLAY throw a running take away");
    d.tap(kApcBtnPlay);
    check(!d.grid->looperHasContent(1) && d.grid->looperHasContent(0), "and take off a finished one");
    keptLoops().erased.store(0b10);
    d.wait(100);
    check(d.lightNow(kApcLooperNote(1)) == kLedGreenBlink, "its pad blinks green while SHIFT is held");
    d.up(kApcBtnShift);
    d.wait(100);
    check(d.lightNow(kApcLooperNote(1)) == kLedOff, "and only then");
    d.down(kApcBtnShift);
    d.tap(kApcLooperNote(1));
    d.up(kApcBtnShift);
    check(d.grid->looperHasContent(1) && d.grid->looperPlaying(1) && !d.grid->looperRecording(1), "a press there brings it back, playing");
}

void aThrownRunningTakeWaitsOnItsPad() {
    Desk d;
    d.via = nullptr;
    d.padLight(0);
    const auto lengthAsked = [&](LooperCommand::Kind kind, int looper) {
        float asked = -1.0f;
        for (const LooperCommand& c : d.commands) if (c.kind == kind && c.looper == looper) asked = c.target;
        d.commands.clear();
        return asked;
    };
    const auto throwIt = [&] { d.down(kApcBtnShift); d.tap(kApcBtnPlay); d.up(kApcBtnShift); };
    const auto bringBack = [&](int looper) { d.down(kApcBtnShift); d.tap(kApcLooperNote(looper)); d.up(kApcBtnShift); };
    d.tap(kApcLooperNote(4));
    d.wait(2000);
    lengthAsked(LooperCommand::Kind::Erase, 4);
    throwIt();
    const float first = lengthAsked(LooperCommand::Kind::Erase, 4);
    check(first > 1.9f * 48000 && first < 2.2f * 48000 && !d.grid->looperHasContent(4), "a first take that is thrown keeps the length it had at the press");
    keptLoops().erased.store(1u << 4);
    d.down(kApcBtnShift);
    d.wait(100);
    check(d.lightNow(kApcLooperNote(4)) == kLedGreenBlink, "its pad blinks green while SHIFT is held");
    d.up(kApcBtnShift);
    bringBack(4);
    check(d.grid->looperPlaying(4) && d.params->get("cmd/master_len", 0.0f) == first && d.params->get("cmd/master_looper", -1.0f) == 4.0f, "a press there brings it back as the first loop, with its tempo");
    throwIt();
    keptLoops().erased.store(1u << 4);
    check(!d.grid->looperHasContent(4), "and SHIFT and PLAY take it off again as a finished one");
    bringBack(4);
    keptLoops().erased.store(0);
    d.tap(kApcLooperNote(5));
    d.wait(3200);
    lengthAsked(LooperCommand::Kind::Erase, 5);
    throwIt();
    const float later = lengthAsked(LooperCommand::Kind::Erase, 5);
    check(std::fabs(later - 2.0f * first) < 2.0f || std::fabs(later - first) < 2.0f, "a later take keeps the length the grid would have given it");
    keptLoops().erased.store(1u << 5);
    d.tap(kApcLooperNote(5));
    check(d.grid->looperRecording(5) && lengthAsked(LooperCommand::Kind::Forget, 5) == 0.0f, "without SHIFT the pad records anew and the old take goes");
    keptLoops().erased.store(0);
}

void theNextLengthAndTheEraseAreSeen() {
    Desk d;
    d.via = nullptr;
    d.padLight(0);
    d.tap(kApcLooperNote(0));
    const auto column = [&](int a, int b, int c) { return d.lightNow(kApcBeatPadNotes[1]) == a && d.lightNow(kApcBeatPadNotes[2]) == b && d.lightNow(kApcBeatPadNotes[3]) == c; };
    d.wait(1600);
    check(column(kLedOff, kLedOff, kLedOff), "up to a bar nothing is lit");
    d.wait(2200);
    check(column(kLedRed, kLedOff, kLedOff), "near four seconds a press would give two bars");
    d.wait(4100);
    check(column(kLedRed, kLedRed, kLedOff), "near eight seconds four");
    d.tap(kApcLooperNote(0));
    d.wait(100);
    check(column(kLedOff, kLedOff, kLedOff), "after the take the lights are gone");
    d.wait(1000);
    d.down(kApcLooperNote(0));
    d.wait(100);
    check(d.lightNow(kApcLooperNote(0)) != kLedRed, "a pad that is pressed only mutes");
    d.wait(d.grid->eraseHold(d.ms()).needsMs - 300);
    check(d.lightNow(kApcLooperNote(0)) == kLedRed, "the last half second before the erase is steady red");
    d.up(kApcLooperNote(0));
    d.wait(100);
    check(d.grid->looperHasContent(0) && d.lightNow(kApcLooperNote(0)) != kLedRed, "let go in time nothing is erased");
}

void theMetronomePadTapsTheTempoWithShift() {
    Desk d;
    d.down(kApcBtnShift);
    d.tap(kApcBeatPadNotes[0]);
    d.up(kApcBtnShift);
    check(d.grid->shuffleMode() == 0, "SHIFT and the metronome pad never touch the shuffle");
    d.tap(kApcBeatPadNotes[0]);
    check(d.grid->shuffleMode() == 1, "without SHIFT it is the shuffle");
}

void dubIsAHoldLikeTheOthers() {
    Desk d;
    ParamStore& ps = *d.params;
    d.tap(kApcBtnBuild);
    d.down(kApcBtnDubFx);
    check(d.grid->dialPage() == ApcGrid::kEffectsPage, "DUB held lends the second half of its effects");
    for (int n = 0; n < 12; n++) d.turn(1, 63);
    check(ps.get("fx/feedback") == 1.0f, "feedback goes past the edge while it is held");
    d.up(kApcBtnDubFx);
    check(ps.get("fx/feedback") < 0.95f && d.grid->dialPage() == (int)SoundBank::Build, "let go, the echoes fade and BUILD is back");
    const float feedback = ps.get("fx/feedback");
    d.tap(kApcBtnDubFx);
    check(d.grid->dialPage() == (int)SoundBank::Dub, "a tap selects DUB");
    d.tap(kApcBtnDubFx);
    check(d.grid->dialPage() == (int)SoundBank::Dub && ps.get("fx/feedback") == feedback, "and another one cleans nothing");
}

void stopAllUnderAStationCutsAndAloneTakesItselfBack() {
    Desk d;
    d.via = nullptr;
    ParamStore& ps = *d.params;
    d.recordLoop(0, 2000);
    d.recordLoop(1, 2000);
    d.recordLoop(2, 2000);
    d.wait(2500);
    d.tap(kApcLooperNote(2));
    const auto plays = [&] {
        unsigned mask = 0;
        for (int lp = 0; lp < kLooperCount; lp++) mask |= d.grid->looperHasContent(lp) && d.grid->looperPlaying(lp) ? 1u << lp : 0u;
        return mask;
    };
    check(plays() == 0b011, "two loops play, one is muted by hand");
    d.down(kApcBtnBuild);
    d.down(kApcBtnStopAll);
    check(ps.get("punch/cut") == 1.0f && plays() == 0b011, "under a held station STOP ALL cuts and stops nothing");
    d.up(kApcBtnBuild);
    check(ps.get("punch/cut") == 1.0f, "the cut lasts as long as its own button");
    d.up(kApcBtnStopAll);
    check(ps.get("punch/cut") == 0.0f && plays() == 0b011 && d.grid->dialPage() == (int)SoundBank::Dub, "let go, everything is where it was");
    d.down(kApcBtnCloud);
    d.down(kApcBtnStopAll);
    d.closeSource();
    check(ps.get("punch/cut") == 0.0f && plays() == 0b011, "a controller pulled out lets the cut go");

    d.tap(kApcBtnStopAll);
    check(plays() == 0, "alone it stops");
    d.wait(200);
    d.tap(kApcBtnStopAll);
    check(plays() == 0, "hit twice at the end of a song it stays silent");
    d.wait(kSettledMs);
    d.tap(kApcBtnStopAll);
    check(plays() == 0b011, "later it brings back what it stopped, and not the loop muted by hand");
    d.tap(kApcBtnStopAll);
    d.wait(kSettledMs);
    d.tap(kApcLooperNote(2));
    d.tap(kApcLooperNote(2));
    d.tap(kApcBtnStopAll);
    check(plays() == 0, "after a loop pad there is nothing to bring back");
    d.tap(kApcLooperNote(0));
    d.down(kApcBtnShift);
    d.tap(kApcBtnStopAll);
    check(plays() == 0, "SHIFT and STOP ALL stop");
    d.wait(kSettledMs);
    d.tap(kApcBtnStopAll);
    d.up(kApcBtnShift);
    d.wait(kSettledMs);
    d.tap(kApcBtnStopAll);
    check(plays() == 0, "and never start anything");

    d.down(kApcBtnDubFx);
    d.tap(kApcBeatPadNotes[0]);
    d.up(kApcBtnDubFx);
    check(ps.get("cmd/from_top") == 1.0f && d.grid->shuffleMode() == 0, "the metronome pad under a held station asks for all loops from the top");
    d.tap(kApcBeatPadNotes[0]);
    check(ps.get("cmd/from_top") == 1.0f && d.grid->shuffleMode() == 1, "and alone it is the shuffle");
}

void aTapStaysAndAHoldVisits() {
    Desk d;
    d.wait(10);
    d.down(kApcParametersPadNote);
    check(d.grid->dialPage() == ApcGrid::kPlayDialPage, "the parameters come on the press");
    d.turn(1, 20);
    d.up(kApcParametersPadNote);
    check(d.grid->dialPage() == (int)SoundBank::Dub, "held and turned, the dials go back when it is let go");
    d.wait(kSettledMs);
    d.tap(kApcParametersPadNote);
    check(d.grid->dialPage() == ApcGrid::kPlayDialPage, "a tap stays there");
    d.wait(kSettledMs);
    d.down(kApcParametersPadNote);
    d.turn(0, 5);
    d.up(kApcParametersPadNote);
    check(d.grid->dialPage() == ApcGrid::kPlayDialPage, "from there a hold visits the station's dials");
    d.wait(kSettledMs);
    d.down(kApcParametersPadNote);
    d.turn(0, 5);
    d.closeSource();
    check(d.grid->dialPage() == ApcGrid::kPlayDialPage, "a controller pulled out ends the visit");
    d.wait(kSettledMs);
    d.tap(kApcParametersPadNote);
    d.wait(kSettledMs);
    check(d.grid->dialPage() == (int)SoundBank::Dub, "a tap goes back");
}

void thePitchDialOfDubIsARealOne() {
    Desk d;
    const auto dial = [&]() { return d.grid->dialValue(6, *d.params, nullptr, nullptr); };
    check(d.params->get("fx/pitch") == 0.0f && dial() == 0.5f, "at power-on DUB's PITCH is untouched and its dial stands in the middle");
    const auto at = [&](float place) { d.grid->setDial(6, place, *d.params, nullptr, nullptr); return d.params->get("fx/pitch"); };
    check(at(0.0f) == -12.0f && at(1.0f) == 12.0f, "its ends are an octave down and up");
    bool whole = true, rising = true;
    float before = -12.0f;
    for (int raw = 0; raw <= 127; raw++) {
        const float now = at((float)raw / 127.0f);
        whole = whole && now == std::round(now) && dial() == (float)raw / 127.0f;
        rising = rising && now >= before && now <= before + 1.0f;
        before = now;
    }
    check(whole && rising, "between them it goes through whole semitones, leaves none out, and the dial stays where it was put");
    check(at(63.0f / 127.0f) == 0.0f && at(64.0f / 127.0f) == 0.0f && at(62.0f / 127.0f) == 0.0f && at(65.0f / 127.0f) == 0.0f, "the middle is easy to find by hand");
    d.params->setByName("fx/pitch", -7.0f);
    check(semitonesAtDial(dial()) == -7.0f, "a pitch set elsewhere shows on the dial");
}

void oldPatternsTurnNoNewDial() {
    auto written = std::make_unique<NotePattern>(), read = std::make_unique<NotePattern>();
    resetPattern(*written);
    const int lanes[] = { soundLane(SoundBank::Dub, 1), soundLane(SoundBank::Build, 6), soundLane(SoundBank::Cloud, 1), soundLane(SoundBank::BuildHold, 3), soundLane(SoundBank::CloudHold, 7) };
    for (const int lane : lanes) written->points[written->pointCount++] = PatternPoint{ (uint16_t)(written->pointCount * 10), 1000, (uint8_t)lane, 0 };
    std::vector<uint8_t> bytes(kMaxPatternBytes);
    const size_t size = writePattern(*written, bytes.data(), bytes.size());
    check(size > 0 && readPattern(bytes.data(), size, *read) && read->pointCount == 5, "every station dial survives a save");
    bool same = true;
    for (int i = 0; i < 5; i++) same = same && read->points[i].lane == lanes[i];
    check(same, "and comes back as itself");
    const size_t firstLane = size - 5 * kPatternPointBytes + 4;
    bytes[firstLane + kPatternPointBytes] = (uint8_t)soundLane(SoundBank::Build, 6);
    bytes[firstLane + 2 * kPatternPointBytes] = (uint8_t)soundLane(SoundBank::Cloud, 1);
    check(readPattern(bytes.data(), size, *read) && read->pointCount == 3, "moves of the retired dials in an old file are dropped");
    written->points[0].lane = (uint8_t)soundLane(SoundBank::Dub, 6);
    check(writePattern(*written, bytes.data(), bytes.size()) == size && readPattern(bytes.data(), size, *read) && read->pointCount == 5 && read->points[0].lane == written->points[0].lane, "a move of DUB's PITCH survives a save");
    bytes[firstLane] = (uint8_t)soundLane(SoundBank::Dub, 6);
    check(readPattern(bytes.data(), size, *read) && read->pointCount == 4, "one from before PITCH had a middle was never heard and is dropped");
}

struct Player : Desk {
    void press(int note) { down(note, InputEdges::kKeybedChannel); }
    void letGo(int note) { up(note, InputEdges::kKeybedChannel); }
    std::set<int> soundOf(int note) {
        struck.clear();
        press(note);
        run(1.6);
        letGo(note);
        run(0.5);
        return struck;
    }
    void choose(int lowKey) {
        wait(kSettledMs);
        down(kApcParametersPadNote);
        press(lowKey);
        letGo(lowKey);
        up(kApcParametersPadNote);
        wait(kSettledMs);
    }
    void chooseOnTheSecondTap(int lowKey) {
        wait(kSettledMs);
        tap(kApcParametersPadNote);
        down(kApcParametersPadNote);
        press(lowKey);
        letGo(lowKey);
        up(kApcParametersPadNote);
        wait(kSettledMs);
    }
    bool onThePage() { return grid->dialPage() == ApcGrid::kPlayDialPage; }
};

void aSecondTapIsTheScale() {
    Player d;
    d.wait(kSettledMs);
    const KeyHarmony& h = d.grid->harmony();
    d.tap(kApcParametersPadNote);
    check(d.onThePage() && !h.isOn(), "the first tap turns the page at once");
    d.wait(100);
    d.down(kApcParametersPadNote);
    check(!d.onThePage() && h.scaleIsOn(), "the second within 0.4 s takes that back and switches the scale on, on the press");
    d.up(kApcParametersPadNote);
    check(d.padLight(kApcParametersPadNote) == kLedRed, "the pad is red");
    d.wait(kSettledMs);
    d.tapsAt(kApcParametersPadNote, { 0, 150 });
    check(!h.scaleIsOn() && !d.onThePage(), "two taps again and it is off");
    d.wait(kSettledMs);
    d.tapsAt(kApcParametersPadNote, { 0, 150, 300 });
    check(!h.scaleIsOn() && d.onThePage(), "three taps end where one ends");
    d.wait(kSettledMs);
    d.tapsAt(kApcParametersPadNote, { 0, 150, 300, 450 });
    check(h.scaleIsOn() && d.onThePage(), "four where two end");
    d.wait(kSettledMs);
    d.tapsAt(kApcParametersPadNote, { 0, 150 });
    d.wait(kSettledMs);
    d.tap(kApcParametersPadNote);
    d.wait(kSettledMs);
    d.tap(kApcParametersPadNote);
    d.tap(kApcPlayModePadNote);
    d.tap(kApcParametersPadNote);
    check(!h.scaleIsOn(), "a pad between two taps makes them two single ones");
    d.wait(kSettledMs);
    d.down(kApcParametersPadNote);
    d.turn(2, 5);
    d.up(kApcParametersPadNote);
    d.tap(kApcParametersPadNote);
    check(!h.scaleIsOn(), "a used hold is no first tap");
}

void oneKeyPlaysAChord() {
    Player d;
    d.recordInto(-1);
    d.wait(kSettledMs);
    d.press(72);
    check(d.sampler->activeVoices() == 1, "a key is one note");
    d.letGo(72);
    d.wait(1500);
    d.choose(48);
    check(d.grid->harmony().chordIsOn() && std::string(d.grid->harmony().chordName()) == "MINOR" && !d.onThePage(), "pad 38 held and the lowest key choose the minor chord, and the page is as before");
    check(d.padLight(kApcParametersPadNote) == kLedGreen, "the pad is green");
    d.press(72);
    check(d.sampler->activeVoices() == 3, "then a key sounds as three notes at once");
    d.letGo(72);
    d.wait(1500);
    d.press(50);
    check(d.sampler->activeVoices() == 1, "one of the lowest twelve stays one note");
    d.letGo(50);
    d.wait(1500);
    d.tap(kApcPlayModePadNote);
    check(d.soundOf(72) == std::set<int>({ 72, 75, 79 }), "with the repeat on it is the chord that repeats");
    d.press(72);
    d.press(75);
    d.run(0.3);
    d.letGo(72);
    d.struck.clear();
    d.run(1.0);
    check(d.struck == std::set<int>({ 75, 78, 82 }), "a note two keys share sounds on until both are let go");
    d.choose(50);
    d.letGo(75);
    d.run(1.0);
    d.struck.clear();
    d.run(1.0);
    check(d.struck.empty(), "a chord changed under held keys leaves no note behind");
    check(d.soundOf(72) == std::set<int>({ 72, 75, 79, 82 }), "and the next key plays the new one");
    d.recordInto(75 - 48 < Sampler::NUM_DRUM ? 75 - 48 : 24);
    d.choose(48);
    check(d.soundOf(65) == std::set<int>({ 65, 68 }), "a chord leaves out the note that would strike a drum");
    check(d.soundOf(72) == std::set<int>({ 72 }), "a drum is never a chord");
    d.choose(48);
    check(!d.grid->harmony().chordIsOn() && d.soundOf(65) == std::set<int>({ 65 }), "the same key again switches the chord off");
}

void backToBaseSwitchesChordAndScaleOff() {
    Player d;
    d.choose(48);
    d.chooseOnTheSecondTap(50);
    const float before = d.params->get("cmd/key_harmony");
    check(d.grid->harmony().chordIsOn() && d.grid->harmony().scaleIsOn(), "chord and scale are on");
    d.grid->onClearAll(d.ms(), true, *d.params, nullptr, d.via);
    d.wait(2500);
    d.grid->onClearAll(d.ms(), false, *d.params, nullptr, d.via);
    check(d.params->get("cmd/key_harmony") == before, "CLEAR ALL leaves them on");
    d.grid->everythingToBase(*d.params, d.sampler.get(), nullptr);
    check(!d.grid->harmony().isOn() && d.params->get("cmd/key_harmony") == KeyHarmony().packed(), "back to base switches both off, as after power-on");
    d.grid->onUndo(*d.params, nullptr, d.via);
    check(d.params->get("cmd/key_harmony") == before && d.grid->harmony().root() == 2, "its undo brings both back, with the root");
}

void aWrongKeySoundsAsTheNextRightOneBelow() {
    Player d;
    d.recordInto(-1);
    d.tap(kApcPlayModePadNote);
    d.wait(kSettledMs);
    d.tapsAt(kApcParametersPadNote, { 0, 150 });
    d.wait(kSettledMs);
    check(d.soundOf(73) == std::set<int>({ 72 }) && d.soundOf(75) == std::set<int>({ 75 }) && d.soundOf(76) == std::set<int>({ 75 }), "C minor: C sharp is C, E flat stays, E is E flat");
    d.chooseOnTheSecondTap(50);
    check(d.grid->harmony().scaleIsOn() && d.grid->harmony().root() == 2, "the second press held and a low key choose the root, and the scale stays on");
    check(d.soundOf(72) == std::set<int>({ 72 }) && d.soundOf(75) == std::set<int>({ 74 }), "D minor");
    const float lengthBefore = d.grid->play().dialValue(0);
    d.wait(kSettledMs);
    d.tap(kApcParametersPadNote);
    d.down(kApcParametersPadNote);
    d.turn(0, 20);
    d.up(kApcParametersPadNote);
    check(std::string(d.grid->harmony().scaleName()) == "PHRYGIAN" && d.grid->harmony().scaleIsOn(), "the second press held and dial 1 choose the scale");
    check(d.grid->play().dialValue(0) == lengthBefore && !d.onThePage(), "the dial's own value and the page stay");
    d.choose(50);
    check(d.soundOf(74) == std::set<int>({ 74, 77, 81, 84 }), "the chord is built on the key of the scale");
    check(d.padLight(kApcParametersPadNote) != kLedOff, "the pad is lit");
    std::set<int> colours;
    for (int i = 0; i < 12; i++) {
        colours.insert(d.lightNow(kApcParametersPadNote));
        d.wait(130);
    }
    check(colours == std::set<int>({ kLedGreen, kLedRed }), "green and red take turns");
    const HarmonyNames names = harmonyNames((int)d.params->get("cmd/key_harmony"));
    check(std::string(names.scale) == "D PHRYGIAN" && std::string(names.chord) == "MINOR 7", "the displays are told both names");
    d.wait(kSettledMs);
    d.down(kApcParametersPadNote);
    d.closeSource();
    d.press(48);
    d.letGo(48);
    check(d.grid->harmony().chordIsOn(), "a controller pulled out while it held the pad chooses nothing more");
    d.press(60);
    d.press(48);
    d.down(kApcParametersPadNote);
    d.press(50);
    check(std::string(d.grid->harmony().chordName()) == "MINOR 7", "whoever is drumming keeps the drums for the first fifth of a second");
    d.wait(300);
    d.letGo(50);
    d.press(50);
    check(!d.grid->harmony().chordIsOn(), "after it the low key chooses");
}

void fadersNeedNoCatch() {
    Desk d;
    d.via = nullptr;
    ParamStore& ps = *d.params;
    d.recordLoop(0, 1900);
    d.wait(100);
    const uint8_t places[] = { 0, 40, 0, 0 };
    d.grid->fadersAreOf(1);
    d.grid->faderPlacesAre(1, places);
    const auto volume = [&] { return ps.get("looper0/vol"); };
    check(volume() == 1.0f, "telling where a fader stands moves nothing");
    d.grid->onAllLoopsVolume(39, ps);
    check(volume() < 0.99f && volume() > 0.95f, "the first move acts at once, without a jump");
    float last = volume(), largest = 0.0f;
    for (int v = 38; v >= 0; v--) {
        d.grid->onAllLoopsVolume((uint8_t)v, ps);
        largest = std::max(largest, last - volume());
        last = volume();
    }
    check(last == 0.0f && largest < 0.03f, "it closes the difference on the way and reaches the end");
    for (int v = 1; v < 128; v++) d.grid->onAllLoopsVolume((uint8_t)v, ps);
    check(volume() == 1.0f, "and the other end");
    d.grid->nextMoveIsFinerBy(64);
    d.grid->onAllLoopsVolume(126, ps);
    check(volume() < 1.0f && volume() > 126.0f / 127.0f, "a finer place lies between two steps");
    d.grid->nextMoveIsFinerBy(0);
    d.grid->fadersAreOf(0);
}

void aHoldLendsTheKnobsAndGivesThemBack() {
    Desk d;
    d.via = nullptr;
    ParamStore& ps = *d.params;
    const auto turn = [&](int dial, int steps) { d.send(kControlChange, kApcPadChannel, kApcPlayedDialTurnFirstCc + dial, kDialTurnCentre + steps); };
    d.down(kApcHoldPageFirstNote + (int)SoundBank::DubShift);
    turn(0, 30);
    check(ps.get("fx/dubgate/amt") > 0.2f && ps.get("fx/reverb") == 0.0f, "a held page takes knob 1");
    d.up(kApcHoldPageFirstNote + (int)SoundBank::DubShift);
    turn(0, 30);
    check(ps.get("fx/dubgate/amt") < 0.25f && ps.get("fx/reverb") > 0.2f, "let go, knob 1 is the reverb again and nothing jumped");
    d.recordLoop(0, 1900);
    d.wait(300);
    d.down(kApcLooperNote(0));
    check(!d.grid->looperPlaying(0), "a loop's pad mutes at the press");
    turn(4, -20);
    check(d.grid->looperPlaying(0) && ps.get("looper0/vol") == 1.0f, "a dial without a job in the hold changes nothing, and the press was no tap");
    d.wait(500);
    turn(0, -20);
    check(d.grid->looperPlaying(0) && ps.get("looper0/vol") < 0.86f, "the first knob turned while it is held is that loop's level");
    d.wait(kErasesALoopMs);
    turn(4, -5);
    d.up(kApcLooperNote(0));
    check(d.grid->looperHasContent(0) && d.grid->looperPlaying(0) && ps.get("fx/lpres") == 0.0f, "however long, it erases nothing and turns nothing else");
    d.wait(500);
    turn(4, 20);
    check(ps.get("fx/lpres") > 0.1f, "afterwards the knob is the resonance again");
}

void stopAlsoBringsBack() {
    Desk d;
    d.via = nullptr;
    for (int lp = 0; lp < 3; lp++) { d.recordLoop(lp, 1900); d.wait(300); }
    d.tap(kApcLooperNote(1));
    check(!d.grid->looperPlaying(1), "loop 2 is muted");
    d.tap(kApcStopOrPlayNote);
    check(!d.grid->looperPlaying(0) && !d.grid->looperPlaying(2) && d.loopsIntact(0b111), "stop silences all and keeps them");
    d.tap(kApcStopOrPlayNote);
    check(d.grid->looperPlaying(0) && !d.grid->looperPlaying(1) && d.grid->looperPlaying(2), "the next press brings back what was playing, not what was muted");
}

void theKeysSimplySound() {
    using C = ApcGrid::KeyChoice;
    check(ApcGrid::synthTakesKey(C{ false, true, true, false, false }), "keys of the SMK sound at once");
    check(!ApcGrid::synthTakesKey(C{ false, true, true, false, true }), "a key with a sample plays the sample");
    check(!ApcGrid::synthTakesKey(C{ false, true, true, true, false }), "LIVE makes keys bend the input");
    check(!ApcGrid::synthTakesKey(C{ false, false, true, false, false }), "other keyboards stay as they are");
    check(ApcGrid::synthTakesKey(C{ true, false, true, true, true }), "a synth that is switched on takes every key");
}

struct MapDesk : Desk {
    MapDesk() { grid->followTheMap(true); }
    void tempo(double bpm) {
        const int steps = (int)std::lround(bpm * kWholeTempoStepsPerBpm);
        arrives(kControlChange, kRawFunctionsChannel, kMapWholeTempoLowBitsCc, steps & 127);
        arrives(kControlChange, kRawFunctionsChannel, kMapWholeTempoCc, steps >> 7);
    }
    void arrives(uint8_t type, uint8_t channel, int d1, int d2) {
        const MidiMsg raw{ type, channel, (uint8_t)d1, (uint8_t)d2 };
        MidiMsg out;
        const MapRoute route = routeOnTheMap(raw, out);
        if (route == MapRoute::Nothing) return;
        if (route == MapRoute::AsPlayed) {
            if (channel == kLinkedPadsChannel) out = { type, kApcPadChannel, (uint8_t)kApcLooperNote(d1 - kLinkedLoopFirstNote), (uint8_t)d2 };
            else out.channel = kApcKeybedChannel;
        }
        send(out.type, out.channel, out.d1, out.d2);
    }
    void function(int note) {
        arrives(kNoteOn, kRawFunctionsChannel, note, 127);
        wait(40);
        arrives(kNoteOff, kRawFunctionsChannel, note, 0);
    }
    void loopPad(int loop) {
        arrives(kNoteOn, kLinkedPadsChannel, kLinkedLoopFirstNote + loop, 100);
        wait(40);
        arrives(kNoteOff, kLinkedPadsChannel, kLinkedLoopFirstNote + loop, 0);
    }
    void drum(int n) {
        arrives(kNoteOn, kLinkedPadsChannel, kMapDrumFirstNote + n, 100);
        wait(100);
        arrives(kNoteOff, kLinkedPadsChannel, kMapDrumFirstNote + n, 0);
    }
    void synthTurn(int parameter, int steps) { arrives(kControlChange, kRawSynthChannel, parameter, kDialTurnCentre + steps); }
};

void theKeyboardsInputKeysLevelTheInputs() {
    MapDesk d;
    ParamStore& ps = *d.params;
    const auto key = [&](StageSwitch input, bool down) { d.arrives(down ? kNoteOn : kNoteOff, kRawFunctionsChannel, kMapSwitchFirstNote + (int)input, down ? 127 : 0); };
    const auto turn = [&](int steps) { d.arrives(kControlChange, kRawFunctionsChannel, kMapDialFirstCc, kDialTurnCentre + steps); };
    const bool first = d.grid->inputRecordable(0);
    const float dial = d.grid->playedDialValue(0, ps, nullptr, nullptr);
    const float second = d.grid->playedDialValue(1, ps, nullptr, nullptr);
    key(StageSwitch::Input1, true);
    turn(20);
    check(d.grid->playedDialValue(0, ps, nullptr, nullptr) == d.grid->inputLevel(0, ps) && d.grid->dialValueBesideTheInputs(0, ps, nullptr, nullptr) == dial && d.grid->dialValueBesideTheInputs(1, ps, nullptr, nullptr) == second, "while it is held the first knob shows the level, and the others can still be told as they are");
    key(StageSwitch::Input1, false);
    const float louder = d.grid->inputLevel(0, ps);
    check(louder > 0.5f && d.grid->inputLevel(1, ps) == 0.5f && d.grid->inputRecordable(0) == first, "the keyboard's INPUT 1 held and its first knob move that input's level, and the switch stays");
    turn(20);
    check(d.grid->inputLevel(0, ps) == louder && d.grid->playedDialValue(0, ps, nullptr, nullptr) != dial, "let go, the knob is its own dial again");
    key(StageSwitch::Input1, true);
    key(StageSwitch::Input2, true);
    turn(-10);
    key(StageSwitch::Input2, false);
    key(StageSwitch::Input1, false);
    check(d.grid->inputLevel(0, ps) < louder && d.grid->inputLevel(1, ps) < 0.5f, "both keys held: both levels");
    d.function(kMapSwitchFirstNote + (int)StageSwitch::Input1);
    check(d.grid->inputRecordable(0) == !first, "a tap switches it");
}

void theKeyboardSaysAWholeTempo() {
    g_linkKeepsItsTempo = true;
    g_linkTempo = 120.0;
    {
        MapDesk d;
        LinkBridge link;
        d.via = nullptr;
        d.link = &link;
        d.tempo(133.34);
        check(std::fabs(g_linkTempo - 133.34) < 0.011, "a tempo counted on the keyboard is taken whole");
        d.tempo(20.0);
        d.tempo(300.0);
        check(std::fabs(g_linkTempo - 133.34) < 0.011, "one that no tap could give is left alone");
        d.recordLoop(0, 2000);
        const double withALoop = g_linkTempo;
        d.tempo(90.0);
        check(g_linkTempo == withALoop, "with a loop the loop keeps the tempo");
    }
    g_linkKeepsItsTempo = false;
    g_linkTempo = 0.0;
}

void theNextPadFinishesTheTake() {
    MapDesk d;
    d.via = nullptr;
    d.loopPad(0);
    d.wait(1900);
    d.loopPad(1);
    d.wait(100);
    check(!d.grid->looperRecording(0) && d.grid->looperHasContent(0) && d.grid->looperRecording(1), "an empty pad finishes the running take and records at once");
    d.wait(1800);
    d.function(95);
    d.wait(100);
    check(!d.grid->looperRecording(1) && d.grid->looperHasContent(1), "REC finishes the running take");
    d.function(kApcUndoNote);
    check(d.grid->looperHasContent(0) && !d.grid->looperHasContent(1) && !d.grid->looperRecording(1), "undo takes back the finished take and nothing else");
    keptLoops().erased.store(1u << 1);
    d.function(kApcUndoNote);
    check(d.grid->looperHasContent(1), "the next undo brings it back");
    keptLoops().erased.store(0);
    d.function(95);
    check(d.grid->looperRecording(2), "REC records into the first empty loop after it");
    d.wait(500);
    d.function(kMapDropTakeNote);
    check(!d.grid->looperRecording(2) && !d.grid->looperHasContent(2) && d.loopsIntact(3u), "a dropped take leaves nothing and touches no other loop");
    d.function(95);
    check(d.grid->looperRecording(2), "and REC takes the same loop again");
    d.function(kMapDropTakeNote);
}

void drumsOnTheMapAreOnlyDrums() {
    MapDesk d;
    ParamStore& ps = *d.params;
    d.recordInto(3);
    d.loudest = 0.0;
    d.drum(3);
    check(d.loudest > 100.0, "a drum key plays its drum");
    d.run(4.0);
    d.loudest = 0.0;
    d.drum(7);
    check(d.loudest == 0.0 && !d.grid->liveEngaged(), "an empty drum is silent and leaves LIVE off");
    d.function(kApcLiveLedNote);
    check(!d.grid->liveEngaged(), "LIVE ends with its key");
    d.arrives(kNoteOn, kRawFunctionsChannel, kApcLiveLedNote, 127);
    check(d.grid->liveEngaged(), "LIVE lasts while its key is down");
    d.arrives(kNoteOff, kRawFunctionsChannel, kApcLiveLedNote, 0);
    d.arrives(kNoteOn, kLinkedPadsChannel, 99, 100);
    d.arrives(kControlChange, kRawFunctionsChannel, 72, 100);
    check(ps.get("fx/reverb") == 0.0f && d.grid->isEmpty(), "numbers without a job do nothing");
}

void loopLevelsAndEffectsOnTheMap() {
    MapDesk d;
    d.via = nullptr;
    ParamStore& ps = *d.params;
    d.loopPad(0);
    d.wait(1900);
    d.loopPad(0);
    d.wait(100);
    d.arrives(kControlChange, kRawFunctionsChannel, kMapLoopLevelFirstCc, kDialTurnCentre - 63);
    d.arrives(kControlChange, kRawFunctionsChannel, kMapLoopLevelFirstCc + 1, kDialTurnCentre - 63);
    check(std::fabs(ps.get("looper0/vol") - (1.0f - 63.0f / 1024.0f)) < 1e-3f && ps.get("looper1/vol") == 1.0f, "a loop's level turns finely, an empty loop's not at all");
    d.turn(0, 60);
    const float reverb = ps.get("fx/reverb");
    d.function(kMapEffectsHeldNote);
    check(reverb > 0.3f && ps.get("fx/reverb") == 0.0f, "a tap on FX makes the effects clean");
    d.function(kApcUndoNote);
    check(ps.get("fx/reverb") == reverb, "and undo brings them back");
    d.arrives(kNoteOn, kRawFunctionsChannel, kMapEffectsHeldNote, 127);
    check(d.grid->dialPage() == ApcGrid::kEffectsPage, "FX held lends its own eight");
    d.turn(5, 40);
    d.turn(0, 40);
    d.arrives(kNoteOff, kRawFunctionsChannel, kMapEffectsHeldNote, 0);
    check(d.grid->dialPage() == (int)SoundBank::Dub && ps.get("fx/reverb") == reverb, "a used hold is no tap, and a dial without a job moves nothing");
}

void theSynthOpensFromTheMap() {
    static SurgeSynth synth;
    g_testSynth = &synth;
    {
        MapDesk d;
        d.synthTurn(synthpatch::Cutoff, 0);
        const float base = synth.patchDial(synthpatch::Cutoff);
        d.synthTurn(synthpatch::Cutoff, 63);
        check(std::fabs(synth.patchDial(synthpatch::Cutoff) - base - 63.0f / 1024.0f) < 1e-4f && d.grid->synthParameterTurnedLast() == synthpatch::Cutoff, "a turn moves one number of the patch");
        check(d.grid->synthParameterText(synthpatch::Cutoff)[0] != 0 && d.grid->synthThere(synthpatch::ToPan), "it has a text, and every destination including TO PAN is there");
        const float turned = synth.patchDial(synthpatch::Cutoff);
        const std::string sound = d.grid->synthSoundName();
        d.arrives(kNoteOn, kRawSynthChannel, kSynthNextSoundNote, 127);
        d.arrives(kNoteOff, kRawSynthChannel, kSynthNextSoundNote, 0);
        check(sound != d.grid->synthSoundName(), "the next sound has another name");
        d.function(kApcUndoNote);
        check(sound == d.grid->synthSoundName() && std::fabs(synth.patchDial(synthpatch::Cutoff) - turned) < 1e-4f, "undo brings the sound back as it was turned");
        d.arrives(kNoteOn, kRawSynthChannel, kSynthAsItCameNote, 127);
        d.arrives(kNoteOff, kRawSynthChannel, kSynthAsItCameNote, 0);
        check(std::fabs(synth.patchDial(synthpatch::Cutoff) - base) < 1e-4f, "the sound as it came");
        d.arrives(kControlChange, kRawSynthChannel, kSynthFamilyCc, kDialTurnCentre + 1);
        check(sound != d.grid->synthSoundName(), "the family steps");
        for (int k = 0; k < 3; k++) d.arrives(kControlChange, kRawSynthChannel, kSynthFamilyCc, kDialTurnCentre + 1);
        const int first = d.grid->synthSoundIndex();
        check(std::string(d.grid->synthFamilyName()) == kSoundFamilyNames[kFamiliesOnAShelf] && first == kSoundAtPlace[kNumberedSounds] && first >= synthpatch::kCanonicalSoundCount
              && d.grid->synthKnobDial(0, 0) == synthpatch::bankDialAt(first, 0),
             "family stepping goes on to the second shelf and its sounds' own banks");
        d.arrives(kControlChange, kRawSynthChannel, kSynthSoundCc, kDialTurnCentre + 1);
        check(d.grid->synthSoundIndex() == kSoundAtPlace[kNumberedSounds + 1], "sound stepping follows the places of the pads");
        d.grid->firstMovesAreOnlyPlaces(2);
        d.grid->fadersAreOf(2);
        const float level = synth.patchDial(synthpatch::Level);
        d.arrives(kControlChange, kRawFunctionsChannel, kMapSynthLevelCc, 100);
        const bool stayed = synth.patchDial(synthpatch::Level) == level;
        for (int v = 99; v >= 0; v--) d.arrives(kControlChange, kRawFunctionsChannel, kMapSynthLevelCc, v);
        check(stayed && synth.patchDial(synthpatch::Level) == 0.0f, "fader 1 is the synth's level, from where it stands to the end");
    }
    g_testSynth = nullptr;
}

void theEffectsOfTheHoldsMoveTheMix() {
    MapDesk d;
    ParamStore& ps = *d.params;
    const auto down = [&](uint8_t note) { d.arrives(kNoteOn, kRawFunctionsChannel, note, 127); };
    const auto up = [&](uint8_t note) { d.arrives(kNoteOff, kRawFunctionsChannel, note, 0); };
    const char* const names[] = { "fx/tail", "fx/feedback", "fx/modrate", "fx/tone", "fx/swirl", nullptr, "fx/warble" };
    const auto effects = [&] {
        std::vector<float> now;
        for (const char* const name : names) if (name) now.push_back(ps.get(name, -1.0f));
        return now;
    };
    const auto resting = effects();
    check(resting == std::vector<float>{ 0.5f, 0.5f, 0.3125f, 0.5f, 0.5f, 0.0f } && ps.get("mix/filter") == 0.5f, "the effects rest where they change nothing");
    down(kMapEffectsHeldNote);
    for (int dial = 0; dial < 7; dial++) d.turn(dial, 50);
    const auto turned = effects();
    for (size_t n = 0; n < turned.size(); n++) check(turned[n] > resting[n], "a turn under FX moves its effect");
    up(kMapEffectsHeldNote);
    check(ps.get("fx/tail") == turned[0], "they stay when FX is let go");
    d.function(kMapEffectsHeldNote);
    check(effects() == resting, "a tap on FX rests them all");
    d.function(kApcUndoNote);
    check(ps.get("fx/tail") == turned[0] && ps.get("fx/warble") == turned[5], "and undo brings them back");
    d.function(kMapEffectsHeldNote);

    down(kApcHoldBigMovesNote);
    d.turn(3, -60);
    check(ps.get("mix/filter") < 0.5f, "KNOB BANK and knob 4 sweep the whole mix");
    up(kApcHoldBigMovesNote);
    d.function(kApcHoldBigMovesNote);
    check(ps.get("mix/filter") == 0.5f, "a tap clears the filter");

    const char* const held[] = { "throw/reverb", "throw/delay", "punch/freeze", "punch/lowcut", "punch/sweep", nullptr, "punch/tapestop", "punch/cut" };
    for (int key = 0; key < kEffectKeys; key++) {
        const auto note = (uint8_t)(kMapEffectKeyFirstNote + key);
        const auto sounds = [&] { return held[key] ? ps.get(held[key]) == 1.0f : d.grid->stationSounds(FxBank::Build); };
        check(!sounds(), "a held effect rests");
        down(note);
        check(sounds(), "sounds while its key is down");
        up(note);
        check(!sounds(), "and ends with it");
    }

    down(kMapEffectsHeldNote);
    for (int n = 0; n < 12; n++) d.turn(1, 63);
    check(ps.get("fx/feedback") == 1.0f, "feedback goes past the edge while FX is held");
    down(kMapEffectKeyFirstNote + (int)EffectKey::ThrowDelay);
    up(kMapEffectsHeldNote);
    check(ps.get("fx/feedback") == 1.0f, "and stays there while the throw is held");
    up(kMapEffectKeyFirstNote + (int)EffectKey::ThrowDelay);
    check(ps.get("fx/feedback") < 0.95f && ps.get("fx/feedback") > 0.9f, "let go, the echoes fade again");

    const auto press = [&](StageSwitch which) { d.function((uint8_t)(kMapSwitchFirstNote + (int)which)); };
    press(StageSwitch::FromTheTop);
    press(StageSwitch::FromTheTop);
    check(ps.get("cmd/from_top") == 2.0f, "each press asks once for all loops from the top");
    volumeEffects().audioPlaysThem();
    for (const bool on : { true, false }) {
        press(StageSwitch::Automation);
        check(d.grid->liveIsAutomated() == on && ps.get("fx/gate/mode") == 0.0f, "the keyboard's gate key switches the live input's volume effects on, and off");
    }
    const bool anyBeat = d.grid->quantAllBeats(), first = d.grid->inputRecordable(0), second = d.grid->inputRecordable(1);
    press(StageSwitch::Quantise);
    press(StageSwitch::Input1);
    check(d.grid->quantAllBeats() != anyBeat && d.grid->inputRecordable(0) != first && d.grid->inputRecordable(1) == second, "quantise and input 1 switch, input 2 stays");
    press(StageSwitch::Quantise);
    press(StageSwitch::Input1);
    press(StageSwitch::Input2);
    check(d.grid->quantAllBeats() == anyBeat && d.grid->inputRecordable(0) == first && d.grid->inputRecordable(1) != second, "a second press switches back, input 2 has its own");
    press(StageSwitch::Input2);
}

void eachFaderKnowsWhereItStands() {
    MapDesk d;
    ParamStore& ps = *d.params;
    const auto drums = [&] { return ps.get("drums/level", 0.0f); };
    check(drums() == 1.0f, "at power-on the drums are at their full level");
    const uint8_t places[] = { 10, 20, 60, 90 };
    d.grid->fadersAreOf(2);
    d.grid->faderPlacesAre(2, places);
    d.arrives(kControlChange, kRawFunctionsChannel, kMapDrumsLevelCc, 59);
    check(drums() < 1.0f && drums() > 0.95f, "fader 3 is the drums' level and acts from its first step");
    for (int v = 58; v >= 0; v--) d.arrives(kControlChange, kRawFunctionsChannel, kMapDrumsLevelCc, v);
    check(drums() == 0.0f, "down to silence");
    for (int v = 1; v < 128; v++) d.arrives(kControlChange, kRawFunctionsChannel, kMapDrumsLevelCc, v);
    check(drums() == 1.0f, "and up to where it was");
}

void withoutTheMapItsNumbersDoNothing() {
    MapDesk d;
    d.grid->followTheMap(false);
    d.recordInto(3);
    d.loudest = 0.0;
    d.drum(3);
    d.function(kMapEffectsHeldNote);
    check(d.loudest == 0.0 && d.grid->dialPage() == (int)SoundBank::Dub, "the map's numbers count only from a keyboard that follows it");
}

void noControllerJumps() {
    Desk d;
    ParamStore& ps = *d.params;
    d.grid->firstMovesAreOnlyPlaces(1);
    d.grid->firstMovesAreOnlyPlaces(2);
    d.grid->fadersAreOf(1);
    ps.setByName("fx/reverb", 0.5f);
    d.knob(0, 100);
    check(ps.get("fx/reverb") == 0.5f, "a controller's first message only says where its knob stands");
    d.knob(0, 101);
    const float after = ps.get("fx/reverb");
    check(after > 0.5f && after < 0.57f, "the next one turns from where the dial stands");
    d.grid->fadersAreOf(2);
    d.knob(0, 3);
    check(ps.get("fx/reverb") == after, "a second controller has its own places");
    d.grid->fadersAreOf(1);
    d.knob(0, 102);
    check(ps.get("fx/reverb") > after && ps.get("fx/reverb") < 0.62f, "and leaves the first one's alone");
    d.grid->fadersAreOf(2);
    ps.setByName("fx/lpslope", 0.5f);
    d.grid->onSlopeFader(20, ps);
    const bool waited = ps.get("fx/lpslope") == 0.5f;
    d.grid->onSlopeFader(21, ps);
    check(waited && std::fabs(ps.get("fx/lpslope") - 0.5f) < 0.02f, "the slope fader neither");
    d.grid->fadersAreOf(0);
    d.knob(1, 90);
    check(std::fabs(ps.get("fx/delay") - 90.0f / 127.0f) < 0.01f, "a script's single value is taken as it is");
}

void keysTurnTheDialsOfAHeldPage() {
    Desk d;
    ParamStore& ps = *d.params;
    d.down(kApcHoldPageFirstNote + (int)SoundBank::DubShift);
    d.down(kApcFirstDrumKey, kApcKeybedChannel);
    d.up(kApcFirstDrumKey, kApcKeybedChannel);
    check(ps.get("fx/dubgate/amt") > 0.05f && d.grid->dialPage() == (int)SoundBank::DubShift, "a key row turns the dials of a held page");
    d.down(kApcFirstDrumKey + kFxKnobCount, kApcKeybedChannel);
    d.up(kApcFirstDrumKey + kFxKnobCount, kApcKeybedChannel);
    check(ps.get("fx/dubgate/amt") < 0.05f, "and the next row of keys turns them back");
    d.up(kApcHoldPageFirstNote + (int)SoundBank::DubShift);
}

using Scene = void (*)();
constexpr Scene kScenes[] = {
    theKeyboardSaysAWholeTempo, theNextPadFinishesTheTake, drumsOnTheMapAreOnlyDrums, loopLevelsAndEffectsOnTheMap, theSynthOpensFromTheMap,
    theEffectsOfTheHoldsMoveTheMix, eachFaderKnowsWhereItStands, withoutTheMapItsNumbersDoNothing, noControllerJumps,
    theSurfaceShowsWhatItDoes, knobsPickUpWhereTheyStand, anEndlessKnobTurnsFromWhereTheDialStands, theDrumButtonClearsOnADoubleTap,
    aDoubleTapEmptiesAllTwentyFive, padsKeysAndDials, repeatedNoteOnsChangeNothing, aTakeOnTrialKeepsTheOldSampleUntilItIsKept,
    musicalRateTapsClearNothing, aClosedSourceLeavesNoGestureBehind, loopPadGestures, loopVolumeAndRadioHolds,
    formantTurnsWithoutAHole, fadersSetLoopVolumes, theFaderForAllLoopsNeverTraps, shiftPlayUndoesClearAll,
    keybedNoteOffsFollowTheirNoteOn, aLostKeyboardErasesNothing, aRecordingOutlivesTheKeyboard, onePressDoesIt,
    aRunningPartnerKeepsItsTempo, theKeysSimplySound, stopAlsoBringsBack, aHoldLendsTheKnobsAndGivesThemBack, keysTurnTheDialsOfAHeldPage,
    oneFilterOnEveryStation, aHeldStationGivesTheLowKeysTheMoments, theRulesUnderAHeldStation, aHoldByRadioNeverKeepsStopFromStopping,
    nothingHeldIsEverKept, fromTheTopIsNoStateToBringBack, runawayFeedbackNeverComesBackByItself, aMomentLastsUntilTheLastLetsGo,
    twoControllersOnOneLowKeyHoldEachForItself, everyHoldMovesOnlyAsLongAsItIsHeld, aHoldGlidesBackAndTwoHoldsKeepApart, theHeldMetronomeTurnsTheTempo,
    twoHoldsShareADial, liveTapsAsBeforeAndLooksWhenHeld, anInputPadHeldLevelsItsInput, theKeyboardsInputKeysLevelTheInputs,
    backToBaseSwitchesChordAndScaleOff, noteRepeatLastsAsLongAsTheFinger, undoTakesATakeAndThePadBringsItBack, aThrownRunningTakeWaitsOnItsPad,
    theNextLengthAndTheEraseAreSeen, theMetronomePadTapsTheTempoWithShift, dubIsAHoldLikeTheOthers, stopAllUnderAStationCutsAndAloneTakesItselfBack,
    aTapStaysAndAHoldVisits, aSecondTapIsTheScale, oneKeyPlaysAChord, aWrongKeySoundsAsTheNextRightOneBelow,
    aTapDropsAndBringsBack, aHeldStationLendsItsSecondLayer, theBigMovesDropTogether, oldPatternsTurnNoNewDial,
    thePitchDialOfDubIsARealOne, theFixedDialsNeverChangePlace, fadersNeedNoCatch, theBalanceOutlivesSilence,
};

int main(int argc, char** argv) {
    const size_t shares = argc > 2 ? (size_t)std::atoi(argv[2]) : 1;
    const size_t share = argc > 2 ? (size_t)std::atoi(argv[1]) - 1 : 0;
    if (shares == 0 || share >= shares) return 2;
    samplePoolConfigure(256u << 20);
    for (size_t scene = share; scene < std::size(kScenes); scene += shares) kScenes[scene]();
    std::printf("play-grid: %s\n", failures ? "FAIL" : "ALL PASSED");
    return failures ? 1 : 0;
}

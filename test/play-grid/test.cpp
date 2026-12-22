#include "apc_leds.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/sequencer_voices.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

using namespace aloop;

namespace {
Sampler* g_testSampler = nullptr;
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
Sampler* AudioThread::sampler() const { return g_testSampler; }
void LinkBridge::imposeTempo(double) {}
void LinkBridge::resetTempoAuthority() {}
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const { return {}; }
LinkSnapshot LinkBridge::audioRead() const { return {}; }
bool PerformanceStore::save(const PerformanceControls&) { return false; }
void PerformanceStore::refreshList() {}
bool PerformanceStore::load(int) { return false; }
bool PerformanceStore::remove(int) { return false; }
void PerformanceStore::adopt(const LooperParamSlots&) {}
void PerformanceStore::acknowledgeFailedLoad() {}
Lv2Host::ControlHandle Lv2Host::resolveControl(const std::string&) const { return {}; }
}

namespace {
constexpr int kFrames = 64;
constexpr int kDrumButton = 66;
constexpr int kStateButton = 0;
constexpr int kKnobCc[8] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr double kBeatFrames = 24000.0;

struct Desk {
    std::unique_ptr<ParamStore> params = std::make_unique<ParamStore>();
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();
    std::unique_ptr<SequencerVoices> voices = std::make_unique<SequencerVoices>();
    std::unique_ptr<ApcGrid> grid;
    ApcLeds leds;
    AudioThread audio;
    std::map<int, int> light;
    long block = 0;
    int strikes = 0;
    int endings = 0;
    double loudest = 0.0;

    Desk() {
        ApcGrid::bindAll(*params);
        grid = std::make_unique<ApcGrid>();
        g_testSampler = sampler.get();
    }
    unsigned ms() const { return 10000u + (unsigned)(block * kFrames / 48); }
    double beat() const { return (double)block * kFrames / kBeatFrames; }

    void run(double beats) {
        const double until = beat() + beats;
        while (beat() < until - 1e-9) step();
    }
    void step() {
        grid->followPattern(&voices->sequencer(), *params, sampler.get(), nullptr);
        int out[kFrames] = {};
        BeatSource now;
        now.haveLoop = true;
        now.loopJustCreated = block == 0;
        now.loopBeats = 16.0;
        now.loopPhaseBeats = std::fmod(beat(), 16.0);
        now.loopBeatsPerSample = 1.0 / kBeatFrames;
        voices->run(now, kFrames, *sampler, (SurgeSynth*)nullptr);
        for (int i = 0; i < voices->noteCount(); i++) (voices->notes()[i].on ? strikes : endings)++;
        sampler->renderInto(out, kFrames, voices->notes(), voices->noteCount());
        for (int v : out) loudest = std::max(loudest, std::fabs((double)v));
        block++;
    }
    void wait(unsigned milliseconds) { run((double)milliseconds * 48.0 / kBeatFrames); }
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
        grid->onSamplerBtn66Release(sampler.get());
    }
    int drums() const {
        int n = 0;
        for (int k = 0; k < Sampler::NUM_DRUM; k++) n += sampler->drumLoaded(k) ? 1 : 0;
        return n;
    }
    void knob(int dial, int value) { grid->onFxKnobCC(kKnobCc[dial], (uint8_t)value, *params, sampler.get(), nullptr); }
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
    d.wait(600);
    d.drumButton();
    d.wait(100);
    check(d.drums() == 25, "two slow presses clear nothing");
    d.wait(600);
    d.grid->onSamplerBtn66Press(d.ms(), d.sampler.get());
    d.key(50, 0.2);
    d.grid->onSamplerBtn66Release(d.sampler.get());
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
    d.wait(600);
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
        d.knob(dial, 90);
        d.run(0.02);
        sequenceReached = sequenceReached && d.voices->sequencer().pattern().dial[kSequencePage][dial] == packUnit(90.0f / 127.0f);
    }
    check(sequenceReached, "every dial reaches its sequence parameter");
    check(d.padLight(kApcPlayModePadNote) == kLedGreen && d.padLight(kApcParametersPadNote) != kLedOff, "the mode pad is green and the parameters pad lit");

    d.wait(600);
    d.pad(kApcParametersPadNote);
    d.wait(100);
    d.pad(kApcParametersPadNote);
    d.wait(50);
    NotePattern defaults;
    resetPattern(defaults);
    check(std::memcmp(d.voices->sequencer().pattern().dial, defaults.dial, sizeof defaults.dial) == 0, "a double tap on the parameters pad restores all sixteen");
    if (d.grid->play().dialsOnPage()) {
        d.wait(600);
        d.pad(kApcParametersPadNote);
        d.wait(600);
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
    d.wait(600);
    d.pad(kApcParametersPadNote);
    d.wait(100);
    d.pad(kApcParametersPadNote);
    d.wait(50);
    d.strikes = 0;
    d.run(16.0);
    check(d.strikes == 0 && !d.grid->play().hasPattern(), "a double tap on the parameters pad empties the pattern");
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

}

int main() {
    samplePoolConfigure(256u << 20);
    theDrumButtonClearsOnADoubleTap();
    aDoubleTapEmptiesAllTwentyFive();
    padsKeysAndDials();
    std::printf("play-grid: %s\n", failures ? "FAIL" : "ALL PASSED");
    return failures ? 1 : 0;
}

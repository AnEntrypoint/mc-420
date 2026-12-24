#include "grid_dispatch.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/live_volume.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/looper_desk.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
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
constexpr int kN = 64;
constexpr double kBlockMicros = kN * 1e6 / 48000.0;
using Sound = std::vector<float>;
using Hand = std::function<float(double)>;

int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    failures += !ok;
}
std::string said(const char* format, double x) {
    char text[200];
    std::snprintf(text, sizeof text, format, x);
    return text;
}
double decibels(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }

struct Controls {
    std::map<std::string, float*> zones;
    std::string looper;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) looper = n; }
    void closeBox() {}
    void add(const char* n, float* z) { zones[looper + "/" + n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

struct Instrument {
    std::unique_ptr<SamplePool> pool = std::make_unique<SamplePool>();
    std::unique_ptr<LoopEngine> engine;
    std::unique_ptr<LooperDesk> desk;
    LiveVolume live{ kN };
    Controls ui;
    ParamStore ps;
    std::unique_ptr<ApcGrid> grid;
    double micros = 20000000.0, sample = 0.0, phase = 0.0, phaseBefore = 0.0;
    int blocks = 0;
    float masterLen = 0.0f;
    float writeIdx[kLooperCount] = {}, flags[kLooperCount] = {}, wrapLen[kLooperCount] = {}, readPos[kLooperCount] = {};
    Hand hand = [](double) { return 0.0f; };
    Sound tap = Sound(kN, 0.0f), heardLive, heardLoops;

    Instrument() {
        for (int host = 0; host < kVolumeEffectHosts; host++) for (int e = 0; e < kVolumeEffects; e++) volumeEffects().set(host, e, 0.0f);
        volumeEffects().switchLive(false);
        LooperCommand left;
        while (looperCommands().pop(left)) {}
        pool->init(128u << 20);
        engine = std::make_unique<LoopEngine>(pool.get());
        engine->buildUserInterface(&ui);
        desk = std::make_unique<LooperDesk>(pool.get(), 48000);
        for (int lp = 0; lp < kLooperCount; lp++) {
            desk->bind(lp, { zone(lp, "rec"), zone(lp, "finishreq"), zone(lp, "finishtarget"), zone(lp, "erase") });
            *zone(lp, "play") = 1.0f;
            *zone(lp, "latencybias") = kN;
        }
        ApcGrid::bindAll(ps);
        grid = std::make_unique<ApcGrid>();
    }
    float* zone(int lp, const char* name) { return ui.zones.at((lp < 10 ? "looper " : "looper") + std::to_string(lp) + "/" + name); }

    void block() {
        for (int lp = 0; lp < kLooperCount; lp++) for (const char* momentary : { "rec", "finishreq", "erase" }) *zone(lp, momentary) = 0.0f;
        desk->beginBlock(*engine, kN);
        const float lenNow = ps.get("cmd/master_len");
        if (lenNow != masterLen) {
            if (masterLen <= 0.0f) phase = writeIdx[0];
            masterLen = lenNow;
        }
        std::vector<double> phases(kN);
        for (int i = 0; i < kN; i++) phases[(size_t)i] = masterLen > 0.0f ? std::fmod(phase + i, (double)masterLen) : 0.0;
        const float beats = std::max(1.0f, ps.get("cmd/recorded_beats"));
        LoopEngine::Inputs in{};
        in.prevFiltIn = tap.data();
        in.masterPhase = phases.data();
        in.clearAll = desk->clearAll();
        in.effSpeed = in.manualSpeed = 1.0f;
        in.masterLen = masterLen;
        in.recordedBeats = beats;
        in.effects = &volumeEffects();
        Sound loops(kN), cue(kN), beside(kN, 0.0f);
        engine->compute(kN, in, loops.data(), nullptr);
        desk->noteMasterPhase(phases[kN - 1]);
        for (int i = 0; i < kN; i++) cue[(size_t)i] = hand(sample + i);
        tap = cue;
        Sound audience = cue;
        const double lap = masterLen > 0.0f ? (double)masterLen : 1e9, now = masterLen > 0.0f ? phases[kN - 1] : sample + kN - 1;
        live.beat({ (double)masterLen, masterLen > 0.0f ? masterLen / beats : 24000.0 }, now, SongBeat::advanceBetween(phaseBefore, now, lap, kN, kN));
        phaseBefore = now;
        live.shapeWhatIsHeard(volumeEffects(), tap.data(), cue.data(), audience.data(), beside.data(), kN);
        heardLive.insert(heardLive.end(), cue.begin(), cue.end());
        heardLoops.insert(heardLoops.end(), loops.begin(), loops.end());
        for (int lp = 0; lp < kLooperCount; lp++) {
            writeIdx[lp] = *zone(lp, "writeidx");
            readPos[lp] = (float)engine->readPosition(lp);
            wrapLen[lp] = *zone(lp, "wraplen");
            flags[lp] = *zone(lp, "stateflagsdiag");
        }
        sample += kN;
        phase += kN;
        micros += kBlockMicros;
        if (++blocks % 8 == 0) grid->pollHolds(ms(), GridTelemetry{ writeIdx, flags, wrapLen, 0.0f, readPos, (int64_t)micros }, ps, nullptr, nullptr);
    }
    unsigned ms() const { return (unsigned)(micros / 1000.0); }
    void wait(double milliseconds) { for (const double until = micros + milliseconds * 1000.0; micros < until;) block(); }
    void send(uint8_t type, int d1, int d2) {
        currentPressMicros() = (int64_t)micros;
        dispatchGridMessage(*grid, MidiMsg{ type, 0, (uint8_t)d1, (uint8_t)d2 }, ms(), ps, nullptr, nullptr, nullptr);
    }
    void down(int note) { send(kNoteOn, note, 127); block(); }
    void up(int note) { send(kNoteOff, note, 0); block(); }
    void tapPad(int note) { down(note); wait(40); up(note); }
    void set(int dial, float v) {
        currentPressMicros() = (int64_t)micros;
        grid->setDial(dial, v, ps, nullptr, nullptr);
    }
    void record(int looper, double milliseconds) {
        tapPad(kApcLooperNote(looper));
        wait(milliseconds - 45.0);
        tapPad(kApcLooperNote(looper));
        for (int b = 0; b < 4000 && grid->looperRecording(looper); b++) block();
        wait(20);
    }
};

float tone(double at) { return 0.4f * (float)std::sin(at * 0.0131) + 0.2f * (float)std::sin(at * 0.0787); }
float steady(double) { return 0.5f; }

double worstStep(const Sound& x, size_t from) {
    double worst = 0.0;
    for (size_t i = std::max<size_t>(1, from); i < x.size(); i++) worst = std::max(worst, (double)std::fabs(x[i] - x[i - 1]));
    return worst;
}

void aLoopUnderAutomation() {
    Instrument m;
    m.hand = tone;
    m.record(0, 2000);
    m.hand = [](double) { return 0.0f; };
    m.wait(1000);
    check(m.masterLen > 0.0f, said("the first take gives the song its length, %.0f samples", m.masterLen));
    size_t from = m.heardLoops.size();
    m.wait(2000);
    const Sound plain(m.heardLoops.begin() + (long)from, m.heardLoops.end());
    m.down(kApcPadAutomation);
    m.down(kApcLooperNote(0));
    m.set(1, 1.0f);
    m.up(kApcLooperNote(0));
    m.up(kApcPadAutomation);
    m.wait(500);
    from = m.heardLoops.size();
    m.wait(2000);
    double loud = 0.0, shaped = 0.0;
    int silent = 0;
    for (const float x : plain) loud += x * x;
    for (size_t i = from; i < m.heardLoops.size(); i++) { shaped += m.heardLoops[i] * m.heardLoops[i]; silent += m.heardLoops[i] == 0.0f; }
    check(shaped < 0.7 * loud && shaped > 0.3 * loud && silent > (int)(m.heardLoops.size() - from) / 4, said("GATE turned with AUTOMATION and the pad held chops the loop: %.2f of its energy stays", shaped / loud));
    check(m.engine->takeState(0) == LoopEngine::TakeState::Settled && m.grid->looperPlaying(0), "and presses nothing else");
}

double firstPassApart(Instrument& m, int looper, size_t armedAt, size_t loopsFrom, double& loudest) {
    const size_t length = (size_t)m.wrapLen[looper];
    loudest = 0.0;
    double best = 1e9;
    for (size_t late = 0; late < 4 * kN; late++) {
        double worst = 0.0;
        for (size_t i = 6000; i + 6000 < length; i++) {
            const float heard = m.heardLive[armedAt + late + i];
            worst = std::max(worst, (double)std::fabs(heard - m.heardLoops[loopsFrom + late + i]));
            loudest = std::max(loudest, (double)std::fabs(heard));
            if (worst >= best) break;
        }
        best = std::min(best, worst);
    }
    return best;
}

void aTakeUnderLiveEffects(bool handMoves) {
    Instrument m;
    m.record(0, 2000);
    m.wait(1500);
    m.hand = tone;
    m.tapPad(kApcPadAutomation);
    m.set(1, 0.7f);
    m.set(0, 0.5f);
    check(m.grid->liveIsAutomated(), "a tap on AUTOMATION puts the effects on the live input");
    m.wait(2000);
    const size_t armedAt = m.heardLive.size();
    m.tapPad(kApcLooperNote(1));
    for (int i = 0; i < 90; i++) {
        if (handMoves) m.set(0, 0.5f + 0.4f * (float)std::sin(i * 0.07));
        m.wait(20);
    }
    m.tapPad(kApcLooperNote(1));
    for (int b = 0; b < 4000 && m.grid->looperRecording(1); b++) m.block();
    m.hand = [](double) { return 0.0f; };
    m.wait(4500);
    const size_t length = (size_t)m.wrapLen[1];
    double loudest = 0.0;
    const double apart = firstPassApart(m, 1, armedAt, armedAt + length, loudest);
    if (handMoves) check(length > 0 && apart < 0.1 * loudest, said("a take under a moving dial comes back with the move, at worst %.0f dB apart (the moves run in steps of 10 ms)", decibels(apart / loudest)));
    else check(length > 0 && apart < 0.001 * loudest, said("a take under live effects comes back as it was heard, not shaped twice: %.0f dB apart", decibels(apart / loudest)));
}

void clearAllWithoutAClick() {
    for (const int extra : { 0, 90, 130, 150, 165, 170, 175, 180, 190, 260, 410, 640 }) {
        Instrument m;
        m.hand = steady;
        m.record(0, 2000);
        m.record(1, 2000);
        m.hand = [](double) { return 0.0f; };
        m.wait(1000);
        m.down(kApcPadAutomation);
        for (int lp = 0; lp < 2; lp++) {
            m.down(kApcLooperNote(lp));
            m.set(lp, 0.9f);
            m.set(7, 0.6f);
            m.up(kApcLooperNote(lp));
        }
        m.up(kApcPadAutomation);
        m.wait(700 + extra);
        const size_t from = m.heardLoops.size();
        m.tapPad(kApcBtnPlay);
        m.wait(300);
        double left = 0.0;
        for (size_t i = m.heardLoops.size() - 4800; i < m.heardLoops.size(); i++) left = std::max(left, (double)std::fabs(m.heardLoops[i]));
        bool rest = true;
        for (int host = 0; host < kVolumeEffectHosts; host++) rest = rest && volumeEffects().inUse(host) == 0;
        check(worstStep(m.heardLoops, from) < 1.0 / 50.0 && left == 0.0 && rest, said("PLAY clears two shaped loops and their effects without a click, steepest %.4f a sample on a level of 1", worstStep(m.heardLoops, from)));
    }
}
}

int main() {
    volumeEffects().audioPlaysThem();
    aLoopUnderAutomation();
    aTakeUnderLiveEffects(false);
    aTakeUnderLiveEffects(true);
    clearAllWithoutAClick();
    std::printf("volume-effects together: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

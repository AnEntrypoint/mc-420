#ifndef ALOOP_TEST_AUTOMATION_DESK_H
#define ALOOP_TEST_AUTOMATION_DESK_H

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
#ifndef ALOOP_DESK_KEEPS_A_BEAT
LinkBridge::BeatNow LinkBridge::beatNow() const { return {}; }
#endif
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
[[maybe_unused]] constexpr int kPump = 0, kGate = 1, kSwell = 6;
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
    LinkBridge* link = nullptr;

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
    void poll() { grid->pollHolds(ms(), GridTelemetry{ writeIdx, flags, wrapLen, 0.0f, readPos, now }, ps, link, nullptr); }
    void wait(int milliseconds) { for (int i = 0; i < milliseconds; i++) step(); }
    void send(uint8_t type, int d1, int d2) {
        currentPressMicros() = now;
        dispatchGridMessage(*grid, MidiMsg{ type, 0, (uint8_t)d1, (uint8_t)d2 }, ms(), ps, link, nullptr, nullptr);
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

[[maybe_unused]] float apart(const std::vector<float>& a, const std::vector<float>& b) {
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
[[maybe_unused]] float span(const std::vector<float>& a) {
    float low = 1.0f, high = 0.0f;
    for (const float v : a) if (v >= 0.0f) { low = std::min(low, v); high = std::max(high, v); }
    return high - low;
}

}

#endif

#ifndef ALOOP_TEST_RANDOM_PLAYER_INSTRUMENT_H
#define ALOOP_TEST_RANDOM_PLAYER_INSTRUMENT_H

#include "session.h"

#include "apc_leds.h"
#include "grid_dispatch.h"
#include "input_delivery.h"
#include "input_edges.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/loop_journal.h"
#include "../../src/dsp/looper_desk.h"
#include "../../src/dsp/lost_grid.h"
#include "../../src/dsp/sequencer_voices.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"

#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>

namespace on_stage {
inline aloop::Sampler* sampler = nullptr;
inline aloop::SurgeSynth* synth = nullptr;
inline std::map<std::string, float> engineCells;
inline int saves = 0;
inline aloop::AudioThread::Telemetry heard;
inline aloop::Lv2Host* effects = nullptr;
inline bool keepsATempo = false;
inline double tempo = 0.0;
}

namespace aloop {
int activeSampleRate() { return 48000; }
PerformanceStore* AudioThread::performances() { return nullptr; }
int AudioThread::blockSizeSamples() const { return 64; }
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const { return on_stage::heard; }
Sampler* AudioThread::sampler() const { return on_stage::sampler; }
SurgeSynth* AudioThread::synth() const { return on_stage::synth; }
Lv2Host* AudioThread::homeFx() const { return on_stage::effects; }
LinkBridge::LinkBridge() {}
LinkBridge::~LinkBridge() {}
void LinkBridge::imposeTempo(double bpm) { if (on_stage::keepsATempo) on_stage::tempo = bpm; }
void LinkBridge::resetTempoAuthority() {}
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const {
    BeatNow now{};
    if (on_stage::keepsATempo) now.bpm = on_stage::tempo;
    return now;
}
LinkSnapshot LinkBridge::audioRead() const { return {}; }
bool PerformanceStore::save(const PerformanceControls&) { on_stage::saves++; return true; }
void PerformanceStore::refreshList() {}
bool PerformanceStore::load(int) { return false; }
bool PerformanceStore::remove(int) { return false; }
bool PerformanceStore::restoreRemoved() { return false; }
void PerformanceStore::adopt(const LooperParamSlots&) {}
void PerformanceStore::acknowledgeFailedLoad() {}
Lv2Host::ControlHandle Lv2Host::resolveControl(const std::string& symbol) const { return { { &on_stage::engineCells[symbol] } }; }
}

using namespace aloop;

constexpr int kFrames = 64;
constexpr double kBlockMicros = kFrames * 1e6 / 48000.0;
constexpr int64_t kPowerOnMicros = 10000000;
constexpr unsigned kPoweredOnBeforeMs = 5000;
constexpr int kPollEveryBlocks = 4;
constexpr int kLightsEveryBlocks = 25;

class Instrument {
public:
    std::unique_ptr<ParamStore> params = std::make_unique<ParamStore>();
    std::unique_ptr<ApcGrid> grid;
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();
    std::unique_ptr<SurgeSynth> synth = std::make_unique<SurgeSynth>();
    std::unique_ptr<SequencerVoices> voices = std::make_unique<SequencerVoices>();
    std::unique_ptr<LoopEngine> engine;
    std::unique_ptr<LooperDesk> desk;
    AudioThread audio;
    ApcLeds leds;
    InputEdges edges;
    std::array<int, kHands> source{};
    std::array<int, 128> light{};
    std::array<float, kFrames> out{};
    long block = 0;
    float speed = 1.0f;
    float masterLength = 0.0f;
    bool gridSleeps = false;
    LinkBridge* link = nullptr;

    Instrument() {
        samplePoolConfigure(256u << 20);
        for (int& hand : source) hand = edges.open();
        on_stage::sampler = sampler.get();
        on_stage::synth = synth.get();
        bindControls(*params, shippedControls(), {}, m_slotOfKey.data());
        ApcGrid::bindAll(*params);
        bindInputLevels(*params);
        volumeEffects().audioPlaysThem();
        for (int v = 0; v < kLoopValues; v++) loopStrip().audioPlays((LoopValue)v);
        grid = std::make_unique<ApcGrid>();
        engine = std::make_unique<LoopEngine>(&samplePool());
        engine->buildUserInterface(this);
        desk = std::make_unique<LooperDesk>(&samplePool(), 48000);
        leds.refresh(ms() - kPoweredOnBeforeMs, *grid, false, [](int, uint8_t) { return true; });
        for (int lp = 0; lp < kLooperCount; lp++) {
            for (size_t k = 0; k < kOnce.size(); k++) m_once[(size_t)lp][k] = zone(lp, kOnce[k]);
            for (size_t k = 0; k < kFollowed.size(); k++) m_followed[(size_t)lp][k] = { zone(lp, kFollowed[k]), params->getSlot("looper" + std::to_string(lp) + "/" + kFollowed[k]) };
            m_told[(size_t)lp] = { zone(lp, "rec"), zone(lp, "writeidx"), zone(lp, "stateflagsdiag"), zone(lp, "wraplen") };
        }
        for (int lp = 0; lp < kLooperCount; lp++) desk->bind(lp, { zone(lp, "rec"), zone(lp, "finishreq"), zone(lp, "finishtarget"), zone(lp, "erase") });
    }

    void openVerticalBox(const char* name) { if (std::strncmp(name, "looper", 6) == 0) m_box = std::atoi(name + 6); }
    void closeBox() {}
    void put(const char* name, float* z) { m_zones[name][(size_t)m_box] = z; }
    void addButton(const char* name, float* z) { put(name, z); }
    void addCheckButton(const char* name, float* z) { put(name, z); }
    void addHorizontalSlider(const char* name, float* z, float, float, float, float) { put(name, z); }
    void addHorizontalBargraph(const char* name, float* z, float, float) { put(name, z); }

    float* zone(int looper, const char* name) const { return m_zones.at(name)[(size_t)looper]; }
    int64_t micros() const { return kPowerOnMicros + (int64_t)((double)block * kBlockMicros); }
    unsigned ms() const { return (unsigned)(micros() / 1000); }
    double place(int looper) const { return engine->readPosition(looper); }
    double length(int looper) const {
        engine->describeTake(looper, 0.0, m_described);
        return m_described.wlen;
    }

    void touch(const MidiMsg& m) {
        currentPressMicros() = micros();
        const int hand = handOf(m);
        const auto dispatch = [this](const MidiMsg& meant) { dispatchGridMessage(*grid, meant, ms(), *params, link, &audio, m_slotOfKey.data()); };
        if (lettingGo(m)) {
            if (edges.holdsAnything(source[(size_t)hand])) grid->abandonGestures(ms());
            if (m.type == kUnplugs) {
                edges.close(source[(size_t)hand], dispatch);
                source[(size_t)hand] = edges.open();
            } else edges.letGo(source[(size_t)hand], dispatch);
            return;
        }
        grid->fadersAreOf(source[(size_t)hand]);
        deliverInput(edges, *grid, source[(size_t)hand], heardAs(m), InputEdges::kKeyLane, ms(), dispatch);
    }

    void playBlock() {
        if (block % kPollEveryBlocks == 0 && !gridSleeps)
            grid->pollHolds(ms(), GridTelemetry{ m_written.data(), m_flags.data(), m_lengths.data(), 0.0f, m_places.data(), micros() }, *params, link, &audio);
        grid->followPattern(&voices->sequencer(), *params, sampler.get(), on_stage::effects);
        for (int lp = 0; lp < kLooperCount; lp++) {
            for (float* const once : m_once[(size_t)lp]) *once = 0.0f;
            for (const auto& [followed, slot] : m_followed[(size_t)lp]) *followed = params->getBySlot(slot);
        }
        desk->beginBlock(*engine, kFrames);
        speed = params->get("cmd/doublespeed") > 0.5f ? 2.0f : params->get("cmd/halfspeed") > 0.5f ? 0.5f : 1.0f;
        for (int lp = 0; lp < kLooperCount; lp++) {
            const bool records = *m_told[(size_t)lp].records > 0.5f;
            if (records && !m_recorded[(size_t)lp]) m_armedAt[(size_t)lp] = block * kFrames;
            m_recorded[(size_t)lp] = records;
        }
        const float before = masterLength;
        masterLength = params->get("cmd/master_len");
        if (masterLength <= 0.0f) {
            if (before > 0.0f) m_lostGrid.keep(before, m_phase, block * kFrames);
            m_phase = 0.0;
        } else if (before <= 0.0f) {
            const long pressed = m_armedAt[(size_t)std::clamp((int)params->get("cmd/master_looper"), 0, kLooperCount - 1)];
            m_phase = std::fmod((double)(block * kFrames - pressed), (double)masterLength);
            m_lostGrid.resume(masterLength, pressed, block * kFrames, 1.0, m_phase);
        }
        std::array<double, kFrames> phase{};
        std::array<float, kFrames> in{};
        std::array<int, kFrames> microphone{};
        for (int i = 0; i < kFrames; i++) {
            in[(size_t)i] = playedAt(block * kFrames + i);
            microphone[(size_t)i] = (int)(in[(size_t)i] * 32767.0f);
            phase[(size_t)i] = m_phase;
            if (masterLength > 0.0f && (m_phase += 1.0) >= masterLength) m_phase -= masterLength;
        }
        const float beats = params->get("cmd/recorded_beats");
        BeatSource beat;
        beat.haveLoop = masterLength > 0.0f && beats > 0.0f;
        beat.loopJustCreated = beat.haveLoop && before <= 0.0f;
        beat.loopBeats = beat.haveLoop ? beats : 0.0;
        beat.loopPhaseBeats = beat.haveLoop ? phase[0] * beats / masterLength : 0.0;
        beat.loopBeatsPerSample = beat.haveLoop ? beats / masterLength : 0.0;
        beat.linkBeatsPerSample = beat.freeBeatsPerSample = 1.0 / 24000.0;
        voices->run(beat, kFrames, *sampler, synth.get());
        desk->adoptRestores(*engine, phase[0]);
        LoopEngine::Inputs inputs{ in.data(), phase.data(), desk->clearAll(), speed, speed, masterLength, 0.0f, beats, 0.0f };
        inputs.effects = &volumeEffects();
        inputs.masterLooper = (int)params->get("cmd/master_looper");
        out.fill(0.0f);
        engine->compute(kFrames, inputs, out.data(), nullptr);
        desk->noteMasterPhase(phase[kFrames - 1]);
        sampler->captureBlock(microphone.data(), kFrames);
        sampler->renderInto(out.data(), kFrames, voices->notes(), voices->noteCount());
        for (int lp = 0; lp < kLooperCount; lp++) {
            on_stage::heard.looperWriteIdx[lp] = *m_told[(size_t)lp].written;
            on_stage::heard.looperStateFlags[lp] = *m_told[(size_t)lp].flags;
            on_stage::heard.looperWrapLen[lp] = *m_told[(size_t)lp].length;
            m_written[(size_t)lp] = *m_told[(size_t)lp].written;
            m_flags[(size_t)lp] = *m_told[(size_t)lp].flags;
            m_lengths[(size_t)lp] = *m_told[(size_t)lp].length;
            m_places[(size_t)lp] = (float)place(lp);
        }
        if (block % kLightsEveryBlocks == 0) leds.refresh(ms(), *grid, grid->liveEngaged(), [this](int note, uint8_t velocity) { light[(size_t)note] = velocity; return true; });
        block++;
    }

private:
    static std::unordered_map<uint32_t, std::string> shippedControls() {
        std::ifstream file("config/controls.conf");
        std::unordered_map<uint32_t, std::string> nameOfKey;
        for (std::string control, name; file >> control >> name;) {
            const bool isNote = control.rfind("note", 0) == 0;
            nameOfKey[controlMapKey(isNote, std::atoi(control.c_str() + (isNote ? 4 : 2)))] = name;
        }
        return nameOfKey;
    }
    static float playedAt(long t) {
        const uint32_t mixed = (uint32_t)((uint64_t)t * 2654435761ull >> 7) ^ (uint32_t)t * 40503u;
        return 0.3f * (float)std::sin((double)t * 0.0131) + 0.1f * ((float)(mixed & 0xffff) / 65536.0f - 0.5f);
    }

    static constexpr std::array<const char*, 4> kOnce{ "rec", "finishreq", "finishtarget", "erase" };
    static constexpr std::array<const char*, 3> kFollowed{ "play", "vol", "latencybias" };
    struct Told { float *records, *written, *flags, *length; };
    std::array<std::array<float*, 4>, kLooperCount> m_once{};
    std::array<std::array<std::pair<float*, int>, 3>, kLooperCount> m_followed{};
    std::array<Told, kLooperCount> m_told{};
    std::array<int16_t, kMidiKeyCount> m_slotOfKey{};
    mutable LoopEngine::StoredTake m_described;
    int m_box = 0;
    std::map<std::string, std::array<float*, kLooperCount>> m_zones;
    std::array<float, kLooperCount> m_written{}, m_flags{}, m_lengths{}, m_places{};
    std::array<long, kLooperCount> m_armedAt{};
    std::array<bool, kLooperCount> m_recorded{};
    double m_phase = 0.0;
    LostGrid m_lostGrid;
};

#endif

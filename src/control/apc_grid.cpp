#include "apc_grid.h"
#include "../dsp/build_station.h"
#include "../dsp/cloud_station.h"
#include "../dsp/mix_controls.h"
#include "../dsp/surge_synth.h"
#include "../dsp/sampler/sampler.h"
#include "../dsp/audio_thread.h"
#include "../host/lv2_host.h"
#include "../link/link_bridge.h"
#include "../link/peer_grid.h"
#include "keyboard_map.h"
#include "looper_commands.h"
#include "../dsp/arm_lead.h"
#include "../dsp/loop_journal.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <array>
#include <algorithm>
#include <utility>

namespace aloop {

static_assert(kMaxLoopSamples == LoopEngine::kLongestLoop, "the grid asks for no loop the engine cannot hold with its seam");

enum class LooperField : uint8_t { Rec, Play, Erase, FinishReq, FinishTarget, LatencyBias, SidechainSrc, HasContent };
constexpr int kLooperFieldCount = 8;
constexpr const char* kDrumsLevel = "drums/level";
constexpr const char* kFeedbackName = "fx/feedback";
constexpr const char* kFromTheTop = "cmd/from_top";
constexpr const char* kHeldNames[kEffectKeys] = { "throw/reverb", "throw/delay", "punch/freeze", "punch/lowcut", "punch/sweep", nullptr, "punch/tapestop", "punch/cut" };
constexpr const char* kHeldDials[] = { "drums/filter", "drums/delay", "drums/reverb", "drums/pitch", "drums/decay", "drums/drive", "live/drive", "speed/glide", "speed/stop" };
static bool isHeldControl(const char* name) {
    for (const char* held : kHeldNames) if (held && !strcmp(held, name)) return true;
    for (const char* held : kHeldDials) if (!strcmp(held, name)) return true;
    return false;
}
static bool isDubDial(const char* name) { return !strcmp(name, "fx/delay") || !strcmp(name, "fx/reverb") || !strcmp(name, "fx/time"); }
static float mixBase(const char* name) {
    for (const MixControl& c : kMixControls) if (!strcmp(c.name, name)) return mixControlBase(c);
    return 0.0f;
}
constexpr const char* kLooperFieldNames[kLooperFieldCount] = {
    "rec", "play", "erase", "finishreq", "finishtarget", "latencybias", "sidechainsrc", "hascontent",
};

enum class GridParam : uint8_t {
    PitchBend, PitchBendEngaged, KeysMultimode, MicrorepeatDiv, MonitorFold, Formant, LpSlope,
    ShuffleMode, GateMode, FxBank, ClearAll, MasterLen, MasterLooper, RecordedBpm, RecordedBeats,
    Sustain, SustainLatch, QuantAllBeats, Input1Recordable, Input2Recordable, KeyHarmony, BarsToTheDrop,
};
constexpr int kGridParamCount = (int)GridParam::BarsToTheDrop + 1;
constexpr const char* kGridParamNames[kGridParamCount] = {
    "fx/pitchbend", "fx/pitchbend_engaged", "fx/keys/multimode", "fx/microrepeat_div", "fx/monitorfold", "fx/formant", "fx/lpslope",
    "fx/shuffle/mode", "fx/gate/mode", "cmd/fx_bank", "cmd/clearall", "cmd/master_len", "cmd/master_looper", "cmd/recorded_bpm", "cmd/recorded_beats",
    "cmd/sustain", "cmd/sustain_latch", kQuantAllBeatsParam, "cmd/input1_recordable", "cmd/input2_recordable",
    kKeyHarmonyParam, kBarsToTheDropParam,
};

static GridParam inputRecordableParam(int input) {
    return input == 0 ? GridParam::Input1Recordable : GridParam::Input2Recordable;
}

class GridParamSlots {
public:
    GridParamSlots& of(ParamStore& ps) {
        if (store_ != &ps) {
            store_ = &ps;
            forgetAll();
        }
        return *this;
    }

    int looper(int looper, LooperField field) {
        int& s = looper_[looper][(int)field];
        if (s < 0) {
            char name[32];
            snprintf(name, sizeof name, "looper%d/%s", looper, kLooperFieldNames[(int)field]);
            s = store_->getSlot(name);
        }
        return s;
    }

    int named(GridParam p) {
        int& s = named_[(int)p];
        if (s < 0) s = store_->getSlot(kGridParamNames[(int)p]);
        return s;
    }

    int xposeNote(int voice) { return xpose(xposeNote_[voice], voice, "note"); }
    int xposeGate(int voice) { return xpose(xposeGate_[voice], voice, "gate"); }

    int zone(const char* name) {
        for (int i = 0; i < zoneCount_; i++) {
            if (zoneName_[i] != name) continue;
            if (zoneSlot_[i] < 0) zoneSlot_[i] = store_->getSlot(name);
            return zoneSlot_[i];
        }
        const int s = store_->getSlot(name);
        if (zoneCount_ < kZoneCapacity) {
            zoneName_[zoneCount_] = name;
            zoneSlot_[zoneCount_++] = s;
        }
        return s;
    }

private:
    static constexpr int kZoneCapacity = 48;

    int xpose(int& s, int voice, const char* field) {
        if (s < 0) {
            char name[24];
            snprintf(name, sizeof name, "fx/xpose%d/%s", voice, field);
            s = store_->getSlot(name);
        }
        return s;
    }

    void forgetAll() {
        for (auto& row : looper_) for (int& s : row) s = -1;
        for (int& s : named_) s = -1;
        for (int& s : xposeNote_) s = -1;
        for (int& s : xposeGate_) s = -1;
        zoneCount_ = 0;
    }

    ParamStore* store_ = nullptr;
    int looper_[kLooperCount][kLooperFieldCount];
    int named_[kGridParamCount];
    int xposeNote_[kTransposeVoices];
    int xposeGate_[kTransposeVoices];
    const char* zoneName_[kZoneCapacity];
    int zoneSlot_[kZoneCapacity];
    int zoneCount_ = 0;
};

static GridParamSlots& slotsOf(ParamStore& ps) {
    static GridParamSlots slots;
    return slots.of(ps);
}

static void setLooper(ParamStore& ps, int looper, LooperField field, float v) {
    ps.publishBySlot(slotsOf(ps).looper(looper, field), v);
}

static void setParam(ParamStore& ps, GridParam p, float v) {
    ps.publishBySlot(slotsOf(ps).named(p), v);
}

static float getParam(ParamStore& ps, GridParam p) {
    return ps.getBySlot(slotsOf(ps).named(p), 0.0f);
}

class Lv2KnobHandles {
public:
    const Lv2Host::ControlHandle& of(Lv2Host& host, const char* symbol) {
        if (host_ != &host) {
            host_ = &host;
            count_ = 0;
        }
        for (int i = 0; i < count_; i++) if (symbol_[i] == symbol) return handle_[i];
        if (count_ == kCapacity) {
            overflow_ = host.resolveControl(symbol);
            return overflow_;
        }
        symbol_[count_] = symbol;
        handle_[count_] = host.resolveControl(symbol);
        return handle_[count_++];
    }

private:
    static constexpr int kCapacity = 16;
    const Lv2Host* host_ = nullptr;
    const char* symbol_[kCapacity] = {};
    Lv2Host::ControlHandle handle_[kCapacity];
    Lv2Host::ControlHandle overflow_;
    int count_ = 0;
};

static Lv2KnobHandles& lv2KnobHandles() {
    static Lv2KnobHandles handles;
    return handles;
}

void ApcGrid::bindAll(ParamStore& ps) {
    char name[32];
    for (int looper = 0; looper < kLooperCount; looper++) {
        for (const char* field : kLooperFieldNames) {
            snprintf(name, sizeof name, "looper%d/%s", looper, field);
            ps.bind(name, 0.0f);
        }
        snprintf(name, sizeof name, "looper%d/vol", looper);
        ps.bind(name, 1.0f);
    }
    for (const MixControl& c : kMixControls) {
        if (isHeldControl(c.name)) ps.bindHeld(c.name, mixControlBase(c));
        else if (!isDubDial(c.name)) ps.bind(c.name, mixControlBase(c));
    }
    ps.bindHeld("fx/pitchbend");
    ps.bindHeld("fx/pitchbend_engaged");
    ps.bind("fx/keys/multimode", 0.0f);
    char xposeName[24];
    for (int v = 0; v < kTransposeVoices; v++) {
        snprintf(xposeName, sizeof xposeName, "fx/xpose%d/note", v);
        ps.bindHeld(xposeName);
        snprintf(xposeName, sizeof xposeName, "fx/xpose%d/gate", v);
        ps.bindHeld(xposeName);
    }
    ps.bindHeld("fx/microrepeat_div");
    ps.bindHeld("fx/monitorfold");
    ps.bind("fx/formant");
    ps.bind("fx/shuffle/mode", 0.0f);
    ps.bind("fx/gate/mode", 0.0f);
    ps.bind("cmd/master_len", 0.0f);
    ps.bind("cmd/master_looper", 0.0f);
    ps.bind("cmd/recorded_bpm", 0.0f);
    ps.bind("cmd/recorded_beats", 0.0f);
    ps.bind("cmd/clearall", 0.0f);
    ps.bindHeld(kFromTheTop);
    ps.bindHeld("cmd/halfspeed");
    ps.bindHeld("cmd/doublespeed");
    ps.bindHeld("cmd/sustain", loadSustainLatch() ? 1.0f : 0.0f);
    ps.bind("cmd/sustain_latch", loadSustainLatch() ? 1.0f : 0.0f);
    fprintf(stderr, "[sustain] latch %s at boot\n", loadSustainLatch() ? "on" : "off");
    ps.bind("cmd/input1_recordable", inputRecordableAtBoot(0) ? 1.0f : 0.0f);
    ps.bind("cmd/input2_recordable", inputRecordableAtBoot(1) ? 1.0f : 0.0f);
    ps.bind("cmd/fx_bank", 0.0f);
    ps.bindHeld(kKeyHarmonyParam);
    ps.bindHeld(kBarsToTheDropParam);
    ps.bind(kQuantAllBeatsParam, loadQuantAllBeats() ? 1.0f : 0.0f);
    fprintf(stderr, "[quant] %s at boot\n", loadQuantAllBeats() ? "accept-all-beats" : "exponent-list");
    fprintf(stderr, "[input] input1 %s, input2 %s at boot\n", inputRecordableAtBoot(0) ? "processed-looped" : "passthrough-only", inputRecordableAtBoot(1) ? "processed-looped" : "passthrough-only");
    if (inputsForcedRecordable(ko2DeviceMatchConfig(), audioDeviceConfig())) fprintf(stderr, "[input] KO2 is the audio interface: both inputs forced processed-looped\n");

    ps.bind("fx/reverb",  0.0f);
    ps.bind("fx/delay",   0.0f);
    ps.bind("fx/time",    0.5f);
    ps.bind("fx/hp",      0.0f);
    ps.bind("fx/lpres",   0.0f);
    ps.bind("fx/lp",      1.0f);
    ps.bind("fx/lpslope", 0.0f);
    ps.bind("fx/pitch",   0.0f);

    ps.bind("fx/dubgate/amt",     0.0f);
    ps.bind("fx/dubgate/pattern", 0.0f);
    ps.bind("fx/dublfo/rate",     0.3f);
    ps.bind("fx/dublfo/depth",    0.0f);
    ps.bind("fx/dublfo/shape",    0.0f);
    ps.bind("fx/dublfo/target",   0.0f);
    ps.bind("fx/dublfo/phase",    0.0f);
}

struct TempoSolveResult {
    double bpm;
    double beats;
};
static constexpr double kExponentQuantBeats[] = { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0 };

static double nearestExponentQuantBeats(double takeBeats, double minBeats = kExponentQuantBeats[0]) {
    double best = 0.0;
    for (double q : kExponentQuantBeats) {
        if (q < minBeats) continue;
        if (best == 0.0 || std::fabs(takeBeats - q) < std::fabs(takeBeats - best)) best = q;
    }
    return best;
}

static double beatsThatFitALoop(double beats, double samplesPerBeat, double step, bool listOnly) {
    const double most = ((double)kMaxLoopSamples + 0.5) / samplesPerBeat;
    if (beats <= most) return beats;
    if (!listOnly) return std::max(step, std::floor(most / step) * step);
    while (beats > most && beats > kExponentQuantBeats[0]) beats *= 0.5;
    return beats;
}

static TempoSolveResult deriveTempoQuant(double seconds, bool powersOfTwoOnly, double anchorBpm = 120.0) {
    const double anchor = (anchorBpm > 1.0) ? anchorBpm : 120.0;
    if (seconds <= 0.0) return {120.0, 16.0};
    TempoSolveResult best = {120.0, 16.0};
    double bestScore = 1e18;
    bool bestInWindow = false;
    const double maxBeats = powersOfTwoOnly ? 64.0 : 128.0;
    for (double beats = 1.0; beats <= maxBeats; beats = powersOfTwoOnly ? beats * 2.0 : beats + 1.0) {
        double bpm = 60.0 * beats / seconds;
        bool inWindow = (bpm >= anchor * 0.5 && bpm <= anchor * 2.0);
        double score = std::fabs(std::log2(bpm / anchor));
        bool better = (inWindow && !bestInWindow)
                   || (inWindow == bestInWindow && score < bestScore);
        if (better) {
            best = {bpm, beats};
            bestScore = score;
            bestInWindow = inWindow;
        }
    }
    return best;
}
static double ladderAnchorBeats(double phraseBeats, double takeLenBeats) {
    const double eps = 0.01;
    double anchor = phraseBeats;
    while (anchor * 0.5 >= 1.0 && anchor > takeLenBeats + eps) anchor *= 0.5;
    if (anchor > takeLenBeats + eps) anchor = 1.0;
    return anchor;
}

static constexpr double kLinkFastestBpm = 999.0;
static constexpr double kShortestFirstLoopSeconds = 60.0 / kLinkFastestBpm;
static constexpr long kSlowestTakeRateDivisor = 4;
static constexpr unsigned kFinishOverdueGraceMs = 500;
static constexpr unsigned kFinishGiveUpMs = 5000;

static constexpr double kNearCutBeats = 1.0;
static constexpr double kWholeBeatSnapBeats = 0.4;

ApcGrid::LadderLength ApcGrid::lengthOfALaterTake(double takeBeats, double phraseBeats, bool everyBeat) {
    LadderLength l;
    l.anchor = ladderAnchorBeats(phraseBeats, takeBeats);
    const double steps = std::floor(takeBeats / l.anchor + 0.0001);
    l.past = steps * l.anchor;
    l.future = l.past + l.anchor;
    l.overshoot = takeBeats - l.past;
    l.beats = std::fabs(takeBeats - 1.0) <= kWholeBeatSnapBeats ? 1.0
        : steps >= 1.0 && l.overshoot <= kNearCutBeats + 0.0001 ? l.past : l.future;
    if (takeBeats < 2.0 * phraseBeats && l.beats > phraseBeats) l.beats = phraseBeats;
    if (!everyBeat) l.beats = nearestExponentQuantBeats(takeBeats);
    return l;
}

static TempoSolveResult lengthOfTheFirstTake(double seconds, double sessionBpm, bool setsTempo, double tappedBpm, bool everyBeat) {
    if (setsTempo) {
        const bool tapStillHolds = tappedBpm > 0.0 && std::fabs(sessionBpm - tappedBpm) < 0.5;
        return deriveTempoQuant(seconds, !everyBeat, tapStillHolds ? tappedBpm : 120.0);
    }
    const double sessionBeats = seconds * sessionBpm / 60.0;
    const double beats = everyBeat ? std::max(1.0, std::floor(sessionBeats + 0.5)) : nearestExponentQuantBeats(sessionBeats, 1.0);
    return { sessionBpm, beatsThatFitALoop(beats, 60.0 / sessionBpm * activeSampleRate(), 1.0, !everyBeat) };
}

long resampleLatencySamples(AudioThread* audio) {
    long block = kBlockSize;
    if (audio) {
        const long configured = audio->blockSizeSamples();
        if (configured > 0) block = configured;
    }
    return 2 * block;
}

int readRuntimeLatencyTrim() {
    FILE* f = fopen(runStateFile("latency_trim").c_str(), "rb");
    if (!f) return 0;
    int v = 0;
    if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return v;
}

static long latencyBiasOf(float latencyBiasSamples) {
    const long bias = (long)(latencyBiasSamples + 0.5f);
    return bias > 0 ? bias : kBlockSize;
}

long measuredLatencyBias(AudioThread* audio) {
    return latencyBiasOf(audio ? audio->snapshotTelemetryWithoutBeatMark().latencyBiasSamples : 0.0f);
}

void ApcGrid::updateLocalTransport(LinkBridge* link) {
    if (!link || m_localTransportRunning) return;
    m_localTransportRunning = true;
    link->setLocalTransportPlaying(true);
}

int ApcGrid::monitorFoldSlot(ParamStore& ps) {
    if (m_monitorFoldSlot < 0) m_monitorFoldSlot = ps.getSlot("fx/monitorfold");
    return m_monitorFoldSlot;
}

void ApcGrid::armResampleFoldWindow(int looper, AudioThread* audio) {
    m_looperFoldFraction[looper] = 0.0f;
    m_looperChainLatency[looper] = 0.0;
    if (!audio) return;
    const AudioThread::Telemetry t = audio->snapshotTelemetryWithoutBeatMark();
    m_looperFoldSumStart[looper] = t.resampleFoldSum;
    m_looperFoldSamplesStart[looper] = t.resampleFoldSamples;
    m_looperChainSumStart[looper] = t.resampleChainSum;
    m_looperChainSamplesStart[looper] = t.resampleChainSamples;
}

float ApcGrid::takeResampleFoldFraction(int looper, AudioThread* audio) const {
    const bool shift = m_looperShiftHeldDuringTake[looper];
    if (!audio || m_looperFoldSamplesStart[looper] == 0) return shift ? 1.0f : 0.0f;
    const AudioThread::Telemetry t = audio->snapshotTelemetryWithoutBeatMark();
    const long long samples = (long long)t.resampleFoldSamples
                            - (long long)m_looperFoldSamplesStart[looper];
    if (samples <= 0) return shift ? 1.0f : 0.0f;
    double f = (t.resampleFoldSum - m_looperFoldSumStart[looper]) / (double)samples;
    if (f < 0.0) f = 0.0;
    if (f > 1.0) f = 1.0;
    return (float)f;
}

double ApcGrid::takeResampleChainLatency(int looper, AudioThread* audio) const {
    if (!audio || m_looperChainSamplesStart[looper] == 0) return 0.0;
    const AudioThread::Telemetry t = audio->snapshotTelemetryWithoutBeatMark();
    const long long samples = (long long)t.resampleChainSamples
                            - (long long)m_looperChainSamplesStart[looper];
    if (samples <= 0) return 0.0;
    double l = (t.resampleChainSum - m_looperChainSumStart[looper]) / (double)samples;
    if (l < 0.0) l = 0.0;
    return l;
}

long ApcGrid::takeLatencyBias(int looper, AudioThread* audio) const {
    return takeLatencyBias(looper, measuredLatencyBias(audio), audio);
}

long ApcGrid::takeLatencyBias(int looper, long dryBias, AudioThread* audio) const {
    const double dry = (double)dryBias;
    const double fold = (double)resampleLatencySamples(audio) + m_looperChainLatency[looper];
    const double f = (double)m_looperFoldFraction[looper];
    return (long)(dry * (1.0 - f) + fold * f + 0.5);
}

void ApcGrid::expectFinish(int looper, long targetSamples, long writtenSamples, unsigned now_ms) {
    const long remaining = std::max(0L, targetSamples - writtenSamples);
    m_finishedTake = looper;
    noteUndoable(UndoKind::TakeFinished);
    m_looperFinishTargetPending[looper] = (float)targetSamples;
    m_looperFinishPendingSinceMs[looper] = now_ms;
    m_looperFinishOverduePolls[looper] = 0;
    m_looperFinishOverdueMs[looper] = kFinishOverdueGraceMs + (unsigned)(kSlowestTakeRateDivisor * remaining * 1000 / activeSampleRate());
}

void ApcGrid::abandonTake(int looper, unsigned, ParamStore& ps, AudioThread*, float keptLength) {
    pushLooperCommand(LooperCommand::Kind::Erase, looper, keptLength);
    loopStartsClean(looper, ps);
    setLooper(ps, looper, LooperField::Play, 0.0f);
    m_looperRecording[looper] = false;
    m_looperHasContent[looper] = false;
    m_looperPlaying[looper] = false;
    m_looperWrapLenStaleAfterWipe[looper] = true;
    m_looperFinishTargetPending[looper] = 0.0f;
    m_looperPauseOthersOnFinish[looper] = false;
}

void ApcGrid::rememberBiasOfTheTake(int looper, ParamStore& ps, AudioThread* audio) {
    m_looperFoldFraction[looper] = takeResampleFoldFraction(looper, audio);
    m_looperChainLatency[looper] = takeResampleChainLatency(looper, audio);
    const long latencyBias = takeLatencyBias(looper, audio);
    if (m_looperFoldFraction[looper] > 0.01f) {
        fprintf(stderr, "[diag-latency] looper=%d resampleFold=%.3f dryBias=%ld foldBias=%ld chain=%.1f bias=%ld\n",
                looper, (double)m_looperFoldFraction[looper],
                measuredLatencyBias(audio), resampleLatencySamples(audio),
                m_looperChainLatency[looper], latencyBias);
    }
    setLooper(ps, looper, LooperField::LatencyBias, (float)latencyBias);
}

long ApcGrid::samplesOfTheTake(int looper, unsigned now_ms, AudioThread* audio) const {
    if (!audio) return (long)(now_ms - m_recordStartMs[looper]) * activeSampleRate() / 1000;
    const AudioThread::Telemetry t = audio->snapshotTelemetryWithoutBeatMark();
    return (long)t.looperWriteIdx[looper] + samplesFromMarkToPress(t.writeIdxMicros, currentPressMicros(), (double)activeSampleRate());
}

ApcGrid::TakeLength ApcGrid::lengthAsFirstTake(int looper, long samples, LinkBridge* link) const {
    const double rate = (double)activeSampleRate();
    const LinkBridge::BeatNow linkNow = link ? link->beatNow() : LinkBridge::BeatNow{};
    TakeLength take;
    take.setsTempo = isEmptyBeside(looper) && !m_partnerKeepsTempo;
    if (link && linkNow.bpm > 1.0) take.sessionBpm = linkNow.bpm;
    const TempoSolveResult solved = lengthOfTheFirstTake((double)samples / rate, take.sessionBpm, take.setsTempo, m_tappedBpm, m_quantAllBeats);
    take.bpm = solved.bpm;
    take.beats = solved.beats;
    take.samples = take.setsTempo ? (double)samples : std::min((double)kMaxLoopSamples, (double)(long)(solved.beats * 60.0 / take.sessionBpm * rate + 0.5));
    return take;
}

ApcGrid::TakeLength ApcGrid::lengthAsLaterTake(long samples, double masterLen, ParamStore& ps, LinkBridge* link) const {
    TakeLength take;
    take.bpm = (double)getParam(ps, GridParam::RecordedBpm);
    const double curBpm = link && link->audioRead().synced ? link->audioRead().bpm : 0.0;
    if (take.bpm > 1.0 && curBpm > 1.0) take.tempoScale = take.bpm / curBpm;
    const double phraseBeats = std::max(1.0, (double)getParam(ps, GridParam::RecordedBeats));
    take.oneBeatSamples = std::max(1.0, masterLen / phraseBeats);
    take.takeBeats = (double)samples / take.tempoScale / take.oneBeatSamples;
    take.ladder = lengthOfALaterTake(take.takeBeats, phraseBeats, m_quantAllBeats);
    const double beatLen = take.oneBeatSamples * take.tempoScale;
    take.beats = beatsThatFitALoop(take.ladder.beats, beatLen, take.ladder.anchor, !m_quantAllBeats);
    take.samples = std::clamp(take.beats * beatLen, 64.0, (double)kMaxLoopSamples);
    return take;
}

void ApcGrid::throwTake(int looper, unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    m_thrownTake = {};
    double length = m_looperFinishTargetPending[looper];
    ErasedLoop kept;
    kept.looper = looper;
    kept.playing = true;
    kept.emptiedTheSet = isEmptyBeside(looper);
    kept.masterLen = getParam(ps, GridParam::MasterLen);
    kept.bpm = getParam(ps, GridParam::RecordedBpm);
    kept.beats = getParam(ps, GridParam::RecordedBeats);
    kept.masterLooper = getParam(ps, GridParam::MasterLooper);
    if (length <= 0.0) {
        const long samples = std::min(samplesOfTheTake(looper, now_ms, audio), (long)kMaxLoopSamples);
        const bool first = kept.masterLen <= 0.0f;
        if (samples <= 0 || (first && (double)samples < kShortestFirstLoopSeconds * activeSampleRate())) {
            abandonTake(looper, now_ms, ps, audio);
            return;
        }
        const TakeLength take = first ? lengthAsFirstTake(looper, samples, link) : lengthAsLaterTake(samples, (double)kept.masterLen, ps, link);
        length = take.samples;
        if (first) {
            kept.masterLen = (float)take.samples;
            kept.bpm = (float)take.bpm;
            kept.beats = (float)take.beats;
            kept.masterLooper = (float)looper;
        }
        rememberBiasOfTheTake(looper, ps, audio);
    }
    m_automation.takeEnds(looper, length, beatsOf(length, (double)kept.masterLen, (double)kept.beats));
    takeOwnMoves(kept, looper);
    abandonTake(looper, now_ms, ps, audio, (float)length);
    m_thrownTake = kept;
}

void ApcGrid::closeTakeAtTheLongestLoop(int looper, unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    constexpr int kFinishing = 2, kRecordingNow = 8;
    if (!audio || !m_looperRecording[looper] || m_looperFinishTargetPending[looper] > 0.0f) return;
    if (((int)telemetry.looperStateFlags[looper] & (kFinishing | kRecordingNow)) != kRecordingNow) return;
    if (telemetry.looperWriteIdx[looper] < (float)kMaxLoopSamples) return;
    fprintf(stderr, "[diag-quant] looper=%d reached the longest loop: the take closes itself and plays\n", looper);
    const int64_t pressBefore = std::exchange(currentPressMicros(), 0);
    applyRecPlayCycle(looper, now_ms, ps, link, audio);
    currentPressMicros() = pressBefore;
}

void ApcGrid::applyRecPlayCycle(int looper, unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (m_looperRecording[looper]) {
        if (m_looperFinishTargetPending[looper] > 0.0f) return;
        m_looperHasContent[looper] = true;
        m_looperWrapLenStaleAfterWipe[looper] = false;
        m_looperPlaying[looper] = true;
        setLooper(ps, looper, LooperField::Play, 1.0f);
        rememberBiasOfTheTake(looper, ps, audio);
        m_masterLenSamples = (long)getParam(ps, GridParam::MasterLen);
        if (m_masterLenSamples == 0) {
            if (m_looperShiftHeldDuringTake[looper]) {
                for (int src = 0; src < kLooperCount; src++) {
                    if (src == looper) continue;
                    if (m_looperHasContent[src] && m_looperPlaying[src]) {
                        m_looperPlaying[src] = false;
                        setLooper(ps, src, LooperField::Play, 0.0f);
                    }
                }
            }
            long lenSamples = samplesOfTheTake(looper, now_ms, audio);
            if ((double)lenSamples < kShortestFirstLoopSeconds * activeSampleRate()) {
                fprintf(stderr, "[diag-quant] looper=%d first loop of %ld samples is under one beat at %.0f bpm: dropped, the tempo stays\n",
                        looper, lenSamples, kLinkFastestBpm);
                abandonTake(looper, now_ms, ps, audio);
                return;
            }
            if (lenSamples > kMaxLoopSamples) lenSamples = kMaxLoopSamples;
            const TakeLength solved = lengthAsFirstTake(looper, lenSamples, link);
            m_masterLenSamples = (long)solved.samples;
            if (solved.setsTempo) m_tappedBpm = 0.0;
            fprintf(stderr, "[diag-quant] looper=%d MASTER raw=%.0f sessionBpm=%.3f setsTempo=%d solvedBpm=%.3f solvedBeats=%.3f masterLen=%ld\n",
                    looper, (double)lenSamples, solved.sessionBpm, solved.setsTempo ? 1 : 0,
                    solved.bpm, solved.beats, m_masterLenSamples);
            setParam(ps, GridParam::RecordedBpm, (float)solved.bpm);
            setParam(ps, GridParam::RecordedBeats, (float)solved.beats);
            setParam(ps, GridParam::MasterLooper, (float)looper);
            setParam(ps, GridParam::MasterLen, (float)m_masterLenSamples);
            if (link && solved.setsTempo) link->imposeTempo(solved.bpm);
            pushLooperCommand(LooperCommand::Kind::Finish, looper, (float)m_masterLenSamples);
            expectFinish(looper, m_masterLenSamples, lenSamples, now_ms);
            m_looperPauseOthersOnFinish[looper] = false;
        } else {
            const long rawSamples = samplesOfTheTake(looper, now_ms, audio);
            if (rawSamples <= 0) {
                abandonTake(looper, now_ms, ps, audio);
                return;
            }
            const TakeLength take = lengthAsLaterTake(rawSamples, (double)m_masterLenSamples, ps, link);
            const double quantized = take.samples;
            fprintf(stderr, "[diag-quant] looper=%d TAKE raw=%ld tempoScale=%.4f recBpm=%.1f curBpm=%.1f masterLen=%ld recBeats=%.3f oneBeat=%.1f takeBeats=%.4f anchor=%.3f phrase=%.3f past=%.3f future=%.3f over=%.3f tol=%.3f finalBeats=%.3f quantized=%.4f\n",
                    looper, rawSamples, take.tempoScale,
                    (double)getParam(ps, GridParam::RecordedBpm),
                    (link ? link->audioRead().bpm : 0.0),
                    m_masterLenSamples, (double)std::max(1.0f, getParam(ps, GridParam::RecordedBeats)), take.oneBeatSamples,
                    take.takeBeats, take.ladder.anchor, (double)std::max(1.0f, getParam(ps, GridParam::RecordedBeats)),
                    take.ladder.past, take.ladder.future, take.ladder.overshoot, kNearCutBeats,
                    take.beats, quantized);
            const float endsAt = (float)quantized;
            pushLooperCommand(LooperCommand::Kind::Finish, looper, endsAt);
            expectFinish(looper, (long)std::ceil(endsAt), rawSamples, now_ms);
            m_looperPauseOthersOnFinish[looper] = m_looperShiftHeldDuringTake[looper];
        }
    } else if (!m_looperHasContent[looper]) {
        adoptPeerGrid(ps, link);
        expireLoopUndoOnArm(looper);
        loopStartsClean(looper, ps);
        char volume[24];
        snprintf(volume, sizeof volume, "looper%d/vol", looper);
        ps.publishBySlot(ps.getSlot(volume), 1.0f);
        pushLooperCommand(LooperCommand::Kind::Arm, looper);
        m_looperRecording[looper] = true;
        m_looperHolds[looper] = 0;
        m_looperKeepsBias[looper] = false;
        m_recordStartMs[looper] = now_ms;
        m_looperShiftHeldDuringTake[looper] = ps.getBySlot(monitorFoldSlot(ps), 0.0f) > 0.5f;
        armResampleFoldWindow(looper, audio);
    } else if (m_looperPlaying[looper]) {
        setLooper(ps, looper, LooperField::Play, 0.0f);
        m_looperPlaying[looper] = false;
    } else {
        setLooper(ps, looper, LooperField::Play, 1.0f);
        m_looperPlaying[looper] = true;
        m_newestLoop = looper;
    }
    updateLocalTransport(link);
}

bool ApcGrid::anyTakeRuns() const {
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperRecording[lp]) return true;
    return false;
}

void ApcGrid::adoptPeerGrid(ParamStore& ps, LinkBridge* link) {
    if (!link || anyTakeRuns() || getParam(ps, GridParam::MasterLen) > 0.0f) return;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp]) return;
    PeerGrid peer;
    if (!peerGridCell().tryRead(peer) || peer.beats < 1.0 || peer.untilMicros < peerGridNowMicros()) return;
    const LinkSnapshot session = link->audioRead();
    if (!session.synced || !session.phaseValid || std::fabs(session.bpm - peer.bpm) > 1.0
        || std::fabs(session.loopQuantumBeats - peer.beats) > 1e-3) return;
    const long samples = std::lround(peer.beats * 60.0 / session.bpm * activeSampleRate());
    if (samples < 64 || samples > kMaxLoopSamples) return;
    m_masterLenSamples = samples;
    setParam(ps, GridParam::RecordedBpm, (float)session.bpm);
    setParam(ps, GridParam::RecordedBeats, (float)peer.beats);
    setParam(ps, GridParam::MasterLooper, -1.0f);
    setParam(ps, GridParam::MasterLen, (float)m_masterLenSamples);
    fprintf(stderr, "[diag-quant] empty bank takes the peer's grid: %.0f beats at %.3f bpm, masterLen=%ld\n",
            peer.beats, session.bpm, m_masterLenSamples);
}

static void pushSamplerEvent(Sampler* sampler, Sampler::EvType type, int slot) {
    if (sampler) sampler->pushEvent(type, slot, 0);
}

void ApcGrid::forgetLooperFromPresets(int looper) {
    m_presets.forgetLooper(looper);
}

static int automationHostOf(int note) {
    for (int input = 0; input < kApcInputRouteCount; input++) if (note == kApcInputRoutePadNotes[input]) return kFirstInputEffectsHost + input;
    return gridLooperIndex(note / kApcCols, note % kApcCols);
}

void ApcGrid::onPadPress(int note, unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    int row = note / kApcCols, col = note % kApcCols;
    interruptHolds(note);
    if (pressesTheShelf(note, ps)) return;
    if (takesForTheLanding(note)) {
        quantiseHoldEnds(ps);
        return;
    }
    if (m_automation.isDown() && !m_followsMap) {
        const int host = automationHostOf(note);
        if (host >= 0) {
            m_automation.hold(host);
            return;
        }
    }

    for (int c = 0; c < kApcInputRouteCount; c++) {
        if (note == kApcInputRoutePadNotes[c]) {
            onInputPad(c, true, ps);
            return;
        }
    }

    if (note == kApcQuantModePadNote) {
        m_wholeLoopHeld = m_quantiseIsHeld = true;
        m_landing.hold();
        onQuantModePadPress(ps);
        return;
    }
    if (note == kApcPlayModePadNote) {
        m_modeVisit = { true, false, m_play.mode() };
        m_play.pressMode();
        return;
    }
    if (note == kApcParametersPadNote) {
        pressParametersPad(now_ms, ps);
        return;
    }

    int looper = gridLooperIndex(row, col);
    if (looper >= 0) {
        if (!m_followsMap && (m_heldPage == (int)SoundBank::BuildHold || m_heldPage == kBigMovesPage)) {
            onSidechainLooperToggle(looper, ps);
            return;
        }
        if (m_looperHeld[looper]) return;
        if (m_shift) refreshUndoAvailable();
        if (m_shift && bringsBack(looper)) {
            undoPad(note, ps, link, audio);
            return;
        }
        m_touchedLooper = looper;
        m_thrownTakeLooper = -1;
        m_stoppedTogether = 0;
        m_stoppedPattern = false;
        const bool plainToggle = m_looperHasContent[looper] && !m_looperRecording[looper];
        m_looperHeld[looper] = true;
        m_looperHeldFromTheMap[looper] = m_followsMap;
        m_looperHoldStart[looper] = now_ms;
        m_looperHoldEraseMs[looper] = m_pressesComeByRadio ? kRadioLoopEraseMs : kLoopEraseMs;
        m_looperPlayingBeforePress[looper] = m_looperPlaying[looper];
        m_loopsAdjusted &= ~(1u << looper);
        m_loopsMeant &= ~(1u << looper);
        if (plainToggle && !m_followsMap) m_loopsMeant |= 1u << looper;
        if (m_followsMap && !m_looperHasContent[looper] && !m_looperRecording[looper]) finishRunningTakes(now_ms, ps, link, audio);
        applyRecPlayCycle(looper, now_ms, ps, link, audio);
        m_looperHoldErasable[looper] = plainToggle;
        return;
    }
    int preset = gridPresetIndex(row, col);
    if (preset >= 0 && (m_shift || m_performanceButtons.armed(now_ms) == preset)) {
        PerformanceStore* const store = AudioThread::performances();
        const bool saved = store && (store->savedButtons() >> preset & 1u);
        if (m_performanceButtons.press(preset, now_ms, saved) == PerformancePress::Load && store) {
            forgetUndoForLoad();
            store->load(preset);
        }
        return;
    }
    if (preset >= 0) {
        onPresetPress(preset, now_ms, ps, audio ? audio->sampler() : nullptr);
        return;
    }
}

void ApcGrid::visitEnds(int note) {
    if (m_visit.note != note) return;
    if (m_visit.turned) {
        m_play.showDials(m_visit.playPage);
        m_harmonyTap.forget();
        m_synthKnobs = m_visit.synthKnobs;
    }
    m_visit = {};
}

void ApcGrid::pressParametersPad(unsigned now_ms, ParamStore& ps) {
    if (m_shift) {
        emptyThePattern();
        return;
    }
    m_parametersHold = padHoldFrom(now_ms);
    const TapTurn turn = m_harmonyTap.press(now_ms);
    m_harmonyHold = { true, turn == TapTurn::Second };
    if (turn == TapTurn::Second) {
        m_play.showDials(m_pageBeforeTheTap);
        visitBegins(kApcParametersPadNote, m_pageBeforeTheTap, m_synthKnobs);
        m_scaleBeforeTheTap = m_harmony.scaleIsOn();
        m_harmony.switchScale(!m_scaleBeforeTheTap);
        publishHarmony(ps);
        return;
    }
    if (turn == TapTurn::TakesTheSecondBack) {
        m_harmony.switchScale(m_scaleBeforeTheTap);
        publishHarmony(ps);
    }
    m_pageBeforeTheTap = m_play.dialsOnPage();
    visitBegins(kApcParametersPadNote, m_pageBeforeTheTap, m_synthKnobs);
    m_play.pressParameters();
}

void ApcGrid::emptyThePattern() {
    m_harmonyTap.forget();
    if (m_play.emptyPattern()) noteUndoable(UndoKind::PatternClear);
}

void ApcGrid::chooseHarmony(int key, ParamStore& ps) {
    m_visit.turned = true;
    m_harmonyTap.forget();
    if (m_harmonyHold.isSecondTap) m_harmony.rootIs(key);
    else m_harmony.pressChord(key % kScaleSteps);
    publishHarmony(ps);
}

void ApcGrid::chooseScale(float dial01, ParamStore& ps) {
    m_visit.turned = true;
    m_harmonyTap.forget();
    m_harmony.scaleAt(dial01);
    publishHarmony(ps);
}

void ApcGrid::publishHarmony(ParamStore& ps) {
    setParam(ps, GridParam::KeyHarmony, m_harmony.packed());
}

void ApcGrid::modeVisitEnds() {
    if (m_modeVisit.held && m_modeVisit.played) m_play.returnTo(m_modeVisit.before);
    m_modeVisit = {};
}

void ApcGrid::onPadRelease(int note, unsigned, ParamStore& ps, LinkBridge* link, AudioThread*) {
    if (m_shelfPads.test((size_t)note)) {
        m_shelfPads.reset((size_t)note);
        return;
    }
    if (m_landingPads.test((size_t)note)) {
        m_landingPads.reset((size_t)note);
        return;
    }
    if (automationHostOf(note) >= 0 && m_automation.letGo(automationHostOf(note))) return;
    for (int c = 0; c < kApcInputRouteCount; c++) {
        if (note != kApcInputRoutePadNotes[c]) continue;
        onInputPad(c, false, ps);
        return;
    }
    if (note == kApcQuantModePadNote) quantisePadLetGo(ps, link);
    visitEnds(note);
    if (note == kApcPlayModePadNote) modeVisitEnds();
    if (note == kApcParametersPadNote) m_harmonyHold = {};
    int row = note / kApcCols, col = note % kApcCols;

    int looper = gridLooperIndex(row, col);
    if (looper >= 0) {
        m_looperHeld[looper] = false;
        m_looperHoldErasable[looper] = false;
        m_loopsMeant &= ~(1u << looper);
        return;
    }
    int preset = gridPresetIndex(row, col);
    if (preset >= 0 && m_performanceButtons.holds(preset)) {
        m_performanceButtons.release(preset);
        return;
    }
    if (preset >= 0) m_presets.release(preset);
}

void ApcGrid::interruptHolds(int note, bool keepsPerformanceArm) {
    for (int looper = 0; looper < kLooperCount; looper++)
        if (kApcLooperNote(looper) != note) m_looperHoldErasable[looper] = false;
    const int slot = note >= 0 && note < kApcRows * kApcCols ? gridPresetIndex(note / kApcCols, note % kApcCols) : -1;
    if (note != kApcBtnDubFx) m_dubHeldSince.reset();
    if (note != kApcParametersPadNote) m_harmonyTap.forget();
    m_presets.interruptHolds(slot);
    if (keepsPerformanceArm) m_performanceButtons.cancelHold();
    else m_performanceButtons.interruptHold(slot);
}

void ApcGrid::followNextLength(unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    m_nextLengthBeats = 0.0;
    int take = -1;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperRecording[lp] && !looperFinishing(lp) && (take < 0 || lp == m_touchedLooper)) take = lp;
    if (take < 0) return;
    const double rate = (double)activeSampleRate();
    const double samples = audio ? (double)telemetry.looperWriteIdx[take] : (double)(now_ms - m_recordStartMs[take]) * rate / 1000.0;
    if (samples <= 0.0) return;
    const double sessionBpm = link ? link->beatNow().bpm : 0.0;
    const double masterLen = (double)getParam(ps, GridParam::MasterLen);
    if (masterLen <= 0.0) {
        m_nextLengthBeats = lengthOfTheFirstTake(samples / rate, sessionBpm > 1.0 ? sessionBpm : 120.0, isEmptyBeside(take) && !m_partnerKeepsTempo, m_tappedBpm, m_quantAllBeats).beats;
        return;
    }
    const double phraseBeats = std::max(1.0, (double)getParam(ps, GridParam::RecordedBeats));
    const double recordedBpm = (double)getParam(ps, GridParam::RecordedBpm);
    const double tempoScale = recordedBpm > 1.0 && sessionBpm > 1.0 ? recordedBpm / sessionBpm : 1.0;
    m_nextLengthBeats = lengthOfALaterTake(samples / tempoScale * phraseBeats / masterLen, phraseBeats, m_quantAllBeats).beats;
}

bool ApcGrid::isEmptyBeside(int looper) const {
    for (int lp = 0; lp < kLooperCount; lp++) if (lp != looper && m_looperHasContent[lp]) return false;
    return true;
}

void ApcGrid::pollHolds(unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (audio) attachSynth(audio->synth());
    followReturnedLoops(ps, link);
    followPerformances(now_ms, ps, link, audio);
    if (m_bankFlashReleaseAt != 0 && now_ms >= m_bankFlashReleaseAt) {
        m_bankFlashReleaseAt = 0;
    }
    {
        GridParamSlots& slots = slotsOf(ps);
        for (int looper = 0; looper < kLooperCount; looper++)
            ps.publishBySlotIfChanged(slots.looper(looper, LooperField::HasContent), m_looperHasContent[looper] ? 1.0f : 0.0f);
    }
    {
        const long bias = audio ? latencyBiasOf(telemetry.latencyBiasSamples) : kBlockSize;
        if (bias != m_latencyBiasWritten) {
            m_latencyBiasWritten = bias;
            for (int looper = 0; looper < kLooperCount; looper++) {
                if (!m_looperHasContent[looper] || m_looperRecording[looper] || m_looperKeepsBias[looper]) continue;
                setLooper(ps, looper, LooperField::LatencyBias, (float)takeLatencyBias(looper, bias, audio));
            }
        }
    }
    for (int looper = 0; looper < kLooperCount; looper++) {
        closeTakeAtTheLongestLoop(looper, now_ms, telemetry, ps, link, audio);
        if (m_looperFinishTargetPending[looper] <= 0.0f) continue;
        const bool reached = audio
            ? (double)telemetry.looperWriteIdx[looper] >= (double)m_looperFinishTargetPending[looper]
            : true;
        const unsigned pendingMs = now_ms - m_looperFinishPendingSinceMs[looper];
        if (!reached && pendingMs > m_looperFinishOverdueMs[looper]) {
            const int sf = (int)telemetry.looperStateFlags[looper];
            const bool takeNeverRan = (sf & 12) == 0;
            if (takeNeverRan || m_looperFinishOverduePolls[looper] == 0) {
                fprintf(stderr, "[diag-finish-stuck] looper=%d writeIdx=%.1f target=%.1f pendingMs=%u pend=%d fin=%d act=%d gate=%d\n",
                        looper, (double)telemetry.looperWriteIdx[looper], (double)m_looperFinishTargetPending[looper],
                        pendingMs, sf & 1, (sf >> 1) & 1, (sf >> 2) & 1, (sf >> 3) & 1);
            }
            m_looperFinishOverduePolls[looper]++;
            if (takeNeverRan) {
                abandonTake(looper, now_ms, ps, audio);
                continue;
            }
        }
        const bool givenUp = !reached && pendingMs > m_looperFinishOverdueMs[looper] + kFinishGiveUpMs;
        if (givenUp) fprintf(stderr, "[diag-finish-stuck] looper=%d gave up waiting after %u ms: the pad answers again\n", looper, pendingMs);
        if (reached || givenUp) {
            if (m_looperFinishOverduePolls[looper] != 0) {
                fprintf(stderr, "[diag-finish-stuck] looper=%d finished %u ms after its request, overdue for %u polls\n",
                        looper, pendingMs, m_looperFinishOverduePolls[looper]);
                m_looperFinishOverduePolls[looper] = 0;
            }
            m_automation.takeEnds(looper, (double)m_looperFinishTargetPending[looper],
                                  beatsOf((double)m_looperFinishTargetPending[looper], (double)getParam(ps, GridParam::MasterLen), (double)getParam(ps, GridParam::RecordedBeats)));
            m_newestLoop = looper;
            m_looperRecording[looper] = false;
            m_looperFinishTargetPending[looper] = 0.0f;
            if (m_looperPauseOthersOnFinish[looper]) {
                m_looperPauseOthersOnFinish[looper] = false;
                for (int src = 0; src < kLooperCount; src++) {
                    if (src == looper) continue;
                    if (m_looperHasContent[src] && m_looperPlaying[src]) {
                        m_looperPlaying[src] = false;
                        setLooper(ps, src, LooperField::Play, 0.0f);
                    }
                }
            }
        }
    }
    if (m_dubHeldSince && now_ms - *m_dubHeldSince >= kHoldEraseMs) everythingToBase(ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
    bool shiftHeldNow = ps.getBySlot(monitorFoldSlot(ps), 0.0f) > 0.5f;
    if (shiftHeldNow) {
        for (int looper = 0; looper < kLooperCount; looper++) {
            if (m_looperRecording[looper]) m_looperShiftHeldDuringTake[looper] = true;
        }
    }
    for (int looper = 0; looper < kLooperCount; looper++) {
        if (!m_looperHeld[looper] || !m_looperHoldErasable[looper]) continue;
        if (now_ms - m_looperHoldStart[looper] < m_looperHoldEraseMs[looper]) continue;
        m_looperHoldErasable[looper] = false;
        if (m_looperHasContent[looper] && !m_looperRecording[looper]) eraseLooper(looper, ps);
    }
    bool anyHasContent = false;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp]) { anyHasContent = true; break; }
    if (!anyHasContent && audio) {
        for (int lp = 0; lp < kLooperCount; lp++) {
            if (!m_looperWrapLenStaleAfterWipe[lp] && telemetry.looperWrapLen[lp] > 1.0f) {
                m_looperHasContent[lp] = true;
                anyHasContent = true;
            }
        }
    }
    const bool waitingOnAPeerGrid = m_masterLenSamples != 0 && anyTakeRuns() && getParam(ps, GridParam::MasterLooper) < 0.0f;
    if (!anyHasContent && m_masterLenSamples != 0 && !waitingOnAPeerGrid) {
        m_masterLenSamples = 0;
        setParam(ps, GridParam::MasterLen, 0.0f);
        setParam(ps, GridParam::RecordedBpm, 0.0f);
        setParam(ps, GridParam::RecordedBeats, 0.0f);
        if (link) link->resetTempoAuthority();
    }
    hearTheLoops(telemetry, ps);
    followRideAndLanding(now_ms, ps, link, audio ? audio->homeFx() : nullptr);
    followNextLength(now_ms, telemetry, ps, link, audio);
    for (int looper = 0; looper < kLooperCount; looper++)
        m_eraseIsNear[looper] = m_looperHeld[looper] && m_looperHoldErasable[looper] && now_ms - m_looperHoldStart[looper] + kEraseShownMs >= m_looperHoldEraseMs[looper];
    Sampler* sampler = audio ? audio->sampler() : nullptr;
    const uint32_t clearedPresets = m_presets.pollHold(now_ms);
    for (int p = 0; p < kPresetCount; p++) {
        if (!(clearedPresets & (1u << p))) continue;
        const PresetButtons::Slot& was = m_presets.clearedSlot(p);
        if (was.hasState || was.hasArrangement || was.drum >= 0 || was.pendingDrum >= 0) keepPresetSlot(p, was, false, sampler);
    }
    for (PresetButtons::DueStore due = m_presets.takeDueStore(now_ms); due.slot >= 0; due = m_presets.takeDueStore(now_ms)) {
        if (due.kind == PresetStore::Drum) {
            if (due.before.hasArrangement) keepPresetSlot(due.slot, due.before, true, sampler);
            requestPresetDrumStore(due.slot, sampler);
            continue;
        }
        if (due.before.hasArrangement) keepPresetSlot(due.slot, due.before, true, sampler);
        applyMask(due.mask, ps);
    }
    if (m_drumTap.due(now_ms)) clearDrumsKeepingUndo(sampler);
    if (m_livePress.down && now_ms - m_livePress.sinceMs >= kLiveTapMs) liveOnlyLooks(ps);
    m_momentary.follow(now_ms, ps);
    followAutomation(telemetry, ps);
    followMoves(telemetry, ps);
    keepMovesForACrash(now_ms);
    settlePresetDrumStores(sampler);
    refreshUndoAvailable();
}

void ApcGrid::abandonGestures(unsigned now_ms) {
    for (const HoldRow& row : kHoldTable) m_momentary.letGo(row.held, now_ms);
    m_livePress = {};
    m_automation.abandon();
    m_shelfPads.reset();
    m_metronomePress = {};
    m_wholeLoopHeld = false;
    m_landingPads.reset();
    if (m_landing.collects()) m_landing.forget();
    for (int looper = 0; looper < kLooperCount; looper++) {
        m_looperHeld[looper] = false;
        m_looperHoldErasable[looper] = false;
    }
    m_presets.abandonPresses();
    m_performanceButtons.abandon();
    m_drumTap.forget();
    m_harmonyTap.forget();
    m_harmonyHold = {};
    visitEnds(m_visit.note);
    modeVisitEnds();
    m_punchedLooper = -1;
    m_heldPage = -1;
    m_pressedStation.reset();
    m_dubHeldSince.reset();
    m_loopsAdjusted = 0;
    m_loopsMeant = 0;
    m_quantiseIsHeld = false;
    for (InputPad& pad : m_inputPads) pad = {};
}

unsigned ApcGrid::msUntilNextDeadline(unsigned now_ms) const {
    unsigned soonest = std::min(m_presets.msUntilHoldClear(now_ms), m_play.msUntilNextFollow());
    soonest = std::min(soonest, m_performanceButtons.msUntilRemove(now_ms));
    soonest = std::min(soonest, m_performanceButtons.msUntilDisarm(now_ms));
    soonest = std::min(soonest, m_presets.msUntilDueStore(now_ms));
    soonest = std::min({ soonest, m_drumTap.msUntilDue(now_ms), m_momentary.msUntilNextStep() });
    auto consider = [&](unsigned deadline) { soonest = std::min(soonest, msUntilPendingDeadline(deadline, now_ms)); };
    if (m_dubHeldSince) consider(*m_dubHeldSince + kHoldEraseMs);
    if (m_livePress.down && !m_livePress.onlyLooks) consider(m_livePress.sinceMs + kLiveTapMs);
    if (m_bankFlashReleaseAt != 0) consider(m_bankFlashReleaseAt);
    if (m_rideAsked || m_rideEnds) soonest = 0;
    if (m_landing.waits() && m_lastBpm > 1.0) consider(m_lastBeatMs + std::min(1000000u, m_landing.msUntilDue(m_lastBeat, m_lastBpm)));
    if (movesWaitToBeKept()) consider(m_movesKept ? m_movesKeptAt + MovesJournal::kAtMostEveryMs : now_ms);
    for (int looper = 0; looper < kLooperCount; looper++)
        if (m_looperHeld[looper] && m_looperHoldErasable[looper]) consider(m_looperHoldStart[looper] + m_looperHoldEraseMs[looper] - (m_eraseIsNear[looper] ? 0 : kEraseShownMs));
    return soonest;
}

bool ApcGrid::changesWithoutInput() const {
    if (m_shift || m_play.patternRuns() || m_ride.runs() || m_landing.waits()) return true;
    for (int looper = 0; looper < kLooperCount; looper++)
        if (m_looperRecording[looper] || m_looperFinishTargetPending[looper] > 0.0f) return true;
    for (int p = 0; p < kPresetCount; p++)
        if (m_presets.pendingDrum(p) >= 0) return true;
    return false;
}

uint32_t ApcGrid::playingLooperMask() const {
    uint32_t mask = 0;
    for (int n = 0; n < kLooperCount; n++)
        if (m_looperHasContent[n] && m_looperPlaying[n]) mask |= (1u << n);
    return mask;
}

void ApcGrid::noteDrumKeyUp(int keyIdx) {
    for (int i = 0; i < m_heldDrumKeyCount; i++) {
        if (m_heldDrumKeys[i] != keyIdx) continue;
        for (int j = i + 1; j < m_heldDrumKeyCount; j++) m_heldDrumKeys[j - 1] = m_heldDrumKeys[j];
        m_heldDrumKeyCount--;
        return;
    }
}

void ApcGrid::noteDrumKeyDown(int keyIdx) {
    if (keyIdx < 0) return;
    noteDrumKeyUp(keyIdx);
    if (m_heldDrumKeyCount < kHeldDrumKeyCap) m_heldDrumKeys[m_heldDrumKeyCount++] = keyIdx;
}

int ApcGrid::heldLoadedDrumKey(const Sampler* sampler) const {
    if (!sampler) return -1;
    for (int i = m_heldDrumKeyCount - 1; i >= 0; i--)
        if (sampler->drumLoaded(m_heldDrumKeys[i])) return m_heldDrumKeys[i];
    return -1;
}

void ApcGrid::requestPresetDrumStore(int preset, Sampler* sampler) {
    if (!sampler) {
        m_presets.abandonDrumStore(preset);
        return;
    }
    sampler->takePresetStoreResult(preset);
    if (!sampler->pushEvent(Sampler::EV_PRESET_STORE, preset, m_presets.pendingDrum(preset)))
        m_presets.abandonDrumStore(preset);
}

void ApcGrid::settlePresetDrumStores(Sampler* sampler) {
    for (int p = 0; p < kPresetCount; p++) {
        if (m_presets.pendingDrum(p) < 0) continue;
        const int result = sampler ? sampler->takePresetStoreResult(p) : -1;
        if (result > 0) m_presets.commitDrumStore(p);
        else if (result < 0) m_presets.abandonDrumStore(p);
    }
}

void ApcGrid::takeSamplerState(int preset, Sampler* sampler) {
    expireDrumUndo(sampler);
    if (!sampler) return;
    applySamplerSound(m_stateSound[preset], *sampler);
    pushSamplerEvent(sampler, Sampler::EV_STATE_APPLY, preset);
    m_play.loadState(preset);
    m_kitButton = preset;
    m_factoryKit = -1;
    soundShelf().kitPlays({});
}

void ApcGrid::onPresetPress(int preset, unsigned now_ms, ParamStore& ps, Sampler* sampler) {
    const bool hadDrum = m_presets.drum(preset) >= 0;
    const bool samplerHasSound = sampler && (!sampler->empty() || sampler->granulatorEnabled() || m_play.hasPattern());
    const PresetPress press = m_presets.press(preset, now_ms, m_sustainHeld, samplerHasSound, playingLooperMask(), heldLoadedDrumKey(sampler));
    switch (press) {
        case PresetPress::StoreState:
            if (preset == m_drumUndoSlot) {
                m_drumUndoSlot = -1;
                forgetUndo(UndoKind::DrumClear);
            }
            if (preset == m_clearedPreset.slot) m_clearedPreset.owesStateClear = false;
            m_stateSound[preset] = samplerSound(*sampler);
            if (hadDrum) pushSamplerEvent(sampler, Sampler::EV_PRESET_CLEAR, preset);
            pushSamplerEvent(sampler, Sampler::EV_STATE_STORE, preset);
            m_play.storeState(preset);
            break;
        case PresetPress::SwitchState:
        case PresetPress::SwitchStateAndApply:
            takeSamplerState(preset, sampler);
            if (press == PresetPress::SwitchStateAndApply) applyPresetOnPress(preset, ps);
            break;
        case PresetPress::Apply:
            applyPresetOnPress(preset, ps);
            break;
        case PresetPress::PlayDrum:
            pushSamplerEvent(sampler, Sampler::EV_PRESET_PLAY, preset);
            break;
        case PresetPress::None:
            break;
    }
}

SamplerSound ApcGrid::samplerSound(const Sampler& sampler) const {
    SamplerSound sound;
    sound.envelopes = sampler.envelopes();
    sound.granulator = m_granulatorLatched;
    sound.granular = m_granular;
    std::copy_n(m_grainWeight, kGrainSets, sound.dials + 1);
    return sound;
}

void ApcGrid::applySamplerSound(const SamplerSound& sound, Sampler& sampler) {
    sampler.setEnvelopes(sound.envelopes);
    m_granulatorLatched = sound.granulator;
    m_granular = sound.granular;
    std::copy_n(sound.dials + 1, kGrainSets, m_grainWeight);
    applyGranulatorMorph(&sampler);
    sampler.setGranulatorEnabled(m_granulatorLatched);
}

void ApcGrid::onRecPress(ParamStore& ps, AudioThread* audio) {
    interruptHolds(-1);
    if (m_play.hasPattern()) {
        m_saveWaitsForPattern = true;
        m_play.requestLivePattern();
        return;
    }
    savePerformance(ps, audio, nullptr);
}

void ApcGrid::savePerformance(ParamStore& ps, AudioThread* audio, const NotePattern* livePattern) {
    PerformanceStore* const store = AudioThread::performances();
    if (!store) return;
    PerformanceControls c = performanceControls(ps, audio ? audio->sampler() : nullptr);
    c.patterns.resize(kPresetCount + 1);
    for (int p = 0; p < kPresetCount; p++) c.patterns[(size_t)p] = m_play.statePattern(p);
    if (livePattern) c.patterns[PerformanceControls::kCurrentPattern] = *livePattern;
    else resetPattern(c.patterns[PerformanceControls::kCurrentPattern]);
    store->save(c);
}

void ApcGrid::followReturnedLoops(ParamStore& ps, LinkBridge* link) {
    if (m_synth && !m_synthMovesToReturn.empty()) bringSynthMoves(std::exchange(m_synthMovesToReturn, StoredMoves{}));
    const RestoredLoops& back = restoredLoops();
    const uint32_t generation = back.generation.load(std::memory_order_acquire);
    if (generation == m_returnedLoopsSeen) return;
    m_returnedLoopsSeen = generation;
    LoopBalance returned;
    uint32_t version = 0;
    back.balance.read(returned, version);
    takeLoopBalance(returned);
    const uint32_t loops = back.loops.load(std::memory_order_relaxed);
    const uint32_t playing = back.playing.load(std::memory_order_relaxed);
    const uint32_t sidechain = back.sidechain.load(std::memory_order_relaxed);
    m_masterLenSamples = back.masterLen.load(std::memory_order_relaxed);
    for (int lp = 0; lp < kLooperCount; lp++) {
        const uint32_t bit = 1u << lp;
        m_looperHasContent[lp] = (loops & bit) != 0;
        m_looperHolds[lp] = 0;
        m_looperPlaying[lp] = (playing & loops & bit) != 0;
        m_looperWrapLenStaleAfterWipe[lp] = !m_looperHasContent[lp];
        m_looperIsSidechainSource[lp] = (sidechain & bit) != 0;
        m_looperKeepsBias[lp] = m_looperHasContent[lp];
    }
    if (!loops) return;
    updateLocalTransport(link);
    m_synthMovesToReturn = m_movesJournal.takeWhatWasBefore();
    bringLoopLanes(m_synthMovesToReturn.lanes, ps);
}

void ApcGrid::followPerformances(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    PerformanceStore* const store = AudioThread::performances();
    if (!store) return;
    if (m_saveWaitsForPattern) {
        NotePattern live;
        if (m_play.takeLivePattern(live)) {
            m_saveWaitsForPattern = false;
            savePerformance(ps, audio, &live);
        }
    }
    const int doomed = m_performanceButtons.heldLongEnoughToRemove(now_ms);
    if (doomed >= 0 && (store->savedButtons() >> doomed & 1u) && store->remove(doomed)) noteUndoable(UndoKind::PerformanceDelete);
    m_savedPerformances = store->savedButtons();
    const PerformanceLoad load = store->loadState();
    if (load == PerformanceLoad::Failed) {
        m_failedLoads++;
        store->acknowledgeFailedLoad();
    }
    if (m_arrivingBalance && load != PerformanceLoad::Ready && load != PerformanceLoad::Fading) {
        takeLoopBalance(*m_arrivingBalance);
        m_arrivingBalance.reset();
        m_outgoingLoops = 0;
        for (int lp = 0; lp < kLooperCount; lp++) tellLoopValues(lp, ps);
    }
    if (load == PerformanceLoad::Ready) startLoadedPerformance(now_ms, ps, link, audio);
    m_loadingPerformance = load == PerformanceLoad::Idle || load == PerformanceLoad::Failed ? -1 : store->requestedButton();
}

void ApcGrid::startLoadedPerformance(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    PerformanceStore* const store = AudioThread::performances();
    const PerformanceControls& c = store->loadedControls();
    m_arrivingBalance = c.balance;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp]) m_outgoingLoops |= 1u << lp;
    forgetUndoForLoad();
    dropLoops(now_ms, ps, audio, true);
    m_automation.tellEveryHost();
    for (int lp = 0; lp < kLooperCount; lp++) tellLoopValues(lp, ps);
    m_presets.forgetActiveState();
    m_masterLenSamples = c.masterLen;
    LooperParamSlots slots;
    for (int lp = 0; lp < kLooperCount; lp++) {
        const uint32_t bit = 1u << lp;
        m_looperHasContent[lp] = (c.loops & bit) != 0;
        m_looperHolds[lp] = 0;
        m_looperPlaying[lp] = (c.playing & bit) != 0;
        m_looperWrapLenStaleAfterWipe[lp] = !m_looperHasContent[lp];
        m_looperIsSidechainSource[lp] = (c.sidechain & bit) != 0;
        m_looperKeepsBias[lp] = m_looperHasContent[lp];
        char name[24];
        snprintf(name, sizeof name, "looper%d/vol", lp);
        slots.volume[lp] = ps.getSlot(name);
        slots.play[lp] = slotsOf(ps).looper(lp, LooperField::Play);
        slots.sidechain[lp] = slotsOf(ps).looper(lp, LooperField::SidechainSrc);
        slots.latencyBias[lp] = slotsOf(ps).looper(lp, LooperField::LatencyBias);
    }
    for (int p = 0; p < kPresetCount; p++) {
        const ButtonContent& b = c.button[p];
        m_presets.restore(p, b.hasArrangement, b.arrangement, b.hasState, b.drumKey);
        m_stateSound[p] = b.sound;
        m_play.setStatePattern(p, c.patterns[(size_t)p]);
    }
    m_play.setLivePattern(c.patterns[PerformanceControls::kCurrentPattern]);
    if (Sampler* const sampler = audio ? audio->sampler() : nullptr) applySamplerSound(c.sound, *sampler);
    if (link) {
        if (c.loops) link->imposeTempo(c.bpm);
        else link->resetTempoAuthority();
    }
    store->adopt(slots);
    bringLoopLanes(c.moves.lanes, ps);
    bringSynthMoves(c.moves);
    updateLocalTransport(link);
}

void ApcGrid::storeLoopLanes(int looper, std::vector<StoredLane>& out) const {
    if (!m_looperHasContent[looper]) return;
    const auto store = [&](const auto& lanes, const auto& resting, const auto& names) {
        for (size_t v = 0; v < lanes.size(); v++) if (!(lanes[v] == resting[v])) out.push_back(StoredLane{ looper, names[v], lanes[v].value, lanes[v].under, lanes[v].cells });
    };
    store(m_automation.moves().settledHost(looper), m_automation.moves().resting(), kVolumeEffectNames);
    store(m_loopMoves.settledHost(looper), m_loopMoves.resting(), kLoopValueNames);
}

static int synthMoveDial(int move, int sound) {
    return move < kFxKnobCount ? synthpatch::bankDialAt(sound, move) : synthpatch::kDialOfLayer[1][move - kFxKnobCount];
}

static std::string synthMoveName(int move, int sound) {
    return std::string(move < kFxKnobCount ? "SYNTH " : "SHIFT ") + synthpatch::Patch::dialName(synthMoveDial(move, sound));
}

static bool synthMoveWasNamedLegacy(const std::string& name, int move) {
    return name == synthpatch::Patch::dialName(synthpatch::kDialOfLayer[move / synthpatch::kLayerDials][move % synthpatch::kLayerDials]);
}

StoredMoves ApcGrid::storedMoves() const {
    StoredMoves moves;
    for (int lp = 0; lp < kLooperCount; lp++) storeLoopLanes(lp, moves.lanes);
    if (!m_synth) return moves;
    const SynthMoves::HostLanes synth = m_synthMoves.settledHost(0);
    const int sound = m_synth->sound();
    const size_t ofTheLoops = moves.lanes.size();
    for (size_t move = 0; move < synth.size(); move++) {
        const SynthMoves::Lane& lane = synth[move];
        if (lane.cells.empty() || lane.clock < 0 || !m_looperHasContent[lane.clock]) continue;
        moves.lanes.push_back(StoredLane{ lane.clock, synthMoveName((int)move, sound), lane.value, lane.under, lane.cells });
    }
    if (moves.lanes.size() == ofTheLoops) return moves;
    const synthpatch::State patch = m_synth->patchState();
    moves.synthSound = m_synth->soundName();
    moves.synthShape = m_synth->shapeName();
    moves.synthKnobsAreSweet = true;
    for (int dial = 0; dial < synthpatch::kDials; dial++) if (synthpatch::Patch::has(dial)) moves.synthDials.emplace_back(synthpatch::Patch::dialName(dial), patch.values[dial]);
    return moves;
}

void ApcGrid::bringSynthMoves(const StoredMoves& moves) {
    if (!m_synth || moves.synthDials.empty()) return;
    int count = 0;
    const synthpatch::Sound* const sounds = synthpatch::sounds(count);
    int sound = synthpatch::Patch::kStartSound;
    for (int k = 0; k < count; k++) if (moves.synthSound == sounds[k].name) sound = k;
    int shape = 0;
    for (int k = 0; k < kSoundShapes; k++) if (moves.synthShape == kSoundShapeNames[k]) shape = k;
    synthpatch::State patch = synthpatch::Patch::baseOf(sound, shape);
    for (const auto& [name, place] : moves.synthDials)
        for (int dial = 0; dial < synthpatch::kDials; dial++) if (name == synthpatch::Patch::dialName(dial)) patch.values[dial] = place;
    m_synth->recallPatch(patch);
    for (const StoredLane& stored : moves.lanes) {
        if (!m_looperHasContent[stored.looper] || stored.cells.empty()) continue;
        SynthMoves::Lane lane;
        lane.value = stored.stands;
        lane.under = stored.under;
        lane.cells = stored.cells;
        for (int move = 0; move < 2 * kFxKnobCount; move++) {
            if (stored.name != synthMoveName(move, sound) && !synthMoveWasNamedLegacy(stored.name, move)) continue;
            if (!moves.synthKnobsAreSweet) {
                const SweetTravel travel = synthpatch::travelAt(move / kFxKnobCount, sound, move % kFxKnobCount);
                lane.value = travel.knobAt(lane.value);
                for (float& cell : lane.cells) cell = travel.knobAt(cell);
            }
            m_synthMoves.bringLane(0, move, lane, stored.looper);
            break;
        }
    }
}

uint32_t ApcGrid::moveChanges() const { return m_automation.moves().changes() + m_loopMoves.changes() + m_synthMoves.changes() + m_synthSoundChanges; }

bool ApcGrid::movesWaitToBeKept() const {
    return m_movesJournal.on() && (!m_movesKept || *m_movesKept != moveChanges()) && (m_movesKept || std::any_of(std::begin(m_looperHasContent), std::end(m_looperHasContent), [](bool has) { return has; }));
}

void ApcGrid::keepMovesForACrash(unsigned now_ms) {
    if (!movesWaitToBeKept() || (m_movesKept && now_ms - m_movesKeptAt < MovesJournal::kAtMostEveryMs)) return;
    m_movesKept = moveChanges();
    m_movesKeptAt = now_ms;
    m_movesJournal.keep(storedMoves());
}

void ApcGrid::bringLoopLanes(const std::vector<StoredLane>& lanes, ParamStore& ps) {
    for (const StoredLane& stored : lanes) {
        if (!m_looperHasContent[stored.looper]) continue;
        Automation::Moves::Lane lane;
        lane.value = stored.stands;
        lane.under = stored.under;
        lane.cells = stored.cells;
        for (int v = 0; v < kVolumeEffects; v++) if (stored.name == kVolumeEffectNames[v]) m_automation.bring(stored.looper, v, lane);
        StripMoves::Lane own;
        own.value = lane.value;
        own.under = lane.under;
        own.cells = lane.cells;
        for (int v = 0; v < kLoopValues; v++) if (stored.name == kLoopValueNames[v]) m_loopMoves.bringLane(stored.looper, v, own, stored.looper);
    }
    for (int lp = 0; lp < kLooperCount; lp++) tellLoopValues(lp, ps);
}

PerformanceControls ApcGrid::performanceControls(ParamStore& ps, const Sampler* sampler) const {
    PerformanceControls c;
    c.bpm = getParam(ps, GridParam::RecordedBpm);
    c.beats = getParam(ps, GridParam::RecordedBeats);
    c.masterLen = (long)getParam(ps, GridParam::MasterLen);
    c.playing = playingLooperMask();
    c.balance = m_balance;
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (m_looperIsSidechainSource[lp]) c.sidechain |= 1u << lp;
        char name[24];
        snprintf(name, sizeof name, "looper%d/vol", lp);
        c.volume[lp] = ps.getBySlot(ps.getSlot(name), 1.0f);
    }
    c.moves = storedMoves();
    if (sampler) c.sound = samplerSound(*sampler);
    for (int p = 0; p < kPresetCount; p++) {
        ButtonContent& b = c.button[p];
        b.hasArrangement = m_presets.hasArrangement(p);
        b.arrangement = m_presets.mask(p);
        b.hasState = m_presets.hasState(p);
        b.drumKey = m_presets.drum(p);
        b.sound = m_stateSound[p];
    }
    return c;
}

void ApcGrid::applyPresetOnPress(int p, ParamStore& ps) {
    const uint32_t was = playingLooperMask();
    applyPreset(p, ps);
    if (playingLooperMask() != was) m_presets.markActed(p);
}

void ApcGrid::applyPreset(int p, ParamStore& ps) {
    if (m_presets.hasArrangement(p)) applyMask(m_presets.mask(p), ps);
}

void ApcGrid::applyMask(uint32_t mask, ParamStore& ps) {
    m_stoppedTogether = 0;
    m_stoppedPattern = false;
    for (int n = 0; n < kLooperCount; n++) {
        if (!m_looperHasContent[n]) continue;
        bool shouldPlay = (mask & (1u << n)) != 0;
        if (shouldPlay != m_looperPlaying[n]) {
            setLooper(ps, n, LooperField::Play, shouldPlay ? 1.0f : 0.0f);
            m_looperPlaying[n] = shouldPlay;
        }
    }
}

void ApcGrid::onModWheel(uint8_t data2, ParamStore& ps) {
    if (synthTakesWheels()) {
        m_synth->modWheel(data2);
        return;
    }
    if (m_keysMode == KeysMode::MultiKey) return;
    bool inDeadzone = (data2 >= 59 && data2 <= 69);
    if (!m_liveEngaged) { setParam(ps, GridParam::PitchBendEngaged, 0.0f); setParam(ps, GridParam::PitchBend, 0.0f); return; }
    if (inDeadzone) {
        setParam(ps, GridParam::PitchBendEngaged, 0.0f);
        setParam(ps, GridParam::PitchBend, 0.0f);
    } else {
        float semis = ((float)((int)data2 - 64)) * 12.0f / 63.0f;
        setParam(ps, GridParam::PitchBend, semis);
        setParam(ps, GridParam::PitchBendEngaged, 1.0f);
    }
}
int ApcGrid::pitchWithoutAJump(int place) {
    const int before = std::exchange(m_pitchKnobAt, place);
    const bool inStep = before == m_pitchHeardAt;
    const bool passesWhatIsHeard = (before < m_pitchHeardAt) != (place < m_pitchHeardAt);
    if (inStep || passesWhatIsHeard) return m_pitchHeardAt = place;
    const int end = place > before ? 127 << 7 : 0;
    const int left = std::abs(end - before);
    m_pitchHeardAt = left == 0 ? place : m_pitchHeardAt + (int)((int64_t)(end - m_pitchHeardAt) * std::abs(place - before) / left);
    return m_pitchHeardAt;
}

void ApcGrid::onAbsolutePitch(uint8_t data2, ParamStore& ps) {
    const bool bendsOn = keepsItsOldJob(kDialThePitchKnobTurns);
    if (bendsOn) noHeldLoopIsErased();
    if (heldRow() && !bendsOn && (heldRow()->held == Hold::Loop || MomentaryDials::there(*heldRow(), kDialThePitchKnobTurns, ps))) {
        m_pitchKnobAt = ((int)data2 << 7) + m_lowBits;
        onFxKnobCC(kFxKnobCcNumbers[kDialThePitchKnobTurns], data2, ps, nullptr, nullptr);
        return;
    }
    if (synthTakesWheels()) {
        m_synth->pitchBend(((int)data2 - 64) * 128 + m_lowBits);
        return;
    }
    if (m_keysMode == KeysMode::MultiKey) return;
    const int place = pitchWithoutAJump(((int)data2 << 7) + m_lowBits);
    if (!m_liveEngaged) { setParam(ps, GridParam::PitchBendEngaged, 0.0f); setParam(ps, GridParam::PitchBend, 0.0f); return; }
    const int fromCentre = place - (64 << 7);
    setParam(ps, GridParam::PitchBend, std::min(12.0f, 12.0f * (float)fromCentre / (fromCentre > 0 ? 63.0f * 128.0f : 64.0f * 128.0f)));
    setParam(ps, GridParam::PitchBendEngaged, fromCentre ? 1.0f : 0.0f);
}
void ApcGrid::onSynthModulation(uint8_t data2) {
    if (synthTakesWheels()) m_synth->modWheel(data2);
}
void ApcGrid::onTapTempo(int64_t pressMicros, LinkBridge* link) {
    interruptHolds(-1);
    if (noLoopHoldsTheTempo()) beatTheTempo(m_tapTempo.tap(pressMicros), link);
}
void ApcGrid::onWholeTempo(uint8_t high, LinkBridge* link) {
    const double bpm = (double)(high << 7 | m_wholeTempoLowBits) / kWholeTempoStepsPerBpm;
    if (noLoopHoldsTheTempo() && bpm >= TapTempo::kSlowestBpm && bpm <= TapTempo::kFastestBpm) beatTheTempo(bpm, link);
}
bool ApcGrid::noLoopHoldsTheTempo() const {
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp] || m_looperRecording[lp]) return false;
    return true;
}
void ApcGrid::beatTheTempo(double bpm, LinkBridge* link) {
    if (bpm <= 0.0 || !link) return;
    m_tappedBpm = bpm;
    link->imposeTempo(bpm);
    link->resetTempoAuthority();
}
const HoldRow* ApcGrid::heldRow() const {
    if (heldInput() >= 0) return nullptr;
    if (m_automation.isHeld()) return &holdRow(Hold::Automation);
    if (m_heldPage >= 0 && !m_momentaryIsNewest) return nullptr;
    if (m_momentary.newest()) return m_momentary.newest();
    if (m_heldPage < 0 && loopsInHand()) return &holdRow(Hold::Loop);
    if (m_heldPage < 0 && m_metronomePress.down && m_metronomePress.link && isEmpty()) return &holdRow(Hold::Metronome);
    return m_heldPage < 0 && m_automation.liveIsOn() ? &holdRow(Hold::Automation) : nullptr;
}

int ApcGrid::newestPlayingLoop() const {
    const auto plays = [this](int lp) { return m_looperHasContent[lp] && m_looperPlaying[lp] && !m_looperRecording[lp]; };
    if (m_newestLoop >= 0 && plays(m_newestLoop)) return m_newestLoop;
    for (int lp = 0; lp < kLooperCount; lp++) if (plays(lp)) return lp;
    return -1;
}

uint32_t ApcGrid::loopsWithSound() const {
    uint32_t loops = 0;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp] || m_looperRecording[lp]) loops |= 1u << lp;
    return loops;
}

double ApcGrid::beatsOf(double samples, double masterLen, double masterBeats) const { return masterLen > 0.0 ? samples / masterLen * std::max(1.0, masterBeats) : 0.0; }

static void setLoopVolume(int looper, float volume, ParamStore& ps) {
    char name[24];
    snprintf(name, sizeof name, "looper%d/vol", looper);
    ps.publishBySlotIfChanged(ps.getSlot(name), volume);
}

bool ApcGrid::keepsItsOldJob(int dial) {
    if (dial < 0 || dial >= kFxKnobCount) return false;
    DialHand& hand = m_dialHands[(size_t)dial];
    const int64_t now = currentPressMicros();
    const bool stillTurns = now - hand.atMicros < kHandRestsMicros && now >= hand.atMicros;
    const bool keeps = heldRow() && stillTurns && !hand.hold;
    hand = { now, keeps ? nullptr : heldRow() };
    return keeps;
}

void ApcGrid::noHeldLoopIsErased() {
    for (int lp = 0; lp < kLooperCount; lp++) if (loopsInHand() >> lp & 1u) m_looperHoldErasable[lp] = false;
}

uint32_t ApcGrid::loopsInHand() const {
    uint32_t loops = 0;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHeld[lp] && (m_loopsMeant >> lp & 1u) && m_looperHasContent[lp]) loops |= 1u << lp;
    return loops;
}

void ApcGrid::applyLoopValue(int looper, LoopValue v, float now, ParamStore& ps) {
    if (v != LoopValue::Level) {
        loopStrip().set(looper, v, now);
        return;
    }
    const float under = m_loopMoves.under(looper, (int)v);
    const bool rides = m_loopMoves.repeats(looper, (int)v) && m_balance.known() && under > 0.0f;
    setLoopVolume(looper, rides ? std::min(1.0f, now * m_balance.allLoops / under) : now, ps);
}

void ApcGrid::tellLoopValues(int looper, ParamStore& ps) {
    for (int v = 0; v < kLoopValues; v++)
        if (v != (int)LoopValue::Level || m_loopMoves.repeats(looper, v)) applyLoopValue(looper, (LoopValue)v, m_loopMoves.value(looper, v), ps);
}

void ApcGrid::noteLoopMoveUndoable() {
    if (!m_loopMoves.takeUndoable()) return;
    noteUndoable(UndoKind::LoopMove);
    refreshUndoAvailable();
}

void ApcGrid::turnLoopValue(int looper, LoopValue v, float now, ParamStore& ps) {
    keepLoopAsBeforeTheHold(looper, ps);
    m_loopsAdjusted |= 1u << looper;
    if (v == LoopValue::Level) m_loopMoves.standsAt(looper, (int)v, loopVolume(looper, ps));
    if (wholeLoop() || isASend(v)) {
        if (wholeLoop()) quantiseHoldEnds(ps);
        m_loopMoves.flat(looper, (int)v, now, currentPressMicros());
    } else m_loopMoves.turned(looper, (int)v, now, looper, currentPressMicros(), m_balance.known() && m_balance.allLoops > 0.0f ? m_balance.allLoops : 1.0f);
    applyLoopValue(looper, v, now, ps);
    noteLoopMoveUndoable();
}

void ApcGrid::takeOwnMoves(ErasedLoop& kept, int looper) {
    kept.effects = m_automation.takeLoop(looper);
    kept.values = m_loopMoves.takeHost(looper);
    m_loopMoves.forgetUndoOf(looper);
    m_loopMoves.loopIsGone(looper);
    kept.synthMoves = m_synthMoves.letGoOfClock(looper);
    m_synthMoves.loopIsGone(looper);
}

void ApcGrid::loopStartsClean(int looper, ParamStore& ps) {
    ErasedLoop gone;
    takeOwnMoves(gone, looper);
    m_automation.tellHost(looper);
    tellLoopValues(looper, ps);
}

int ApcGrid::synthMoveOf(int lane) {
    if (!isSoundLane(lane)) return -1;
    const SoundBank bank = soundLaneBank(lane);
    if (bank != SoundBank::Synth && bank != SoundBank::SynthShift) return -1;
    return (bank == SoundBank::SynthShift ? kFxKnobCount : 0) + soundLaneDial(lane);
}

bool ApcGrid::moveRuns(int lane) const {
    const int move = synthMoveOf(lane);
    return move >= 0 && playingLooperMask() != 0 && m_synthMoves.repeats(0, move);
}

void ApcGrid::followMoves(const GridTelemetry& telemetry, ParamStore& ps) {
    if (playingLooperMask() && m_synth)
        m_synthMoves.follow(telemetry.atMicros, [&](int, int move, float now) { m_synth->setDial(move / kFxKnobCount, move % kFxKnobCount, now); });
    m_loopMoves.follow(telemetry.atMicros, [&](int looper, int v, float now) { applyLoopValue(looper, (LoopValue)v, now, ps); });
}

void ApcGrid::followAutomation(const GridTelemetry& telemetry, ParamStore& ps) {
    const double masterLen = (double)getParam(ps, GridParam::MasterLen), masterBeats = (double)getParam(ps, GridParam::RecordedBeats);
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (m_looperRecording[lp]) {
            m_automation.takeRunsAt(lp, (double)telemetry.looperWriteIdx[lp]);
            continue;
        }
        const double length = (double)telemetry.looperWrapLen[lp];
        const auto eachMover = [&](const auto& tell) { tell(m_automation); tell(m_loopMoves); tell(m_synthMoves); };
        if (!telemetry.looperReadPos || !m_looperHasContent[lp] || length <= 0.0 || masterLen <= 0.0) eachMover([&](auto& moves) { moves.loopIsGone(lp); });
        else eachMover([&](auto& moves) { moves.loopStandsAt(lp, (double)telemetry.looperReadPos[lp] / length, beatsOf(length, masterLen, masterBeats), telemetry.atMicros); });
    }
    m_automation.follow(telemetry.atMicros);
}

void ApcGrid::onLivePress(unsigned now_ms, ParamStore& ps) {
    if (m_shift || m_livePress.down) {
        if (m_shift) onLiveEngageToggle(ps);
        return;
    }
    const bool aNoteWouldBreak = getParam(ps, GridParam::PitchBend) != 0.0f
        || std::any_of(std::begin(m_transposeVoiceNote), std::end(m_transposeVoiceNote), [](int note) { return note >= 0; });
    m_livePress = { true, !aNoteWouldBreak, false, m_liveEngaged, now_ms, m_keysMode };
    if (aNoteWouldBreak) interruptHolds(-1);
    else onLiveEngageToggle(ps);
    holdMomentary(Hold::Live);
}

void ApcGrid::onLiveRelease(unsigned now_ms, ParamStore& ps) {
    const LivePress press = std::exchange(m_livePress, {});
    if (!press.down) return;
    m_momentary.letGo(Hold::Live, now_ms);
    if (!press.onlyLooks && !press.switched) onLiveEngageToggle(ps);
}

void ApcGrid::liveOnlyLooks(ParamStore& ps) {
    if (!m_livePress.down || std::exchange(m_livePress.onlyLooks, true) || !m_livePress.switched) return;
    m_liveEngaged = m_livePress.liveBefore;
    m_keysMode = m_livePress.modeBefore;
    setParam(ps, GridParam::KeysMultimode, m_keysMode == KeysMode::MultiKey ? 1.0f : 0.0f);
}

template <typename Turned>
bool ApcGrid::turnsAMomentaryDial(int dial, const Turned& turned, ParamStore& ps) {
    if (keepsItsOldJob(dial)) {
        noHeldLoopIsErased();
        return false;
    }
    const HoldRow* const row = heldRow();
    if (!row) return false;
    if (row->held == Hold::Loop) {
        const LoopValue v = (LoopValue)dial;
        const bool there = MomentaryDials::there(*row, dial, ps);
        const float now = std::clamp((float)turned(dialValue(dial, ps, nullptr, nullptr)), 0.0f, 1.0f);
        const uint32_t loops = loopsInHand();
        for (int lp = 0; lp < kLooperCount; lp++) {
            if (!(loops >> lp & 1u)) continue;
            keepLoopAsBeforeTheHold(lp, ps);
            if (there) turnLoopValue(lp, v, now, ps);
        }
        return true;
    }
    if (row->held == Hold::Metronome) {
        if (dial != 0) return true;
        const double wanted = kSlowestOnADial + std::clamp((double)turned(heldTempo()), 0.0, 1.0) * (kFastestOnADial - kSlowestOnADial);
        turnTempo((int)std::lround((wanted - tempoOf(m_metronomePress.link)) / kBpmPerStep), m_metronomePress.link);
        if (std::exchange(m_metronomePress.turned, true)) return true;
        m_shuffleMode = m_metronomePress.shuffleBefore;
        setParam(ps, GridParam::ShuffleMode, (float)m_shuffleMode);
        return true;
    }
    if (row->held == Hold::Automation) {
        if (wholeLoop()) quantiseHoldEnds(ps);
        m_automation.turn(dial, turned, loopsWithSound(), wholeLoop(), newestPlayingLoop(), currentPressMicros());
        if (m_automation.takeUndoable()) {
            noteUndoable(UndoKind::EffectMove);
            refreshUndoAvailable();
        }
        return true;
    }
    if (!m_momentary.turn(dial, turned, ps)) return true;
    if (row->held == Hold::Live) liveOnlyLooks(ps);
    if (row->held == Hold::Drum) m_drumTap.forget();
    return true;
}

void ApcGrid::onLiveEngageToggle(ParamStore& ps) {
    interruptHolds(-1);
    if (m_shift) {
        m_keysMode = (m_keysMode == KeysMode::MultiKey) ? KeysMode::Normal : KeysMode::MultiKey;
        setParam(ps, GridParam::KeysMultimode, m_keysMode == KeysMode::MultiKey ? 1.0f : 0.0f);
        if (m_liveEngaged) {
            m_liveEngaged = false;
            setParam(ps, GridParam::PitchBend, 0.0f);
            setParam(ps, GridParam::PitchBendEngaged, 0.0f);
        }
        return;
    }
    if (m_keysMode == KeysMode::MultiKey) {
        m_keysMode = KeysMode::Normal;
        setParam(ps, GridParam::KeysMultimode, 0.0f);
    }
    m_liveEngaged = !m_liveEngaged;
    if (!m_liveEngaged) {
        setParam(ps, GridParam::PitchBend, 0.0f);
        setParam(ps, GridParam::PitchBendEngaged, 0.0f);
        for (int v = 0; v < kTransposeVoices; v++) {
            if (m_transposeVoiceNote[v] < 0) continue;
            m_transposeVoiceNote[v] = -1;
            ps.publishBySlot(slotsOf(ps).xposeGate(v), 0.0f);
        }
    }
}
void ApcGrid::onStopImmediate(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    interruptHolds(kApcBtnStopAll);
    m_landing.forget();
    endBuild();
    m_play.stopPattern();
    for (int lp = 0; lp < kLooperCount; lp++) {
        const bool stillOpen = m_looperRecording[lp] && m_looperFinishTargetPending[lp] <= 0.0f;
        if (stillOpen) applyRecPlayCycle(lp, now_ms, ps, link, audio);
        m_looperPauseOthersOnFinish[lp] = false;
        setLooper(ps, lp, LooperField::Play, 0.0f);
        m_looperPlaying[lp] = false;
    }
    updateLocalTransport(link);
}
void ApcGrid::dropLoops(unsigned, ParamStore& ps, AudioThread* audio, bool finishRecordings) {
    m_landing.forget();
    endBuild();
    for (int lp = 0; lp < kLooperCount; lp++) {
        bool wasRecording = m_looperRecording[lp];
        m_looperHeld[lp] = false;
        m_looperHoldErasable[lp] = false;
        m_looperPlaying[lp] = false;
        m_looperHasContent[lp] = false;
        m_looperWrapLenStaleAfterWipe[lp] = true;
        m_looperRecording[lp] = false;
        m_recordStartMs[lp] = 0;
        m_looperIsSidechainSource[lp] = false;
        setLooper(ps, lp, LooperField::SidechainSrc, 0.0f);
        setLooper(ps, lp, LooperField::Play, 0.0f);
        if (wasRecording && finishRecordings) {
            float widxNow = audio ? audio->snapshotTelemetryWithoutBeatMark().looperWriteIdx[lp] : 0.0f;
            pushLooperCommand(LooperCommand::Kind::Finish, lp, widxNow);
        }
        m_looperFinishTargetPending[lp] = 0.0f;
        m_looperPauseOthersOnFinish[lp] = false;
        ErasedLoop gone;
        takeOwnMoves(gone, lp);
    }
}

void ApcGrid::onClearAll(unsigned now_ms, bool held, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (!held) return;
    interruptHolds(kApcBtnPlay);
    if (m_shift) {
        undoNewestOrRunningTake(now_ms, ps, link, audio);
        return;
    }
    m_stoppedTogether = 0;
    m_stoppedPattern = false;
    forgetUndo(UndoKind::TakeFinished);
    keepClearedSet(ps);
    pushLooperCommand(LooperCommand::Kind::ClearAll, LooperCommand::kEveryLooper);
    takeLoopBalance(LoopBalance{});
    ps.resetToDefaults();
    m_shuffleMode = 0;
    applySustainLatch(ps);
    for (int c = 0; c < kApcInputRouteCount; c++) setParam(ps, inputRecordableParam(c), m_inputRecordable[c] ? 1.0f : 0.0f);
    setParam(ps, GridParam::FxBank, (float)m_activeBank);
    setParam(ps, GridParam::QuantAllBeats, m_quantAllBeats ? 1.0f : 0.0f);
    m_play.stopPattern();
    dropLoops(now_ms, ps, audio, false);
    m_thrownTake = {};
    m_automation.tellEveryHost();
    for (int lp = 0; lp < kLooperCount; lp++) tellLoopValues(lp, ps);
    m_presets.clearArrangements();
    m_masterLenSamples = 0;
    setParam(ps, GridParam::MasterLen, 0.0f);
    setParam(ps, GridParam::RecordedBpm, 0.0f);
    setParam(ps, GridParam::RecordedBeats, 0.0f);
    for (int v = 0; v < kTransposeVoices; v++) {
        if (m_transposeVoiceNote[v] < 0) continue;
        m_transposeVoiceNote[v] = -1;
        ps.publishBySlot(slotsOf(ps).xposeGate(v), 0.0f);
    }
    if (link) link->resetTempoAuthority();
    updateLocalTransport(link);
    forgetUndo(UndoKind::LoopErase);
    noteUndoable(UndoKind::ClearAll);
    refreshUndoAvailable();
}

void ApcGrid::keepClearedSet(ParamStore& ps) {
    ClearedSet& set = m_clearedSet;
    set.params.clear();
    ps.forEachKept([&](const std::string&, int slot) { set.params.emplace_back(slot, ps.getBySlot(slot)); });
    set.content = 0;
    set.playing = playingLooperMask();
    set.sidechain = 0;
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (m_looperHasContent[lp] && (!m_looperRecording[lp] || looperFinishing(lp))) set.content |= 1u << lp;
        if (m_looperIsSidechainSource[lp]) set.sidechain |= 1u << lp;
    }
    set.masterLen = m_masterLenSamples;
    set.bpm = getParam(ps, GridParam::RecordedBpm);
    set.shuffleMode = m_shuffleMode;
    set.effects = m_automation.takeEverything();
    set.loopMoves = m_loopMoves.takeAll();
    set.synthMoves = m_synthMoves.takeAll();
    set.patternRan = m_play.patternRuns();
    set.presets = m_presets;
    set.balance = m_balance;
}

void ApcGrid::restoreClearedSet(ParamStore& ps, LinkBridge* link) {
    const ClearedSet& set = m_clearedSet;
    const uint32_t kept = keptLoops().cleared.load(std::memory_order_acquire) & set.content;
    for (const auto& [slot, value] : set.params) ps.publishBySlot(slot, value);
    calmRunawayEchoes(ps);
    applySustainLatch(ps);
    for (int c = 0; c < kApcInputRouteCount; c++) setParam(ps, inputRecordableParam(c), m_inputRecordable[c] ? 1.0f : 0.0f);
    setParam(ps, GridParam::FxBank, (float)m_activeBank);
    setParam(ps, GridParam::QuantAllBeats, m_quantAllBeats ? 1.0f : 0.0f);
    m_shuffleMode = set.shuffleMode;
    m_automation.giveEverything(set.effects);
    m_loopMoves.giveAll(set.loopMoves);
    for (int lp = 0; lp < kLooperCount; lp++) tellLoopValues(lp, ps);
    for (int lp = 0; lp < kLooperCount; lp++) {
        const uint32_t bit = 1u << lp;
        const bool back = (kept & bit) != 0;
        m_looperHasContent[lp] = back;
        m_looperPlaying[lp] = back && (set.playing & bit);
        m_looperWrapLenStaleAfterWipe[lp] = !back;
        m_looperKeepsBias[lp] = back;
        m_looperIsSidechainSource[lp] = back && (set.sidechain & bit);
        setLooper(ps, lp, LooperField::Play, m_looperPlaying[lp] ? 1.0f : 0.0f);
        setLooper(ps, lp, LooperField::SidechainSrc, m_looperIsSidechainSource[lp] ? 1.0f : 0.0f);
    }
    takeLoopBalance(set.balance);
    m_presets.adoptArrangements(set.presets);
    for (int lp = 0; lp < kLooperCount; lp++) if (!(kept >> lp & 1u)) m_presets.forgetLooper(lp);
    if (kept) {
        m_synthMoves.giveAll(set.synthMoves);
        m_masterLenSamples = set.masterLen;
        if (link && set.bpm > 1.0f && getParam(ps, GridParam::MasterLooper) >= 0.0f) link->imposeTempo(set.bpm);
    } else {
        m_masterLenSamples = 0;
        setParam(ps, GridParam::MasterLen, 0.0f);
        setParam(ps, GridParam::RecordedBpm, 0.0f);
        setParam(ps, GridParam::RecordedBeats, 0.0f);
    }
    if (set.patternRan) m_play.resumePattern();
    pushLooperCommand(LooperCommand::Kind::Restore, LooperCommand::kEveryLooper);
    updateLocalTransport(link);
}

void ApcGrid::eraseLooper(int looper, ParamStore& ps) {
    ErasedLoop& e = m_erasedLoop;
    m_erasedLoopWasATake = false;
    e.looper = looper;
    e.playing = m_looperPlayingBeforePress[looper];
    e.sidechain = m_looperIsSidechainSource[looper];
    e.presetSlots = m_presets.slotsHolding(looper);
    e.masterLen = getParam(ps, GridParam::MasterLen);
    e.bpm = getParam(ps, GridParam::RecordedBpm);
    e.beats = getParam(ps, GridParam::RecordedBeats);
    e.masterLooper = getParam(ps, GridParam::MasterLooper);
    pushLooperCommand(LooperCommand::Kind::Erase, looper);
    takeOwnMoves(e, looper);
    m_automation.tellHost(looper);
    tellLoopValues(looper, ps);
    m_looperFinishTargetPending[looper] = 0.0f;
    m_looperPauseOthersOnFinish[looper] = false;
    m_looperHasContent[looper] = false;
    m_looperWrapLenStaleAfterWipe[looper] = true;
    m_looperPlaying[looper] = false;
    setLooper(ps, looper, LooperField::Play, 0.0f);
    forgetLooperFromPresets(looper);
    m_looperIsSidechainSource[looper] = false;
    setLooper(ps, looper, LooperField::SidechainSrc, 0.0f);
    e.emptiedTheSet = true;
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp]) e.emptiedTheSet = false;
    noteUndoable(UndoKind::LoopErase);
}

bool ApcGrid::isStillKept(const ErasedLoop& e) {
    return e.looper >= 0 && (keptLoops().erased.load(std::memory_order_acquire) >> e.looper & 1u);
}

void ApcGrid::restoreLoop(const ErasedLoop& e, ParamStore& ps, LinkBridge* link) {
    const int lp = e.looper;
    if (m_masterLenSamples == 0 && e.masterLen > 0.0f) {
        m_masterLenSamples = (long)e.masterLen;
        setParam(ps, GridParam::RecordedBpm, e.bpm);
        setParam(ps, GridParam::RecordedBeats, e.beats);
        setParam(ps, GridParam::MasterLooper, e.masterLooper);
        setParam(ps, GridParam::MasterLen, e.masterLen);
        if (link && e.bpm > 1.0f && e.masterLooper >= 0.0f) link->imposeTempo(e.bpm);
    }
    m_looperHasContent[lp] = true;
    m_looperWrapLenStaleAfterWipe[lp] = false;
    m_looperPlaying[lp] = e.playing;
    setLooper(ps, lp, LooperField::Play, e.playing ? 1.0f : 0.0f);
    m_looperIsSidechainSource[lp] = e.sidechain;
    setLooper(ps, lp, LooperField::SidechainSrc, e.sidechain ? 1.0f : 0.0f);
    m_presets.restoreLooper(lp, e.presetSlots);
    m_automation.giveLoop(lp, e.effects);
    m_loopMoves.giveHost(lp, e.values);
    m_synthMoves.takeUp(e.synthMoves);
    tellLoopValues(lp, ps);
    pushLooperCommand(LooperCommand::Kind::Restore, lp);
    updateLocalTransport(link);
}

void ApcGrid::expireLoopUndoOnArm(int looper) {
    if (m_undoSerial[(int)UndoKind::ClearAll]) {
        pushLooperCommand(LooperCommand::Kind::Forget, LooperCommand::kEveryLooper);
        forgetUndo(UndoKind::ClearAll);
    }
    if (m_thrownTake.looper >= 0 && (isEmptyBeside(looper) || m_thrownTake.looper == looper)) {
        pushLooperCommand(LooperCommand::Kind::Forget, m_thrownTake.looper);
        m_thrownTake = {};
    }
    if (m_undoSerial[(int)UndoKind::LoopErase] && (m_erasedLoop.emptiedTheSet || m_erasedLoop.looper == looper)) {
        pushLooperCommand(LooperCommand::Kind::Forget, m_erasedLoop.looper);
        forgetUndo(UndoKind::LoopErase);
    }
}

void ApcGrid::keepPresetSlot(int slot, const PresetButtons::Slot& before, bool overwritten, Sampler* sampler) {
    expirePresetUndo(sampler, true);
    ClearedPreset& k = m_clearedPreset;
    k.slot = slot;
    k.overwritten = overwritten;
    k.before = before;
    k.sound = m_stateSound[slot];
    k.owesStateClear = !overwritten && before.hasState;
    k.owesPresetClear = !overwritten && (before.drum >= 0 || before.pendingDrum >= 0);
    if (!overwritten) {
        m_clearedPresetPattern[0] = m_play.statePattern(slot);
        m_play.clearState(slot);
    }
    noteUndoable(UndoKind::PresetSlot);
}

void ApcGrid::expirePresetUndo(Sampler* sampler, bool sendDeferredClears) {
    ClearedPreset& k = m_clearedPreset;
    if (k.slot < 0) return;
    const int p = k.slot;
    if (sendDeferredClears && k.owesStateClear && !m_presets.hasState(p) && p != m_drumUndoSlot)
        pushSamplerEvent(sampler, Sampler::EV_STATE_CLEAR, p);
    if (sendDeferredClears && k.owesPresetClear && m_presets.drum(p) < 0 && m_presets.pendingDrum(p) < 0)
        pushSamplerEvent(sampler, Sampler::EV_PRESET_CLEAR, p);
    k.slot = -1;
    forgetUndo(UndoKind::PresetSlot);
}

bool ApcGrid::presetSlotRestorable() const {
    const ClearedPreset& k = m_clearedPreset;
    if (k.slot < 0 || m_presets.pendingDrum(k.slot) >= 0) return false;
    if (!k.overwritten) return m_presets.slotEmpty(k.slot);
    return m_presets.hasState(k.slot) == k.before.hasState;
}

void ApcGrid::restorePresetSlot(Sampler* sampler) {
    ClearedPreset& k = m_clearedPreset;
    const int p = k.slot;
    if (k.overwritten && m_presets.drum(p) >= 0 && k.before.drum < 0) pushSamplerEvent(sampler, Sampler::EV_PRESET_CLEAR, p);
    m_presets.putBack(p, k.before);
    m_stateSound[p] = k.sound;
    if (!k.overwritten) m_play.setStatePattern(p, m_clearedPresetPattern[0]);
    k.slot = -1;
}

int ApcGrid::freeStateSlotForUndo() const {
    for (int row = kApcRows - 1; row >= 0; row--) {
        const int p = gridPresetIndex(row, 0);
        if (p < 0 || m_presets.hasState(p) || p == m_clearedPreset.slot) continue;
        return p;
    }
    return -1;
}

void ApcGrid::clearDrumsKeepingUndo(Sampler* sampler) {
    if (!sampler) return;
    expireDrumUndo(sampler);
    const int slot = freeStateSlotForUndo();
    if (slot >= 0) {
        pushSamplerEvent(sampler, Sampler::EV_STATE_STORE, slot);
        m_drumUndoSlot = slot;
        noteUndoable(UndoKind::DrumClear);
    }
    pushSamplerEvent(sampler, Sampler::EV_CLEAR_DRUMS, 0);
}

void ApcGrid::expireDrumUndo(Sampler* sampler) {
    if (m_drumUndoSlot < 0) return;
    if (!m_presets.hasState(m_drumUndoSlot)) pushSamplerEvent(sampler, Sampler::EV_STATE_CLEAR, m_drumUndoSlot);
    m_drumUndoSlot = -1;
    forgetUndo(UndoKind::DrumClear);
}

void ApcGrid::forgetUndoForLoad() {
    if (m_undoSerial[(int)UndoKind::ClearAll] || m_undoSerial[(int)UndoKind::LoopErase] || m_thrownTake.looper >= 0)
        pushLooperCommand(LooperCommand::Kind::Forget, LooperCommand::kEveryLooper);
    m_thrownTake = {};
    forgetUndo(UndoKind::ClearAll);
    forgetUndo(UndoKind::LoopErase);
    forgetUndo(UndoKind::TakeFinished);
    forgetUndo(UndoKind::PatternClear);
    m_play.forgetClearedPattern();
    m_loopMoves.forgetUndo();
    m_synthMoves.forgetUndo();
    m_clearedPreset.slot = -1;
    forgetUndo(UndoKind::PresetSlot);
    m_drumUndoSlot = -1;
    forgetUndo(UndoKind::DrumClear);
}

bool ApcGrid::undoValid(UndoKind kind) const {
    if (!m_undoSerial[(int)kind]) return false;
    switch (kind) {
        case UndoKind::ClearAll: return true;
        case UndoKind::LoopErase:
            return canComeBack(m_erasedLoop);
        case UndoKind::PatternClear: return m_play.hasClearedPattern();
        case UndoKind::PresetSlot: return presetSlotRestorable();
        case UndoKind::PerformanceDelete: {
            PerformanceStore* const store = AudioThread::performances();
            return store && store->canRestoreRemoved();
        }
        case UndoKind::DrumClear: return m_drumUndoSlot >= 0;
        case UndoKind::DialsToBase: return true;
        case UndoKind::SynthSound: return m_synth != nullptr;
        case UndoKind::TakeFinished: return m_finishedTake >= 0 && m_looperHasContent[m_finishedTake];
        case UndoKind::SynthMove: return m_synthMoves.canUndo();
        case UndoKind::EffectMove: return m_automation.canUndo();
        case UndoKind::LoopMove: return m_loopMoves.canUndo();
    }
    return false;
}

void ApcGrid::refreshUndoAvailable() {
    m_undoAvailable = false;
    m_padsToBringBack = (m_erasedLoopWasATake && undoValid(UndoKind::LoopErase) ? 1u << m_erasedLoop.looper : 0u) | (canComeBack(m_thrownTake) ? 1u << m_thrownTake.looper : 0u);
    m_undoAvailable = takeRuns() || newestUndoKind(true, false) >= 0;
}

int ApcGrid::newestUndoKind(bool withTakes, bool withThrownTakes) const {
    int newest = -1;
    for (int k = 0; k < kUndoKinds; k++)
        if ((withTakes || (UndoKind)k != UndoKind::TakeFinished) && (withThrownTakes || (UndoKind)k != UndoKind::LoopErase || !m_erasedLoopWasATake) && undoValid((UndoKind)k) && (newest < 0 || m_undoSerial[k] > m_undoSerial[newest])) newest = k;
    return newest;
}

ApcGrid::Undoable ApcGrid::newestUndo(bool withTakes) const {
    const int newest = newestUndoKind(withTakes);
    return newest < 0 ? Undoable::Nothing : newest == (int)UndoKind::TakeFinished ? Undoable::Take : newest == (int)UndoKind::LoopErase ? Undoable::LoopErase : newest == (int)UndoKind::ClearAll ? Undoable::ClearAll : Undoable::Other;
}

ApcGrid::EraseHold ApcGrid::eraseHold(unsigned now_ms) const {
    for (int looper = 0; looper < kLooperCount; looper++)
        if (m_looperHeld[looper] && m_looperHoldErasable[looper]) return { looper, now_ms - m_looperHoldStart[looper], m_looperHoldEraseMs[looper] };
    return {};
}

void ApcGrid::undoTake(ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    const int looper = m_finishedTake;
    if (m_looperRecording[looper]) throwTake(looper, 0, ps, link, audio);
    else {
        m_looperPlayingBeforePress[looper] = m_looperPlaying[looper];
        eraseLooper(looper, ps);
        m_erasedLoopWasATake = true;
    }
    updateLocalTransport(link);
}

void ApcGrid::undoPad(int note, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    const auto isThisPad = [note](int looper) { return looper >= 0 && kApcLooperNote(looper) == note; };
    if (canComeBack(m_thrownTake) && isThisPad(m_thrownTake.looper)) {
        restoreLoop(m_thrownTake, ps, link);
        m_finishedTake = m_thrownTake.looper;
        noteUndoable(UndoKind::TakeFinished);
        m_thrownTake = {};
    } else if (undoValid(UndoKind::LoopErase) && isThisPad(m_erasedLoop.looper)) {
        forgetUndo(UndoKind::LoopErase);
        restoreLoop(m_erasedLoop, ps, link);
    } else if (undoValid(UndoKind::TakeFinished) && isThisPad(m_finishedTake)) {
        forgetUndo(UndoKind::TakeFinished);
        undoTake(ps, link, audio);
    }
    refreshUndoAvailable();
}

bool ApcGrid::takeRuns() const {
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperRecording[lp] && !looperFinishing(lp)) return true;
    return false;
}

void ApcGrid::undoNewestOrRunningTake(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (takeRuns()) dropRunningTake(now_ms, ps, link, audio);
    else undoNewest(false, ps, link, audio);
    refreshUndoAvailable();
}

void ApcGrid::undoNewest(bool withThrownTakes, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    const int newest = newestUndoKind(true, withThrownTakes);
    if (newest < 0) return;
    const UndoKind kind = (UndoKind)newest;
    forgetUndo(kind);
    Sampler* const sampler = audio ? audio->sampler() : nullptr;
    switch (kind) {
        case UndoKind::ClearAll: restoreClearedSet(ps, link); break;
        case UndoKind::LoopErase: restoreLoop(m_erasedLoop, ps, link); break;
        case UndoKind::DialsToBase:
            for (int bank = 0; bank < kDialBanks; bank++)
                for (int dial = 0; dial < kFxKnobCount; dial++)
                    if (m_dialsBefore[bank][dial].known) {
                        setBankDial((SoundBank)bank, dial, m_dialsBefore[bank][dial].value, ps, sampler, audio ? audio->homeFx() : nullptr);
                    }
            if (m_synthMovesBeforeBase) m_synthMoves.giveAll(*std::exchange(m_synthMovesBeforeBase, std::nullopt));
            restoreKeysAndInputs(ps);
            if (m_effectsBeforeBase) m_automation.giveEverything(*std::exchange(m_effectsBeforeBase, std::nullopt));
            break;
        case UndoKind::EffectMove: m_automation.undo(); break;
        case UndoKind::LoopMove: m_loopMoves.undo([&](int looper, int v, float now) { applyLoopValue(looper, (LoopValue)v, now, ps); }); break;
        case UndoKind::SynthMove:
            m_synthMoves.undo([&](int, int move, float now) { if (m_synth) m_synth->setDial(move / kFxKnobCount, move % kFxKnobCount, now); });
            break;
        case UndoKind::TakeFinished: undoTake(ps, link, audio); break;
        case UndoKind::SynthSound: m_synth->recallPatch(m_synthBefore); break;
        case UndoKind::PatternClear: m_play.restoreClearedPattern(); break;
        case UndoKind::PresetSlot: restorePresetSlot(sampler); break;
        case UndoKind::PerformanceDelete:
            if (PerformanceStore* const store = AudioThread::performances()) store->restoreRemoved();
            break;
        case UndoKind::DrumClear:
            pushSamplerEvent(sampler, Sampler::EV_STATE_APPLY, m_drumUndoSlot);
            pushSamplerEvent(sampler, Sampler::EV_STATE_CLEAR, m_drumUndoSlot);
            m_drumUndoSlot = -1;
            break;
    }
    fprintf(stderr, "[undo] restored the newest %s\n",
            kind == UndoKind::ClearAll ? "clear all" : kind == UndoKind::LoopErase ? "loop erase" : kind == UndoKind::PatternClear ? "pattern clear"
            : kind == UndoKind::PresetSlot ? "arrangement button change" : kind == UndoKind::PerformanceDelete ? "performance delete" : kind == UndoKind::DialsToBase ? "dials" : kind == UndoKind::TakeFinished ? "state before the take" : kind == UndoKind::SynthSound ? "synth sound" : kind == UndoKind::SynthMove || kind == UndoKind::EffectMove || kind == UndoKind::LoopMove ? "move" : "drum clear");
}

int ApcGrid::allocateTransposeVoice(int note) {
    for (int v = 0; v < kTransposeVoices; v++)
        if (m_transposeVoiceNote[v] == note) return v;
    for (int v = 0; v < kTransposeVoices; v++) {
        if (m_transposeVoiceNote[v] >= 0) continue;
        m_transposeVoiceNote[v] = note;
        m_transposeVoiceOrder[v] = ++m_transposeVoiceCounter;
        return v;
    }
    int oldest = 0;
    for (int v = 1; v < kTransposeVoices; v++)
        if (m_transposeVoiceOrder[v] < m_transposeVoiceOrder[oldest]) oldest = v;
    m_transposeVoiceNote[oldest] = note;
    m_transposeVoiceOrder[oldest] = ++m_transposeVoiceCounter;
    return oldest;
}
void ApcGrid::releaseTransposeVoice(int note, ParamStore& ps) {
    for (int v = 0; v < kTransposeVoices; v++) {
        if (m_transposeVoiceNote[v] != note) continue;
        m_transposeVoiceNote[v] = -1;
        ps.publishBySlot(slotsOf(ps).xposeGate(v), 0.0f);
        return;
    }
}
void ApcGrid::playMoment(int key, bool down, ParamStore& ps, Lv2Host* homeFx) {
    if (key < 0 || key >= kMomentKeys) return;
    static constexpr int kWhite[kMomentKeys] = { 0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6 };
    static constexpr int kBlack[kMomentKeys] = { -1, 0, -1, 1, -1, -1, 2, -1, 3, -1, 4, -1 };
    if (down) {
        interruptHolds(-1);
        m_holdWasUsed = true;
    }
    if (kWhite[key] >= 0) onEffectKey(kWhite[key], down, ps, homeFx, kMomentHolds);
    else if (down) onMicrorepeatOn(kApcBtnMicrorepeatFirst + kBlack[key], ps, kMomentHolds);
    else onMicrorepeatOff(kApcBtnMicrorepeatFirst + kBlack[key], ps, kMomentHolds);
}

ApcGrid::PadHold ApcGrid::padHoldFrom(unsigned now_ms) const {
    return { m_faderSource, now_ms, m_drummedAtMs && now_ms - *m_drummedAtMs < kStillDrummingMs };
}

bool ApcGrid::lendsKeysTo(const PadHold& hold, unsigned now_ms) const {
    const bool ofTheHeldController = m_faderSource == hold.source || m_firstMomentKey[(size_t)hold.source] == kNoMomentKeys;
    const bool stillDrumming = hold.drumsComeFirst && now_ms - hold.sinceMs < kDrumsComeFirstMs;
    return ofTheHeldController && !stillDrumming && !m_shift && !m_drumRecordMode;
}

MidiMsg ApcGrid::whatTheKeyMeans(const MidiMsg& pressed, unsigned now_ms) {
    const int note = pressed.d1, first = m_firstMomentKey[(size_t)m_faderSource];
    if (m_followsMap || first == kNoMomentKeys || note < first || note >= first + kMomentKeys) return pressed;
    if (stationIsHeld() && lendsKeysTo(m_stationHold, now_ms)) return { pressed.type, kMomentChannel, (uint8_t)(note - first), pressed.d2 };
    if (m_harmonyHold.held && !stationIsHeld() && lendsKeysTo(m_parametersHold, now_ms)) return { pressed.type, kHarmonyChannel, pressed.d1, pressed.d2 };
    m_drummedAtMs = now_ms;
    return pressed;
}

SoundingNotes ApcGrid::notesOfKey(int key, const Sampler* sampler) const {
    SoundingNotes played;
    played.note[0] = (uint8_t)key;
    played.count = 1;
    const int first = m_firstMomentKey[(size_t)m_faderSource];
    const auto isDrum = [&](int note) { return sampler && sampler->drumLoaded(Sampler::keyIndex(note)); };
    const bool drumsCanSound = !m_synthSounds || (!m_synthEngaged && m_play.mode() != PlayMode::Free);
    if (!m_harmony.isOn() || m_followsMap || first == kNoMomentKeys || key < first + kMomentKeys || (drumsCanSound && isDrum(key))) return played;
    const SoundingNotes wanted = m_harmony.notesOf(key);
    SoundingNotes pitched;
    for (int n = 0; n < wanted.count; n++)
        if (!drumsCanSound || !isDrum(wanted.note[(size_t)n])) pitched.note[(size_t)pitched.count++] = wanted.note[(size_t)n];
    return pitched.count > 0 ? pitched : played;
}

ApcGrid::KeyRoute ApcGrid::soundKey(int key, int vel, Sampler* sampler) {
    silenceKey(key, sampler);
    const SoundingNotes notes = notesOfKey(key, sampler);
    m_notesOfKey[(size_t)key] = notes;
    KeyRoute route = m_synthSounds ? KeyRoute::Synth : KeyRoute::Sampler;
    for (int n = 0; n < notes.count; n++) {
        const int note = notes.note[(size_t)n];
        if (m_keysOnNote[(size_t)note]++ > 0) endNote(note, sampler);
        m_noteOnSynth.set((size_t)note, m_synthSounds);
        if (!m_followsMap && m_play.keyDown(note, vel, true)) route = KeyRoute::Pattern;
        else if (m_synthSounds) m_synth->noteOn(note, vel);
        else sampler->pushEvent(Sampler::EV_NOTE_ON, note, vel);
    }
    return route;
}

void ApcGrid::silenceKey(int key, Sampler* sampler) {
    SoundingNotes& notes = m_notesOfKey[(size_t)key];
    for (int n = 0; n < notes.count; n++) {
        const int note = notes.note[(size_t)n];
        if (--m_keysOnNote[(size_t)note] == 0) endNote(note, sampler);
    }
    notes.count = 0;
}

void ApcGrid::endNote(int note, Sampler* sampler) {
    if (m_play.keyUp(note)) return;
    if (!m_noteOnSynth.test((size_t)note)) {
        if (sampler) sampler->pushEvent(Sampler::EV_NOTE_OFF, note, 0);
    } else if (m_synth) m_synth->noteOff(note);
}

void ApcGrid::onKeybedNoteOn(int note, int vel, ParamStore& ps, Sampler* sampler) {
    m_modeVisit.played = m_modeVisit.held;
    if (!m_followsMap) noteDrumKeyDown(Sampler::keyIndex(note));
    KeyRoute& route = m_keyRoute[note & 127];
    m_synthSounds = keyGoesToSynth(note, sampler);
    if (m_synthSounds) {
        takesHear(kHoldsKeys);
        route = soundKey(note & 127, vel, sampler);
        return;
    }
    if (m_followsMap && !m_liveEngaged && m_keysMode != KeysMode::MultiKey) return;
    if (sampler && !m_followsMap) {
        int keyIdx = Sampler::keyIndex(note);
        if (m_drumRecordMode) {
            m_drumTap.forget();
            expireDrumUndo(sampler);
            route = KeyRoute::DrumRecord;
            if (keyIdx >= 0) sampler->pushEvent(Sampler::EV_REC_START, keyIdx, 0);
            return;
        }
        if (sampler->playsNote(note)) {
            takesHear(keyIdx >= 0 && sampler->drumLoaded(keyIdx) ? kHoldsDrums : kHoldsKeys);
            route = soundKey(note & 127, vel, sampler);
            return;
        }
    }
    if (m_keysMode != KeysMode::MultiKey) {
        m_liveEngaged = true;
    }
    int v = allocateTransposeVoice(note);
    GridParamSlots& slots = slotsOf(ps);
    ps.publishBySlot(slots.xposeNote(v), (float)note);
    ps.publishBySlot(slots.xposeGate(v), 1.0f);
    route = KeyRoute::Transpose;
}
void ApcGrid::onKeybedNoteOff(int note, ParamStore& ps, Sampler* sampler) {
    noteDrumKeyUp(Sampler::keyIndex(note));
    const KeyRoute route = m_keyRoute[note & 127];
    m_keyRoute[note & 127] = KeyRoute::None;
    switch (route) {
        case KeyRoute::Pattern:
        case KeyRoute::Synth:
        case KeyRoute::Sampler:
            silenceKey(note & 127, sampler);
            return;
        case KeyRoute::DrumRecord:
            if (sampler && Sampler::keyIndex(note) >= 0) sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
            return;
        case KeyRoute::None:
            if (m_play.keyUp(note)) return;
            if (m_synth) m_synth->noteOff(note);
            break;
        case KeyRoute::Transpose:
            break;
    }
    if (sampler) sampler->pushEvent(Sampler::EV_NOTE_OFF, note, 0);
    releaseTransposeVoice(note, ps);
}
void ApcGrid::onSamplerBtn65Press(Sampler* sampler) {
    interruptHolds(-1);
    expireDrumUndo(sampler);
    if (sampler) sampler->pushEvent(Sampler::EV_REC_START, -1, 0);
}
void ApcGrid::onSamplerBtn65Release(Sampler* sampler) {
    if (sampler) sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
}
void ApcGrid::onKeysTakeOnTrial(Sampler* sampler) {
    interruptHolds(-1);
    if (sampler) sampler->pushEvent(Sampler::EV_KEYS_TRIAL, 0, 0);
}
void ApcGrid::onKeysTakeKept(Sampler* sampler) {
    expireDrumUndo(sampler);
    if (sampler) sampler->pushEvent(Sampler::EV_KEYS_KEEP, 0, 0);
}
void ApcGrid::onSamplerBtn66Press(unsigned now_ms, Sampler* sampler) {
    interruptHolds(-1);
    m_drumRecordMode = true;
    if (!m_followsMap) holdMomentary(Hold::Drum);
    m_drumTap.press(now_ms);
    if (m_drumTap.due(now_ms)) clearDrumsKeepingUndo(sampler);
}
void ApcGrid::onSamplerBtn66Release(unsigned now_ms, Sampler* sampler) {
    m_drumRecordMode = false;
    m_momentary.letGo(Hold::Drum, now_ms);
    if (sampler) sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
}

void ApcGrid::onSpeedButton(int note, bool down, unsigned now_ms) {
    const Hold held = note == kApcBtnHalfSpeed ? Hold::Half : Hold::Double;
    if (!down) m_momentary.letGo(held, now_ms);
    else if (!m_followsMap) holdMomentary(held);
}

void ApcGrid::onRepeatButton(int note, bool down, unsigned now_ms, ParamStore& ps) {
    if (down) {
        onMicrorepeatOn(note, ps);
        if (!m_followsMap) holdMomentary(Hold::Repeat);
        return;
    }
    onMicrorepeatOff(note, ps);
    if (std::none_of(std::begin(m_repeatHolders), std::end(m_repeatHolders), [](const auto& holders) { return holders.test((size_t)kOwnButtonHolds); })) m_momentary.letGo(Hold::Repeat, now_ms);
}

void ApcGrid::onMicrorepeatOn(int note, ParamStore& ps, int holder) {
    interruptHolds(-1);
    static const uint8_t div[5] = {1, 2, 4, 8, 16};
    if (note < 82 || note > 86) return;
    m_repeatHolders[note - 82].set((size_t)holder);
    m_microRepeatDiv = div[note - 82];
    setParam(ps, GridParam::MicrorepeatDiv, (float)m_microRepeatDiv);
}
void ApcGrid::onMicrorepeatOff(int note, ParamStore& ps, int holder) {
    static const uint8_t div[5] = {1, 2, 4, 8, 16};
    if (note < 82 || note > 86) return;
    m_repeatHolders[note - 82].reset((size_t)holder);
    if (m_repeatHolders[note - 82].any()) return;
    if (m_microRepeatDiv == div[note - 82]) {
        m_microRepeatDiv = 0;
        setParam(ps, GridParam::MicrorepeatDiv, 0.0f);
    }
}

void ApcGrid::onSustainPedal(bool down, ParamStore& ps, Sampler* sampler) {
    if (down) {
        if (m_shift) {
            m_sustainLatched = !m_sustainLatched;
            storeSustainLatch(m_sustainLatched);
            fprintf(stderr, "[sustain] latch %s\n", m_sustainLatched ? "on" : "off");
        } else {
            m_sustainHeld = true;
            if (m_synth) m_synth->sustain(true);
            if (sampler) sampler->pushEvent(Sampler::EV_SUSTAIN, 1, 0);
        }
    } else {
        m_sustainHeld = false;
        if (m_synth) m_synth->sustain(false);
        if (sampler) sampler->pushEvent(Sampler::EV_SUSTAIN, 0, 0);
    }
    applySustainLatch(ps);
}

void ApcGrid::applySustainLatch(ParamStore& ps) {
    setParam(ps, GridParam::Sustain, (m_sustainHeld || m_sustainLatched) ? 1.0f : 0.0f);
    setParam(ps, GridParam::SustainLatch, m_sustainLatched ? 1.0f : 0.0f);
}

void ApcGrid::onShiftPress(ParamStore& ps) {
    interruptHolds(-1, true);
    refreshUndoAvailable();
    m_shift = true;
    if (PerformanceStore* const store = AudioThread::performances()) store->refreshList();
    if (!m_automation.isHeld()) setParam(ps, GridParam::MonitorFold, 1.0f);
}
void ApcGrid::onShiftRelease(ParamStore& ps) {
    m_performanceButtons.cancelHold();
    m_dubHeldSince.reset();
    m_shift = false;
    m_shiftUsedForSynthLayer = false;
    setParam(ps, GridParam::MonitorFold, 0.0f);
}

float ApcGrid::formantDial(ParamStore& ps) {
    const float octaves = getParam(ps, GridParam::Formant);
    return octaves == formantAtDial(m_formantDial) ? m_formantDial : dialAtFormant(octaves);
}

float ApcGrid::loopVolume(int looper, const ParamStore& ps) const {
    char name[24];
    snprintf(name, sizeof name, "looper%d/vol", looper);
    return ps.getBySlot(ps.getSlot(name), 1.0f);
}

void ApcGrid::onSlopeFader(uint8_t data2, ParamStore& ps) {
    if (!m_faderPlaces[(size_t)m_faderSource].firstMoveIsOnlyAPlace) {
        setParam(ps, GridParam::LpSlope, (float)data2 / 127.0f);
        return;
    }
    int& place = m_faderPlaces[m_faderSource].slope;
    const int last = place, now = finePlace(data2);
    place = now;
    if (!faderWasFollowed(last, now)) return;
    setParam(ps, GridParam::LpSlope, faderTakeover(std::clamp(getParam(ps, GridParam::LpSlope), 0.0f, 1.0f), last, now));
}

void ApcGrid::onTouchedLoopVolume(uint8_t data2, ParamStore& ps) {
    int& place = m_faderPlaces[m_faderSource].touchedLoop;
    const int last = place, looper = m_touchedLooper, now = finePlace(data2);
    place = now;
    if (!faderWasFollowed(last, now) || looper < 0 || !m_looperHasContent[looper]) return;
    turnLoopValue(looper, LoopValue::Level, faderTakeover(loopVolume(looper, ps), last, now), ps);
}

void ApcGrid::adoptLoopVolumes(ParamStore& ps) {
    float loudest = 0.0f;
    bool anyLoop = false;
    for (int looper = 0; looper < kLooperCount; looper++) {
        if (!mayBeHeard(looper)) continue;
        anyLoop = true;
        loudest = std::max(loudest, loopVolume(looper, ps));
    }
    if (!anyLoop) return;
    m_balance.allLoops = loudest;
    for (int looper = 0; looper < kLooperCount; looper++)
        m_balance.ride[(size_t)looper] = LoopRide::inBalance(mayBeHeard(looper) && loudest > 0.0f ? loopVolume(looper, ps) / loudest : 1.0f);
}

void ApcGrid::takeLoopBalance(const LoopBalance& balance) {
    m_balance = balance.known() ? balance : LoopBalance{};
    liveLoopBalance().write(m_balance);
}

void ApcGrid::onAllLoopsVolume(uint8_t data2, ParamStore& ps) {
    int& place = m_faderPlaces[m_faderSource].allLoops;
    const int last = place, here = finePlace(data2);
    place = here;
    if (!faderWasFollowed(last, here)) return;
    if (!m_balance.known()) adoptLoopVolumes(ps);
    if (!m_balance.known()) return;
    const float before = m_balance.allLoops;
    const float now = m_balance.allLoops = faderTakeover(before, last, here);
    for (int looper = 0; looper < kLooperCount; looper++) {
        const bool mayComeBack = (m_undoSerial[(int)UndoKind::LoopErase] && m_erasedLoop.looper == looper) || m_thrownTake.looper == looper;
        if (!mayBeHeard(looper) && !mayComeBack) continue;
        if (m_loopMoves.repeats(looper, (int)LoopValue::Level)) {
            applyLoopValue(looper, LoopValue::Level, m_loopMoves.value(looper, (int)LoopValue::Level), ps);
            continue;
        }
        LoopRide& ride = m_balance.ride[(size_t)looper];
        const float was = loopVolume(looper, ps);
        const bool movedAlone = std::fabs(was - ride.volumeWith(before)) > 1e-4f;
        if (movedAlone) ride = was <= before ? LoopRide::inBalance(before > 0.0f ? was / before : 1.0f) : LoopRide::louderThanTheRest(was, before);
        ride.joinAbove(now);
        setLoopVolume(looper, ride.volumeWith(now), ps);
    }
    liveLoopBalance().write(m_balance);
}

void ApcGrid::applyFormantDial(float v01, ParamStore& ps) {
    bool anyTransposeVoiceHeld = false;
    for (int v = 0; v < kTransposeVoices; v++) {
        if (m_transposeVoiceNote[v] >= 0) { anyTransposeVoiceHeld = true; break; }
    }
    if (!m_liveEngaged && m_keysMode != KeysMode::MultiKey && !anyTransposeVoiceHeld) return;
    m_formantDial = v01;
    setParam(ps, GridParam::Formant, formantAtDial(v01));
}

static const FxKnobTarget kDubTargets[kFxKnobCount] = {
    { FxKnobKind::FaustZone, "fx/reverb", 2.0f },
    { FxKnobKind::FaustZone, "fx/delay"  },
    { FxKnobKind::FaustZone, "fx/time"   },
    { FxKnobKind::FaustZone, "fx/hp"     },
    { FxKnobKind::FaustZone, "fx/lpres"  },
    { FxKnobKind::FaustZone, "fx/lp"     },
    { FxKnobKind::Semitones, "fx/pitch"  },
    { FxKnobKind::Unused, nullptr },
};
static const FxKnobTarget kDubShiftTargets[kFxKnobCount] = {
    { FxKnobKind::FaustZone, "fx/dubgate/amt"     },
    { FxKnobKind::FaustZone, "fx/dubgate/pattern" },
    { FxKnobKind::FaustZone, "fx/dublfo/rate"     },
    { FxKnobKind::FaustZone, "fx/dublfo/depth"    },
    { FxKnobKind::FaustZone, "fx/dublfo/shape"    },
    { FxKnobKind::FaustZone, "fx/dublfo/target"   },
    { FxKnobKind::FaustZone, "fx/dublfo/phase"    },
    { FxKnobKind::FaustZone, "fx/lpslope"         },
};
static const FxKnobTarget kBuildTargets[kFxKnobCount] = {
    { FxKnobKind::Lv2Control, "build/reverb" },
    { FxKnobKind::Lv2Control, "build/roll"   },
    { FxKnobKind::Lv2Control, "build/time"   },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Lv2Control, "build/gate"   },
    { FxKnobKind::Lv2Control, "build/pump"   },
};
static const FxKnobTarget kBuildHoldTargets[kFxKnobCount] = {
    { FxKnobKind::Lv2Control, "build/tail"      },
    { FxKnobKind::Lv2Control, "build/rise"      },
    { FxKnobKind::Lv2Control, "build/gaterate"  },
    { FxKnobKind::Lv2Control, "build/noise"     },
    { FxKnobKind::Lv2Control, "build/tone"      },
    { FxKnobKind::Lv2Control, "build/drive"     },
    { FxKnobKind::Lv2Control, "build/gateshape" },
    { FxKnobKind::Lv2Control, "build/pumpshape" },
};
static const FxKnobTarget kSamplerTargets[kFxKnobCount] = {
    { FxKnobKind::SamplerFilterAttackMs,  nullptr },
    { FxKnobKind::SamplerFilterDecayMs,   nullptr },
    { FxKnobKind::SamplerFilterSustain,   nullptr },
    { FxKnobKind::SamplerFilterReleaseMs, nullptr },
    { FxKnobKind::SamplerAttackMs,        nullptr },
    { FxKnobKind::SamplerAmpDecayMs,      nullptr },
    { FxKnobKind::SamplerAmpSustain,      nullptr },
    { FxKnobKind::SamplerReleaseMs,       nullptr },
};
static const FxKnobTarget kCloudTargets[kFxKnobCount] = {
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Lv2Control, "cloud/blend"   },
    { FxKnobKind::Lv2Control, "cloud/time"    },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Lv2Control, "cloud/pitch"   },
    { FxKnobKind::Lv2Control, "cloud/shimmer" },
};
static const FxKnobTarget kCloudHoldTargets[kFxKnobCount] = {
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Lv2Control, "cloud/feed"    },
    { FxKnobKind::Lv2Control, "cloud/density" },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::Lv2Control, "cloud/scatter" },
    { FxKnobKind::Lv2Control, "cloud/reverse" },
    { FxKnobKind::Lv2Control, "cloud/spray"   },
    { FxKnobKind::Lv2Control, "cloud/scale"   },
};

static const FxKnobTarget kMixTargets[kFxKnobCount] = {
    { FxKnobKind::FaustZone, "fx/tail"     },
    { FxKnobKind::FaustZone, kFeedbackName },
    { FxKnobKind::FaustZone, "fx/modrate"  },
    { FxKnobKind::FaustZone, "fx/tone"     },
    { FxKnobKind::FaustZone, "fx/swirl"    },
    { FxKnobKind::Unused, nullptr },
    { FxKnobKind::FaustZone, "fx/warble"   },
    { FxKnobKind::FaustZone, "mix/filter"  },
};
constexpr SoundBank kMixBank = (SoundBank)(ApcGrid::kDialBanks - 1);
constexpr int kMixFeedbackDial = 1;
constexpr int kMixFilterDial = 7;
constexpr int kDelayDial = 1;
constexpr int kGateDial = 6;
constexpr int kGateRateDial = 2;

float ApcGrid::highestCalmFeedback(ParamStore& ps) {
    constexpr float kCalm = 0.95f, kAsItIs = 0.5f, kMost = 1.1f, kPerAmount = 1.05f;
    const float asItIs = kPerAmount * ps.getBySlot(slotsOf(ps).zone(kDubTargets[kDelayDial].name), 0.0f);
    return asItIs >= kCalm ? kAsItIs : kAsItIs + 0.5f * (kCalm - asItIs) / (kMost - asItIs);
}

constexpr int kReverbDial = 0;
constexpr int kFirstFilterDial = 3;
constexpr int kLastFilterDial = 5;
constexpr int kFormantDial = 7;
constexpr int kGrainDensityDial = 2;
constexpr int kGrainKeysDial = 3;
constexpr int kGrainReverseDial = 5;
constexpr int kGrainSprayDial = 6;
constexpr int kGrainScaleDial = 7;

struct DialHome { SoundBank bank; int dial; };

constexpr DialHome kNowhere{ SoundBank::Dub, -1 };
constexpr DialHome kBlendDial{ SoundBank::Cloud, 1 }, kShimmerDial{ SoundBank::Cloud, 7 }, kScatterDial{ SoundBank::CloudHold, 4 };

struct HoldDial {
    DialHome forward = kNowhere;
    DialHome back = kNowhere;
    constexpr bool there() const { return forward.dial >= 0; }
    constexpr bool twoWays() const { return back.dial >= 0; }
};

static constexpr HoldDial kHoldPages[][kFxKnobCount] = {
    { { kBlendDial }, { { SoundBank::Build, 1 } }, { { SoundBank::BuildHold, 2 } }, { { kMixBank, kMixFilterDial } }, { { SoundBank::BuildHold, 3 } }, { kScatterDial }, { kShimmerDial }, { { SoundBank::Build, 7 }, { SoundBank::Build, 6 } } },
    { { { kMixBank, 0 } }, { { kMixBank, 1 } }, { { kMixBank, 2 } }, { { kMixBank, 3 } }, { { kMixBank, 4 } }, { { SoundBank::BuildHold, 5 } }, { { kMixBank, 6 } }, {} },
};

static constexpr bool isHoldPage(int page) { return page == ApcGrid::kBigMovesPage || page == ApcGrid::kEffectsPage; }
static constexpr const HoldDial& holdDialOf(int page, int dial) { return kHoldPages[page - ApcGrid::kBigMovesPage][dial]; }
static constexpr bool sameHome(DialHome a, DialHome b) { return a.bank == b.bank && a.dial == b.dial; }

static constexpr DialHome homeOf(SoundBank bank, int dial) {
    const bool station = bank == SoundBank::Build || bank == SoundBank::Cloud;
    const bool filter = dial >= kFirstFilterDial && dial <= kLastFilterDial;
    const bool sharedReverb = bank == SoundBank::Cloud && dial == kReverbDial;
    return station && (filter || sharedReverb) ? DialHome{ SoundBank::Dub, dial } : DialHome{ bank, dial };
}

static constexpr int homeLane(SoundBank bank, int dial) {
    const DialHome home = homeOf(bank, dial);
    return soundLane(home.bank, home.dial);
}

struct GranPatch { float grainMs, grainRateHz, pitchSprayCents, posJitterMs, scanRate, reverseProb, envShape, liveMix, toneNorm; };

constexpr int kGranPatchCount = ApcGrid::kGrainSets;
static const GranPatch kGranPatches[kGranPatchCount] = {
    {  90.0f,  35.0f, 25.0f,  35.0f, 0.4f, 0.10f, 0.15f, 0.35f, 0.95f },
    { 200.0f,   8.0f,  0.0f,   0.0f, 1.0f, 0.00f, 0.00f, 0.75f, 0.25f },
    {  22.0f,  70.0f,  0.0f,   0.0f, 2.5f, 0.00f, 0.85f, 0.20f, 0.72f },
    {  14.0f, 150.0f, 90.0f, 300.0f, 4.5f, 0.50f, 1.00f, 0.60f, 0.88f },
};

static_assert(kGranPitchContinuousSprayMode == Sampler::kGrainPitchContinuousSpray,
              "apc_grid's granulator pitch-quantize default must match Sampler's enum");

constexpr int kSavedDensityDial = 6;
constexpr int kSavedSprayDial = 7;
constexpr int kSavedScanDial = 5;
constexpr float kGrainKeysOffBelow = 0.03f;

float ApcGrid::grainKeysDial() const {
    if (!m_granulatorLatched) return 0.0f;
    float total = 0.0f, place = 0.0f;
    for (int p = 0; p < kGrainSets; p++) {
        total += m_grainWeight[p];
        place += m_grainWeight[p] * (float)p;
    }
    return kGrainKeysOffBelow + (1.0f - kGrainKeysOffBelow) * (total > 0.0001f ? place / total : 0.0f) / (float)(kGrainSets - 1);
}

void ApcGrid::turnGrainKeys(float v01, Sampler* sampler) {
    m_granulatorLatched = v01 >= kGrainKeysOffBelow;
    if (m_granulatorLatched) {
        const float place = (v01 - kGrainKeysOffBelow) / (1.0f - kGrainKeysOffBelow) * (float)(kGrainSets - 1);
        for (int p = 0; p < kGrainSets; p++) m_grainWeight[p] = std::max(0.0f, 1.0f - std::fabs(place - (float)p));
        applyGranulatorMorph(sampler);
    }
    if (sampler) sampler->setGranulatorEnabled(m_granulatorLatched);
}

void ApcGrid::shapeKeyGrains(int dial, float v01, Sampler* sampler) {
    const bool asTheGrainSetHasIt = v01 == baseOfDial(SoundBank::CloudHold, dial);
    switch (dial) {
        case kGrainDensityDial:
            m_granular.dialTouched[kSavedDensityDial] = !asTheGrainSetHasIt;
            m_granular.densityHz = 2.0f * std::pow(100.0f, v01);
            break;
        case kGrainReverseDial:
            m_granular.reverse = asTheGrainSetHasIt ? GranularDials::kReverseOfTheGrainSet : v01;
            break;
        case kGrainSprayDial:
            m_granular.dialTouched[kSavedSprayDial] = !asTheGrainSetHasIt;
            m_granular.sprayCents = 100.0f * v01 * v01;
            break;
        case kGrainScaleDial:
            m_granular.pitchQuantize = std::min(Sampler::kGrainPitchQuantizeCount - 1, (int)(v01 * (float)Sampler::kGrainPitchQuantizeCount));
            break;
        default: return;
    }
    applyGranulatorMorph(sampler);
}

void ApcGrid::applyGranulatorMorph(Sampler* sampler) {
    if (!sampler) return;
    const float* weight = m_grainWeight;
    float totalWeight = 0.0f;
    for (int p = 0; p < kGranPatchCount; p++) totalWeight += weight[p];

    GranPatch blend = kGranPatches[0];
    if (totalWeight > 0.0001f) {
        blend = GranPatch{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        for (int p = 0; p < kGranPatchCount; p++) {
            float wn = weight[p] / totalWeight;
            blend.grainMs         += wn * kGranPatches[p].grainMs;
            blend.grainRateHz     += wn * kGranPatches[p].grainRateHz;
            blend.pitchSprayCents += wn * kGranPatches[p].pitchSprayCents;
            blend.posJitterMs     += wn * kGranPatches[p].posJitterMs;
            blend.scanRate        += wn * kGranPatches[p].scanRate;
            blend.reverseProb     += wn * kGranPatches[p].reverseProb;
            blend.envShape        += wn * kGranPatches[p].envShape;
            blend.liveMix         += wn * kGranPatches[p].liveMix;
            blend.toneNorm        += wn * kGranPatches[p].toneNorm;
        }
    }
    if (m_granular.dialTouched[kSavedScanDial])    blend.scanRate        = m_granular.scanRate;
    sampler->setGrainFreeze(m_granular.freeze);
    sampler->setGrainTransposeCents(m_granular.transposeCents);
    if (m_granular.dialTouched[kSavedDensityDial]) blend.grainRateHz     = m_granular.densityHz;
    if (m_granular.dialTouched[kSavedSprayDial])   blend.pitchSprayCents = m_granular.sprayCents;
    if (m_granular.reverse >= 0.0f)                blend.reverseProb = m_granular.reverse;
    sampler->setGrainPitchQuantize(m_granular.pitchQuantize);
    sampler->setGrainPatch(blend.grainMs, blend.grainRateHz, blend.pitchSprayCents,
                            blend.posJitterMs, blend.scanRate, blend.reverseProb, blend.envShape,
                            blend.liveMix, blend.toneNorm);
}

static void applySamplerFxKnob(FxKnobKind kind, float v01, Sampler* sampler) {
    if (!sampler) return;
    switch (kind) {
        case FxKnobKind::SamplerAttackMs:         sampler->setAmpAttackMs(v01 * 2000.0f); break;
        case FxKnobKind::SamplerReleaseMs:        sampler->setAmpReleaseMs(v01 * 2000.0f); break;
        case FxKnobKind::SamplerAmpDecayMs:       sampler->setAmpDecayMs(v01 * 2000.0f); break;
        case FxKnobKind::SamplerAmpSustain:       sampler->setAmpSustain(v01); break;
        case FxKnobKind::SamplerFilterAttackMs:   sampler->setFilterAttackMs(v01 * 2000.0f); break;
        case FxKnobKind::SamplerFilterDecayMs:    sampler->setFilterDecayMs(v01 * 2000.0f); break;
        case FxKnobKind::SamplerFilterSustain:    sampler->setFilterSustain(v01); break;
        case FxKnobKind::SamplerFilterReleaseMs:  sampler->setFilterReleaseMs(v01 * 2000.0f); break;
        default: break;
    }
}

static float samplerDialPosition(FxKnobKind kind, const Sampler::Envelopes& e, float otherwise) {
    switch (kind) {
        case FxKnobKind::SamplerAttackMs:         return e.ampAttackMs / 2000.0f;
        case FxKnobKind::SamplerReleaseMs:        return e.ampReleaseMs / 2000.0f;
        case FxKnobKind::SamplerAmpDecayMs:       return e.ampDecayMs / 2000.0f;
        case FxKnobKind::SamplerAmpSustain:       return e.ampSustain;
        case FxKnobKind::SamplerFilterAttackMs:   return e.filterAttackMs / 2000.0f;
        case FxKnobKind::SamplerFilterDecayMs:    return e.filterDecayMs / 2000.0f;
        case FxKnobKind::SamplerFilterSustain:    return e.filterSustain;
        case FxKnobKind::SamplerFilterReleaseMs:  return e.filterReleaseMs / 2000.0f;
        default:                                  return otherwise;
    }
}

static void applyFxKnobTarget(const FxKnobTarget& t, float v01, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (t.kind == FxKnobKind::Unused) return;
    float v = v01 * t.scale;
    switch (t.kind) {
        case FxKnobKind::FaustZone:  ps.publishBySlot(slotsOf(ps).zone(t.name), v); break;
        case FxKnobKind::Semitones:  ps.publishBySlot(slotsOf(ps).zone(t.name), semitonesAtDial(v01)); break;
        case FxKnobKind::Lv2Control: if (homeFx) Lv2Host::setControlFast(lv2KnobHandles().of(*homeFx, t.name), v); break;
        default: applySamplerFxKnob(t.kind, v, sampler); break;
    }
}

void ApcGrid::onSynthGesture(ParamStore& ps) {
    const bool returnsTheKnobsOnly = m_synthEngaged && !m_synthKnobs;
    if (!returnsTheKnobsOnly) {
        m_synth->pitchBend(0);
        setParam(ps, GridParam::PitchBend, 0.0f);
        setParam(ps, GridParam::PitchBendEngaged, 0.0f);
    }
    m_play.releaseDials();
    if (!m_synthEngaged) {
        m_synthEngaged = true;
        m_synthKnobs = true;
    } else if (!m_synthKnobs) {
        m_synthKnobs = true;
    } else {
        m_synthEngaged = false;
        m_synthKnobs = false;
    }
    m_synth->setEngaged(m_synthEngaged);
    fprintf(stderr, "[synth] %s, dials on %s\n", m_synthEngaged ? "engaged" : "released", m_synthKnobs ? "synth" : "fx bank");
}

void ApcGrid::applySynthKnob(int knobIdx, uint8_t data2, int lastRaw, ParamStore& ps) {
    int layer = m_shift ? 1 : 0;
    if (m_shift && !m_shiftUsedForSynthLayer) {
        m_shiftUsedForSynthLayer = true;
        setParam(ps, GridParam::MonitorFold, 0.0f);
    }
    m_synth->setDial(layer, knobIdx, takeoverKnobValue(m_synth->dial(layer, knobIdx), lastRaw, data2));
}

SoundBank ApcGrid::activeSoundBank() const {
    if (m_activeBank == FxBank::Cloud) return SoundBank::Cloud;
    if (m_activeBank == FxBank::Build) return m_samplerPage ? SoundBank::Sampler : SoundBank::Build;
    return m_dubShiftMode ? SoundBank::DubShift : SoundBank::Dub;
}

static const FxKnobTarget* targetsOf(SoundBank bank) {
    if (bank == kMixBank) return kMixTargets;
    switch (bank) {
        case SoundBank::Dub:       return kDubTargets;
        case SoundBank::DubShift:  return kDubShiftTargets;
        case SoundBank::Build:     return kBuildTargets;
        case SoundBank::BuildHold: return kBuildHoldTargets;
        case SoundBank::Sampler:   return kSamplerTargets;
        case SoundBank::Cloud:     return kCloudTargets;
        case SoundBank::CloudHold: return kCloudHoldTargets;
        case SoundBank::Synth:
        case SoundBank::SynthShift: break;
    }
    return nullptr;
}

ApcGrid::HeldDial* ApcGrid::heldOver(SoundBank bank, int dial) {
    for (HeldDial& over : m_heldDials) if (over.laid && over.bank == bank && over.dial == dial) return &over;
    return nullptr;
}

void ApcGrid::holdDialAt(HeldDial& over, SoundBank asked, int askedDial, float v, ParamStore& ps, Lv2Host* homeFx) {
    const auto [bank, dial] = homeOf(asked, askedDial);
    over = { true, bank, dial, heldDialValue(bank, dial, ps, nullptr, homeFx) };
    applyFxKnobTarget(targetsOf(bank)[dial], v, ps, nullptr, homeFx);
}

void ApcGrid::letGoOfDial(HeldDial& over, ParamStore& ps, Lv2Host* homeFx) {
    if (!std::exchange(over.laid, false)) return;
    applyBankDial(over.bank, over.dial, over.dialUnderneath, ps, nullptr, homeFx);
}

void ApcGrid::applyBankDial(SoundBank asked, int askedDial, float v, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    const auto [bank, dial] = homeOf(asked, askedDial);
    if (bank == SoundBank::Synth || bank == SoundBank::SynthShift) {
        if (!m_synth) return;
        m_synth->setDial(bank == SoundBank::SynthShift ? 1 : 0, dial, v);
        return;
    }
    if (bank == SoundBank::Dub && dial == kFormantDial) {
        applyFormantDial(v, ps);
        return;
    }
    const FxKnobTarget* const targets = targetsOf(bank);
    if (!targets) return;
    if (bank != kMixBank) m_dial[(size_t)bank][(size_t)dial] = v;
    if (HeldDial* const over = heldOver(bank, dial)) {
        over->dialUnderneath = v;
        return;
    }
    if (bank == SoundBank::CloudHold) {
        if (dial == kGrainKeysDial) turnGrainKeys(v, sampler);
        else shapeKeyGrains(dial, v, sampler);
    }
    const bool feedsBack = bank == kMixBank && dial == kMixFeedbackDial;
    applyFxKnobTarget(targets[dial], feedsBack && !echoesMayRunAway() ? std::min(v, highestCalmFeedback(ps)) : v, ps, sampler, homeFx);
    if (bank == SoundBank::Dub && dial == kDelayDial) calmRunawayEchoes(ps);
}

float ApcGrid::heldDialValue(SoundBank asked, int askedDial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    const auto [bank, dial] = homeOf(asked, askedDial);
    if (bank == SoundBank::Synth || bank == SoundBank::SynthShift) return m_synth ? m_synth->dial(bank == SoundBank::SynthShift ? 1 : 0, dial) : 0.0f;
    if (const HeldDial* const over = heldOver(bank, dial)) return over->dialUnderneath;
    if (bank == SoundBank::Dub && dial == kFormantDial) return formantDial(ps);
    if (bank == SoundBank::CloudHold && dial == kGrainKeysDial) return grainKeysDial();
    const FxKnobTarget* const targets = targetsOf(bank);
    if (!targets) return 0.0f;
    const FxKnobTarget& t = targets[dial];
    const float scale = t.scale != 0.0f ? t.scale : 1.0f;
    if (t.kind == FxKnobKind::FaustZone) {
        const int slot = slotsOf(ps).zone(t.name);
        if (slot >= 0) return std::clamp(ps.getBySlot(slot, 0.0f) / scale, 0.0f, 1.0f);
    }
    if (t.kind == FxKnobKind::Semitones) {
        const float shown = m_dial[(size_t)bank][(size_t)dial], semitones = ps.getBySlot(slotsOf(ps).zone(t.name), 0.0f);
        return semitones == semitonesAtDial(shown) ? shown : std::clamp(dialAtSemitones(semitones), 0.0f, 1.0f);
    }
    if (t.kind == FxKnobKind::Lv2Control && homeFx) {
        const Lv2Host::ControlHandle& h = lv2KnobHandles().of(*homeFx, t.name);
        if (!h.cells.empty()) return std::clamp(*h.cells.front() / scale, 0.0f, 1.0f);
    }
    if (bank == kMixBank) return mixBase(t.name);
    const float turned = m_dial[(size_t)bank][(size_t)dial];
    return sampler ? std::clamp(samplerDialPosition(t.kind, sampler->envelopes(), turned), 0.0f, 1.0f) : turned;
}

void ApcGrid::onFxKnobCC(int ccNumber, uint8_t data2, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    int knobIdx = -1;
    for (int k = 0; k < kFxKnobCount; k++)
        if (kFxKnobCcNumbers[k] == ccNumber) knobIdx = k;
    if (knobIdx < 0) return;
    m_dubHeldSince.reset();
    FaderPlaces& places = m_faderPlaces[(size_t)m_faderSource];
    const int lastRaw = places.knobs[(size_t)knobIdx];
    places.knobs[(size_t)knobIdx] = data2;
    if (lastRaw < 0 && places.firstMoveIsOnlyAPlace) return;
    const auto follows = [&](float level) { return takeoverKnobValue(level, lastRaw, data2); };
    if (adjustsHeldInputs(follows, ps) || turnsAMomentaryDial(knobIdx, follows, ps)) return;
    if (dialChoosesScale(knobIdx)) {
        chooseScale(takeoverKnobValue(m_harmony.scaleDial(), lastRaw, data2), ps);
        return;
    }
    m_visit.turned = true;
    if (m_heldPage == kPlayDialPage) {
        m_holdWasUsed = true;
        m_play.turnDialHeld(knobIdx, takeoverKnobValue(m_play.dialValue(knobIdx), lastRaw, data2));
        return;
    }
    if (m_heldPage < 0 && m_play.turnDial(knobIdx, takeoverKnobValue(m_play.dialValue(knobIdx), lastRaw, data2))) return;
    if (m_heldPage < 0 && m_synthKnobs && m_synth) {
        const int layer = m_shift ? 1 : 0;
        const int lane = soundLane(m_shift ? SoundBank::SynthShift : SoundBank::Synth, knobIdx);
        const float before = m_synth->dial(layer, knobIdx);
        applySynthKnob(knobIdx, data2, lastRaw, ps);
        const float now = m_synth->dial(layer, knobIdx);
        synthDialTurned(lane, before, now, ps);
        m_play.soundDialTurned(lane, now);
        return;
    }
    const int page = m_heldPage >= 0 ? m_heldPage : (int)activeSoundBank();
    if (m_heldPage >= 0) m_holdWasUsed = true;
    setPageDial(page, knobIdx, takeoverKnobValue(pageDialValue(page, knobIdx, ps, sampler, homeFx), lastRaw, data2), ps, sampler, homeFx);
}

int ApcGrid::dialPage() const {
    if (m_heldPage >= 0) return m_heldPage;
    if (m_play.dialsOnPage()) return kPlayDialPage;
    if (m_synthKnobs && m_synth) return (int)(m_shift ? SoundBank::SynthShift : SoundBank::Synth);
    return (int)activeSoundBank();
}

uint8_t ApcGrid::dialsWithAMoveOn(int page) const {
    if (page == kPlayDialPage) return 0;
    uint8_t dials = 0;
    for (int dial = 0; dial < kFxKnobCount; dial++) {
        const HoldDial places = isHoldPage(page) ? holdDialOf(page, dial) : HoldDial{ { (SoundBank)page, dial } };
        const auto runs = [&](DialHome home) { return home.dial >= 0 && moveRuns(homeLane(home.bank, home.dial)); };
        if (runs(places.forward) || runs(places.back)) dials |= (uint8_t)(1u << dial);
    }
    return dials;
}

uint8_t ApcGrid::dialsWithAMove() const {
    if (heldInput() >= 0) return 0;
    if (heldRow()) {
        uint8_t repeating = 0;
        for (int dial = 0; dial < kDialsOfAHold; dial++) if (heldDialRepeats(dial)) repeating |= (uint8_t)(1u << dial);
        return repeating;
    }
    uint8_t dials = dialsWithAMoveOn(dialPage());
    for (int dial = 0; dial < kFxKnobCount; dial++) if (dialChoosesScale(dial)) dials &= (uint8_t)~(1u << dial);
    return dials;
}

bool ApcGrid::heldDialRepeats(int dial) const {
    const HoldRow* const row = heldRow();
    if (!row) return false;
    return row->held == Hold::Automation ? m_automation.repeats(dial) : row->held == Hold::Loop && m_loopMoves.repeats(heldLoop(), dial);
}

float ApcGrid::heldMoveAt(int dial, float place01) const {
    const HoldRow* const row = heldRow();
    if (!row) return 0.0f;
    return row->held == Hold::Automation ? m_automation.moveAt(dial, place01) : row->held == Hold::Loop ? m_loopMoves.at(heldLoop(), dial, place01) : 0.0f;
}

float ApcGrid::loopValue(int looper, LoopValue v, const ParamStore& ps) const { return v == LoopValue::Level ? loopVolume(looper, ps) : m_loopMoves.value(looper, (int)v); }

uint8_t ApcGrid::keyboardDialsWithAMove() const {
    if (heldRow()) return dialsWithAMove();
    const uint8_t dials = dialsWithAMoveOn(m_heldPage >= 0 ? m_heldPage : (int)SoundBank::Dub);
    return heldInput() >= 0 ? (uint8_t)(dials & ~1u) : dials;
}

float ApcGrid::dialValue(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (heldInput() >= 0) return inputLevel(heldInput(), ps);
    if (heldRow() && heldRow()->held == Hold::Automation) return m_automation.value(std::clamp(dial, 0, kVolumeEffects - 1));
    if (heldRow() && heldRow()->held == Hold::Loop) return loopValue(heldLoop(), (LoopValue)std::clamp(dial, 0, kLoopValues - 1), ps);
    if (heldRow() && heldRow()->held == Hold::Metronome) return dial == 0 ? heldTempo() : 0.0f;
    if (heldRow()) return dial >= 0 && dial < kDialsOfAHold ? m_momentary.placeOf(*heldRow(), dial, ps) : 0.0f;
    if (dialChoosesScale(dial)) return m_harmony.scaleDial();
    return pageDialValue(dialPage(), dial, ps, sampler, homeFx);
}

void ApcGrid::setDial(int dial, float v01, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < 0 || dial >= kFxKnobCount) return;
    const float v = std::clamp(v01, 0.0f, 1.0f);
    const auto there = [v](float) { return v; };
    if (adjustsHeldInputs(there, ps) || turnsAMomentaryDial(dial, there, ps)) return;
    if (dialChoosesScale(dial)) {
        chooseScale(v, ps);
        return;
    }
    const int page = dialPage();
    m_visit.turned = true;
    if (m_heldPage >= 0) m_holdWasUsed = true;
    if (page == kPlayDialPage) {
        if (m_heldPage >= 0) m_play.turnDialHeld(dial, v);
        else m_play.turnDial(dial, v);
        return;
    }
    if (page == (int)SoundBank::SynthShift && !m_shiftUsedForSynthLayer) {
        m_shiftUsedForSynthLayer = true;
        setParam(ps, GridParam::MonitorFold, 0.0f);
    }
    setPageDial(page, dial, v, ps, sampler, homeFx);
}

bool ApcGrid::keyGoesToSynth(int note, Sampler* sampler) const {
    if (m_followsMap) return m_synth && (m_synthEngaged || (m_synth->ready() && !m_liveEngaged && m_keysMode != KeysMode::MultiKey));
    if (!m_synth || m_drumRecordMode) return false;
    return synthTakesKey({ m_synthEngaged, m_keysSoundAtOnce, m_synth->ready(), m_liveEngaged || m_keysMode == KeysMode::MultiKey, sampler && sampler->playsNote(note) });
}

float ApcGrid::baseOfDial(SoundBank asked, int askedDial, const SurgeSynth* synth) {
    const auto [bank, dial] = homeOf(asked, askedDial);
    if (bank == kMixBank) return kMixTargets[dial].name ? mixBase(kMixTargets[dial].name) : -1.0f;
    switch (bank) {
        case SoundBank::Dub: return dial == 2 ? 0.5f : dial == 5 ? 1.0f : dial == kDubPitchDial ? kPitchDialCentre : dial == kFormantDial ? kFormantDialCentre : 0.0f;
        case SoundBank::DubShift: return dial == 2 ? 0.3f : 0.0f;
        case SoundBank::Synth: return synth ? synth->knobBase(0, dial) : SurgeSynth::defaultDial(0, dial);
        case SoundBank::SynthShift: return synth ? synth->knobBase(1, dial) : SurgeSynth::defaultDial(1, dial);
        case SoundBank::Build:
        case SoundBank::BuildHold:
        case SoundBank::Cloud:
        case SoundBank::CloudHold: {
            const char* const name = targetsOf(bank)[dial].name;
            if (name) {
                for (const StationControl& c : kBuildControlTable) if (!strcmp(c.name, name)) return c.base;
                for (const StationControl& c : kCloudControlTable) if (!strcmp(c.name, name)) return c.base;
            }
            return 0.0f;
        }
        case SoundBank::Sampler: break;
    }
    return -1.0f;
}

ApcGrid::StationDials ApcGrid::restingDials() {
    StationDials dials{};
    for (int bank = 0; bank < kSoundBanks; bank++)
        for (int dial = 0; dial < kFxKnobCount; dial++)
            if (targetsOf((SoundBank)bank)) dials[(size_t)bank][(size_t)dial] = std::max(0.0f, baseOfDial((SoundBank)bank, dial, nullptr));
    return dials;
}

void ApcGrid::setBankDial(SoundBank bank, int dial, float v, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    const float v01 = std::clamp(v, 0.0f, 1.0f);
    m_dubHeldSince.reset();
    const int lane = homeLane(bank, dial);
    const float before = heldDialValue(bank, dial, ps, sampler, homeFx);
    applyBankDial(bank, dial, v01, ps, sampler, homeFx);
    synthDialTurned(lane, before, v01, ps);
    if (isSoundLane(lane)) m_play.soundDialTurned(lane, v01);
    m_silentLanes.reset((size_t)lane);
    const SoundBank home = homeOf(bank, dial).bank;
    if (home == SoundBank::Build || home == SoundBank::BuildHold || (home == SoundBank::Dub && m_activeBank == FxBank::Build)) m_droppedBuild.dropped = false;
    if (home == SoundBank::Cloud || home == SoundBank::CloudHold || (home == SoundBank::Dub && m_activeBank == FxBank::Cloud)) m_droppedCloud.dropped = false;
}

template <typename Visit>
void ApcGrid::eachDialOfStation(FxBank station, bool withFilter, Visit visit) {
    const SoundBank pages[] = { station == FxBank::Build ? SoundBank::Build : SoundBank::Cloud, station == FxBank::Build ? SoundBank::BuildHold : SoundBank::CloudHold };
    for (const SoundBank page : pages)
        for (int dial = 0; dial < kFxKnobCount; dial++) {
            const DialHome home = homeOf(page, dial);
            if (home.bank == SoundBank::Dub && (home.dial == kReverbDial || !withFilter)) continue;
            visit(home.bank, home.dial);
        }
}

void ApcGrid::dropStation(FxBank station, bool withFilter, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    DroppedStation& kept = station == FxBank::Build ? m_droppedBuild : m_droppedCloud;
    kept = DroppedStation{};
    kept.dropped = true;
    eachDialOfStation(station, withFilter, [&](SoundBank bank, int dial) {
        const int lane = soundLane(bank, dial);
        const float now = heldDialValue(bank, dial, ps, sampler, homeFx), base = baseOfDial(bank, dial);
        m_silentLanes.set((size_t)lane);
        if (std::fabs(now - base) < kSameDialPlace) return;
        kept.moves[(size_t)kept.count++] = { bank, dial, now };
        applyBankDial(bank, dial, base, ps, sampler, homeFx);
    });
}

void ApcGrid::bringStationBack(FxBank station, bool withFilter, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    DroppedStation& kept = station == FxBank::Build ? m_droppedBuild : m_droppedCloud;
    eachDialOfStation(station, withFilter, [&](SoundBank bank, int dial) { m_silentLanes.reset((size_t)soundLane(bank, dial)); });
    for (int k = 0; k < kept.count; k++) {
        const DroppedStation::Move& m = kept.moves[(size_t)k];
        if (std::fabs(heldDialValue(m.bank, m.dial, ps, sampler, homeFx) - baseOfDial(m.bank, m.dial)) < kSameDialPlace) applyBankDial(m.bank, m.dial, m.value, ps, sampler, homeFx);
    }
    kept = DroppedStation{};
}

void ApcGrid::cleanDials(const DialPlace* places, int count, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    beginBackToBase();
    for (int k = 0; k < count; k++) {
        const float base = baseOfDial(places[k].bank, places[k].dial);
        const bool standsAtBase = std::fabs(heldDialValue(places[k].bank, places[k].dial, ps, sampler, homeFx) - base) < kSameDialPlace;
        if (base < 0.0f || standsAtBase) continue;
        dialToBase(places[k].bank, places[k].dial, ps, sampler, homeFx);
    }
}

void ApcGrid::cleanBigMoves(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    std::array<DialPlace, 1 + 4 * kFxKnobCount> places{ { { kMixBank, kMixFilterDial } } };
    int count = 1;
    for (const FxBank station : { FxBank::Build, FxBank::Cloud }) eachDialOfStation(station, false, [&](SoundBank bank, int dial) { places[(size_t)count++] = { bank, dial }; });
    cleanDials(places.data(), count, ps, sampler, homeFx);
    m_cloudFollows = false;
}

void ApcGrid::cleanEffects(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    std::array<DialPlace, 2 + kFxKnobCount> places{ { { SoundBank::Dub, 0 }, { SoundBank::Dub, 1 } } };
    int count = 2;
    for (int dial = 0; dial < kFxKnobCount; dial++)
        if (holdDialThere(kEffectsPage, dial)) places[(size_t)count++] = { holdDialOf(kEffectsPage, dial).forward.bank, holdDialOf(kEffectsPage, dial).forward.dial };
    cleanDials(places.data(), count, ps, sampler, homeFx);
}

static float gateRateDialForSixteenths(float timeDial) {
    constexpr float kSixteenthsPerBeat = 4.0f;
    const float wanted = kSixteenthsPerBeat * kBuildSliceBeats[buildChoice(timeDial, kBuildSlices)];
    int nearest = 0;
    for (int n = 1; n < kBuildGateRateCount; n++)
        if (std::fabs(std::log(kBuildGateRates[n] / wanted)) < std::fabs(std::log(kBuildGateRates[nearest] / wanted))) nearest = n;
    return ((float)nearest + 0.5f) / (float)kBuildGateRateCount;
}

void ApcGrid::onEffectKey(int key, bool down, ParamStore& ps, Lv2Host* homeFx, int holder) {
    if (key < 0 || key >= kEffectKeys) return;
    if (m_effectsDown) m_holdWasUsed = true;
    m_effectHolders[key].set((size_t)holder, down);
    if (!down && m_effectHolders[key].any()) return;
    if ((EffectKey)key == EffectKey::Gate) {
        if (down == m_gateKeyDown) return;
        m_gateKeyDown = down;
        if (down) {
            holdDialAt(m_heldDials[0], SoundBank::BuildHold, kGateRateDial, gateRateDialForSixteenths(heldDialValue(SoundBank::Build, 2, ps, nullptr, homeFx)), ps, homeFx);
            holdDialAt(m_heldDials[1], SoundBank::Build, kGateDial, 1.0f, ps, homeFx);
        } else for (HeldDial& over : m_heldDials) letGoOfDial(over, ps, homeFx);
        return;
    }
    ps.publishBySlot(slotsOf(ps).zone(kHeldNames[key]), down ? 1.0f : 0.0f);
    if ((EffectKey)key != EffectKey::ThrowDelay) return;
    m_throwsDelay = down;
    calmRunawayEchoes(ps);
}

void ApcGrid::calmRunawayEchoes(ParamStore& ps) {
    if (echoesMayRunAway()) return;
    const int slot = slotsOf(ps).zone(kFeedbackName);
    const float highest = highestCalmFeedback(ps);
    if (ps.getBySlot(slot, 0.0f) > highest) ps.publishBySlot(slot, highest);
}

void ApcGrid::onStageSwitch(int which, ParamStore& ps) {
    switch ((StageSwitch)which) {
        case StageSwitch::FromTheTop: {
            const int slot = slotsOf(ps).zone(kFromTheTop);
            ps.publishBySlot(slot, ps.getBySlot(slot, 0.0f) + 1.0f);
            return;
        }
        case StageSwitch::Automation:
            m_automation.switchLive(!m_automation.liveIsOn());
            return;
        case StageSwitch::Quantise: onQuantModePadPress(ps); return;
        case StageSwitch::Input1: switchInputRoute(0, ps); return;
        case StageSwitch::Input2: switchInputRoute(1, ps); return;
    }
}

void ApcGrid::onEffectsRelease(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    m_effectsDown = false;
    calmRunawayEchoes(ps);
    if (m_heldPage != kEffectsPage || letGoOfPage(kEffectsPage)) return;
    cleanEffects(ps, sampler, homeFx);
}

bool ApcGrid::holdDialThere(int page, int dial) { return isHoldPage(page) && dial >= 0 && dial < kFxKnobCount && holdDialOf(page, dial).there(); }

void ApcGrid::setPageDial(int page, int dial, float v01, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (!isHoldPage(page)) { setBankDial((SoundBank)page, dial, v01, ps, sampler, homeFx); return; }
    const HoldDial& h = holdDialOf(page, dial);
    if (!h.there()) return;
    const auto put = [&](DialHome home, float v) { setBankDial(home.bank, home.dial, v, ps, sampler, homeFx); };
    const auto at = [&](DialHome home) { return heldDialValue(home.bank, home.dial, ps, sampler, homeFx); };
    if (sameHome(h.forward, kBlendDial)) m_cloudFollows = false;
    const bool heardThroughTheCloud = sameHome(h.forward, kShimmerDial) || sameHome(h.forward, kScatterDial);
    if (heardThroughTheCloud && at(kBlendDial) < kSameDialPlace) m_cloudFollows = true;
    put(h.forward, h.twoWays() ? std::max(0.0f, 2.0f * v01 - 1.0f) : v01);
    if (h.twoWays()) put(h.back, std::max(0.0f, 1.0f - 2.0f * v01));
    if (heardThroughTheCloud && m_cloudFollows) put(kBlendDial, std::max(at(kShimmerDial), at(kScatterDial)));
}

void ApcGrid::finishRunningTakes(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    for (int lp = 0; lp < kLooperCount; lp++)
        if (m_looperRecording[lp] && m_looperFinishTargetPending[lp] <= 0.0f) applyRecPlayCycle(lp, now_ms, ps, link, audio);
}

int ApcGrid::nextEmptyLoop() const {
    if (m_thrownTakeLooper >= 0 && !m_looperHasContent[m_thrownTakeLooper] && !m_looperRecording[m_thrownTakeLooper]) return m_thrownTakeLooper;
    for (int k = 0; k < kLinkedLoopPads; k++) {
        const int looper = (std::clamp(m_touchedLooper, -1, kLinkedLoopPads - 1) + 1 + k) % kLinkedLoopPads;
        if (!m_looperHasContent[looper] && !m_looperRecording[looper]) return looper;
    }
    return -1;
}

void ApcGrid::dropRunningTake(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    interruptHolds(-1);
    for (const bool finishing : { false, true }) {
        const auto runs = [&](int lp) { return m_looperRecording[lp] && (m_looperFinishTargetPending[lp] > 0.0f) == finishing; };
        int stays = -1;
        for (int lp = 0; lp < kLooperCount; lp++) if (runs(lp) && (stays < 0 || lp == m_touchedLooper)) stays = lp;
        if (stays < 0) continue;
        for (int lp = 0; lp < kLooperCount; lp++) if (lp != stays && runs(lp)) abandonTake(lp, now_ms, ps, audio);
        throwTake(stays, now_ms, ps, link, audio);
        if (stays < kLinkedLoopPads) m_thrownTakeLooper = stays;
        break;
    }
    updateLocalTransport(link);
}

void ApcGrid::loadPlace(int place) {
    interruptHolds(-1);
    PerformanceStore* const store = AudioThread::performances();
    if (!store || place < 0 || place >= kPresetCount || !(store->savedButtons() >> place & 1u)) return;
    forgetUndoForLoad();
    store->load(place);
}

void ApcGrid::turnLoopLevel(int looper, float by, ParamStore& ps) {
    if (looper < 0 || looper >= kLooperCount || !m_looperHasContent[looper]) return;
    m_touchedLooper = looper;
    turnLoopValue(looper, LoopValue::Level, std::clamp(loopVolume(looper, ps) + by, 0.0f, 1.0f), ps);
}

double ApcGrid::tempoOf(LinkBridge* link) const {
    constexpr double kSameTempo = 0.5;
    const double now = link->beatNow().bpm;
    return m_turnedBpm > 0.0 && std::fabs(now - m_turnedBpm) < kSameTempo ? m_turnedBpm : now > 1.0 ? now : 120.0;
}

float ApcGrid::heldTempo() const {
    return m_metronomePress.link ? (float)std::clamp((tempoOf(m_metronomePress.link) - kSlowestOnADial) / (kFastestOnADial - kSlowestOnADial), 0.0, 1.0) : 0.0f;
}

void ApcGrid::turnTempo(int steps, LinkBridge* link) {
    if (!link || !isEmpty()) return;
    constexpr double kSlowest = 40.0, kFastest = 240.0;
    m_turnedBpm = m_tappedBpm = std::clamp(tempoOf(link) + steps * kBpmPerStep, kSlowest, kFastest);
    link->imposeTempo(m_turnedBpm);
    link->resetTempoAuthority();
}

void ApcGrid::onMapDrum(int drum, int velocity, Sampler* sampler) {
    noteDrumKeyDown(drum);
    if (!sampler) return;
    if (m_drumRecordMode) {
        m_drumTap.forget();
        expireDrumUndo(sampler);
        m_mapDrumsRecording.set((size_t)drum);
        sampler->pushEvent(Sampler::EV_REC_START, drum, 0);
        return;
    }
    if (!sampler->drumLoaded(drum)) return;
    m_mapDrumsPlaying.set((size_t)drum);
    takesHear(kHoldsDrums);
    sampler->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + drum, velocity);
}

void ApcGrid::onMapDrumRelease(int drum, Sampler* sampler) {
    noteDrumKeyUp(drum);
    const bool recorded = m_mapDrumsRecording.test((size_t)drum), played = m_mapDrumsPlaying.test((size_t)drum);
    m_mapDrumsRecording.reset((size_t)drum);
    m_mapDrumsPlaying.reset((size_t)drum);
    if (!sampler) return;
    if (recorded) sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
    if (played) sampler->pushEvent(Sampler::EV_NOTE_OFF, Sampler::BASE_NOTE + drum, 0);
}

void ApcGrid::stepKit(int by, Sampler* sampler) {
    if (!sampler || by == 0) return;
    for (int k = 1; k <= kPresetCount; k++) {
        const int button = (((m_kitButton < 0 && by < 0 ? 0 : m_kitButton) + (by > 0 ? k : -k)) % kPresetCount + kPresetCount) % kPresetCount;
        if (!m_presets.hasState(button)) continue;
        takeSamplerState(button, sampler);
        return;
    }
    PerformanceStore* const store = AudioThread::performances();
    if (!store) return;
    for (int k = 1; k <= kFactoryKits; k++) {
        const int at = ((m_factoryKit + (by > 0 ? k : -k)) % kFactoryKits + kFactoryKits) % kFactoryKits;
        if (!(store->kitsReady() >> at & 1u)) continue;
        m_factoryKit = at;
        m_kitButton = -1;
        sampler->playBank(store->kit(at).bank);
        sampler->setEnvelopes(store->kit(at).sound.envelopes);
        soundShelf().kitPlays({});
        return;
    }
}

bool ApcGrid::synthThere(int parameter) const { return m_synth && SurgeSynth::hasPatchDial(parameter); }

float ApcGrid::synthParameter(int parameter) const { return m_synth ? m_synth->patchDial(parameter) : 0.0f; }

std::array<char, kSynthTextRoom> ApcGrid::synthParameterText(int parameter) const {
    std::array<char, kSynthTextRoom> text{};
    if (synthThere(parameter)) m_synth->patchDialText(parameter, text.data(), text.size());
    return text;
}

const char* ApcGrid::synthSoundName() const { return m_synth ? m_synth->soundName() : ""; }
const char* ApcGrid::synthFamilyName() const { return m_synth ? m_synth->familyName() : ""; }

struct SynthPlace {
    int layer = -1, dial = -1;
    bool there() const { return layer >= 0; }
    int lane() const { return soundLane(layer == 1 ? SoundBank::SynthShift : SoundBank::Synth, dial); }
};

static int synthPlacesOf(int parameter, int sound, SynthPlace* places) {
    int count = 0;
    for (int dial = 0; dial < kFxKnobCount; dial++)
        if (synthpatch::bankDialAt(sound, dial) == parameter) places[count++] = { 0, dial };
    for (int dial = 0; dial < kFxKnobCount; dial++)
        if (synthpatch::kDialOfLayer[1][dial] == parameter) places[count++] = { 1, dial };
    return count;
}

bool ApcGrid::synthParameterHasAMove(int parameter) const {
    if (!m_synth) return false;
    SynthPlace places[2 * kFxKnobCount];
    const int count = synthPlacesOf(parameter, m_synth->sound(), places);
    for (int i = 0; i < count; i++) if (moveRuns(places[i].lane())) return true;
    return false;
}

void ApcGrid::takeBackSynthMove(int parameter) {
    if (!m_synth) return;
    SynthPlace places[2 * kFxKnobCount];
    const int count = synthPlacesOf(parameter, m_synth->sound(), places);
    bool changed = false;
    for (int i = 0; i < count; i++) {
        const SynthPlace& place = places[i];
        if (!m_synthMoves.repeats(0, synthMoveOf(place.lane()))) continue;
        m_synthMoves.flat(0, synthMoveOf(place.lane()), m_synth->dial(place.layer, place.dial), currentPressMicros());
        changed = changed || m_synthMoves.takeUndoable();
    }
    if (changed) noteUndoable(UndoKind::SynthMove);
}

void ApcGrid::turnSynthParameter(int parameter, float by, ParamStore& ps) {
    if (!synthThere(parameter)) return;
    if (m_heldPage >= 0) m_holdWasUsed = true;
    m_synthTurnedLast = parameter;
    SynthPlace places[2 * kFxKnobCount];
    float before[2 * kFxKnobCount];
    const int count = synthPlacesOf(parameter, m_synth->sound(), places);
    for (int i = 0; i < count; i++) before[i] = m_synth->dial(places[i].layer, places[i].dial);
    m_synth->setPatchDial(parameter, std::clamp(synthParameter(parameter) + by, 0.0f, 1.0f));
    m_synthSoundChanges++;
    for (int i = 0; i < count; i++) synthDialTurned(places[i].lane(), before[i], m_synth->dial(places[i].layer, places[i].dial), ps);
}

void ApcGrid::keepSynthForUndo() {
    m_synthBefore = m_synth->patchState();
    m_synthSoundChanges++;
    noteUndoable(UndoKind::SynthSound);
}

void ApcGrid::synthParameterToBase(int parameter) {
    if (!synthThere(parameter)) return;
    keepSynthForUndo();
    m_synthTurnedLast = parameter;
    takeBackSynthMove(parameter);
    m_synth->setPatchDial(parameter, m_synth->patchDialBase(parameter));
}

void ApcGrid::turnSynthFader(SynthFader fader, uint8_t data2) {
    int& place = m_faderPlaces[(size_t)m_faderSource].synth[(size_t)fader];
    const int last = place, now = finePlace(data2);
    place = now;
    const int parameter = fader == SynthFader::Level ? (int)synthpatch::Level : (int)synthpatch::Length;
    if (!synthThere(parameter) || !faderWasFollowed(last, now)) return;
    m_synth->setPatchDial(parameter, faderTakeover(synthParameter(parameter), last, now));
}

void ApcGrid::onDrumsLevel(uint8_t data2, ParamStore& ps) {
    int& place = m_faderPlaces[(size_t)m_faderSource].drums;
    const int last = place, now = finePlace(data2);
    place = now;
    const int slot = ps.getSlot(kDrumsLevel);
    if (slot >= 0 && faderWasFollowed(last, now)) ps.publishBySlot(slot, faderTakeover(ps.getBySlot(slot, 1.0f), last, now));
}

void ApcGrid::stepSynthSound(int by) {
    if (!m_synth || by == 0) return;
    keepSynthForUndo();
    m_synth->stepSound(by);
}

void ApcGrid::stepSynthFamily(int by) {
    if (!m_synth || by == 0) return;
    keepSynthForUndo();
    m_synth->stepFamily(by);
}

bool ApcGrid::pressesTheShelf(int note, ParamStore& ps) {
    const std::optional<Hold> hold = shelfInHand();
    if (!hold) return false;
    const int family = shelfFamilyOf(note);
    if (family < 0 && gridLooperIndex(note / kApcCols, note % kApcCols) < 0) return false;
    m_shelfPads.set((size_t)note);
    if (*hold == Hold::Live) liveOnlyLooks(ps);
    else m_drumTap.forget();
    const int shelf = soundShelfOf(note);
    if (family >= 0) *hold == Hold::Live ? openFamily(m_shelfFamily / kShelfFamilies * kShelfFamilies + family) : openFamily(family);
    else if (shelf >= 0 && *hold == Hold::Live) openShelf(shelf);
    else if (const ShelfPlace p = shelfPlaceOf(*hold, familyInHand(*hold), note); *hold == Hold::Live) {
        const bool again = p.there() && m_synth && m_synthEngaged && soundShelf().synthSound(p) == m_synth->sound();
        again ? nextShape(ps) : chooseSound(p, ps);
    }
    else chooseKit(p);
    return true;
}

void ApcGrid::openFamily(int family) {
    m_shelfFamily = family;
    m_lastFamilyOn[(size_t)(family / kShelfFamilies)] = family % kShelfFamilies;
    if (family < kShelfFamilies) m_kitFamily = family;
}

void ApcGrid::chooseSound(ShelfPlace p, ParamStore& ps) {
    const int sound = soundShelf().synthSound(p);
    if (!m_synth || sound < 0) return;
    openFamily(p.family);
    keepSynthForUndo();
    m_synth->recallSound(sound);
    if (!m_synthEngaged && !m_followsMap) onSynthGesture(ps);
    refreshUndoAvailable();
}

void ApcGrid::nextShape(ParamStore&) {
    keepSynthForUndo();
    m_synth->nextShape();
    m_synthSoundChanges++;
    refreshUndoAvailable();
}

void ApcGrid::chooseKit(ShelfPlace p) {
    if (!soundShelf().hasKit(p)) return;
    m_kitFamily = p.family;
    m_kitButton = -1;
    m_factoryKit = -1;
    soundShelf().askForKit(p);
}

void ApcGrid::synthAsItCame() {
    if (!m_synth) return;
    keepSynthForUndo();
    for (int parameter = 0; parameter < synthpatch::kDials; parameter++) takeBackSynthMove(parameter);
    m_synth->soundAsItCame();
}

void ApcGrid::setLive(bool live, ParamStore& ps) {
    if (live != (m_liveEngaged || m_keysMode == KeysMode::MultiKey)) onLiveEngageToggle(ps);
}

bool ApcGrid::stationSounds(FxBank station) const {
    const auto turnedUp = [&](SoundBank bank, int dial) { return m_dial[(size_t)bank][(size_t)dial] > 0.0f; };
    if (station == FxBank::Cloud) return turnedUp(SoundBank::Cloud, 1) || m_granulatorLatched;
    return turnedUp(SoundBank::Build, 0) || m_dial[(size_t)SoundBank::Build][1] >= kBuildRollOffBelow || turnedUp(SoundBank::Build, 6) || m_gateKeyDown || turnedUp(SoundBank::Build, 7)
        || turnedUp(SoundBank::BuildHold, 3) || turnedUp(SoundBank::BuildHold, 5);
}

void ApcGrid::turnPlayedDial(int dial, float by, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < 0 || dial >= kPlayedDials || adjustsHeldInputs([by](float level) { return level + by; }, ps)) return;
    if ((dial < kDialsOfAHold && turnsAMomentaryDial(dial, [by](float level) { return level + by; }, ps)) || adjustsHeldLoop(by, ps)) return;
    if (m_heldPage >= 0) {
        m_holdWasUsed = true;
        turnPageDial(m_heldPage, dial, by, ps, sampler, homeFx);
        return;
    }
    setBankDial(SoundBank::Dub, dial, heldDialValue(SoundBank::Dub, dial, ps, sampler, homeFx) + by, ps, sampler, homeFx);
}

float ApcGrid::playedDialValue(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (heldInput() >= 0) return inputLevel(heldInput(), ps);
    return dialValueBesideTheInputs(dial, ps, sampler, homeFx);
}

float ApcGrid::dialValueBesideTheInputs(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < kDialsOfAHold && heldRow()) return dialValue(dial, ps, sampler, homeFx);
    if (heldLoop() >= 0) return loopVolume(heldLoop(), ps);
    if (m_heldPage >= 0) return pageDialValue(m_heldPage, dial, ps, sampler, homeFx);
    return heldDialValue(SoundBank::Dub, dial, ps, sampler, homeFx);
}

int ApcGrid::stationPage() const {
    const int page = dialPage();
    return page == (int)SoundBank::Dub && m_synth ? (int)SoundBank::Synth : page;
}

float ApcGrid::pageDialValue(int page, int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (isHoldPage(page)) {
        const HoldDial& h = holdDialOf(page, dial);
        if (!h.there()) return 0.0f;
        const float forward = heldDialValue(h.forward.bank, h.forward.dial, ps, sampler, homeFx);
        return h.twoWays() ? 0.5f + 0.5f * (forward - heldDialValue(h.back.bank, h.back.dial, ps, sampler, homeFx)) : forward;
    }
    return page == kPlayDialPage ? m_play.dialValue(dial) : heldDialValue((SoundBank)page, dial, ps, sampler, homeFx);
}

void ApcGrid::turnPageDial(int page, int dial, float by, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < 0 || dial >= kFxKnobCount) return;
    TurnedDial& t = m_turnedDials[dial];
    const float shown = pageDialValue(page, dial, ps, sampler, homeFx);
    if (t.page != page || t.shown != shown) t.reached = shown;
    t.reached = std::clamp(t.reached + by, 0.0f, 1.0f);
    if (page == kPlayDialPage) m_play.turnDialHeld(dial, t.reached);
    else setPageDial(page, dial, t.reached, ps, sampler, homeFx);
    t.page = page;
    t.shown = pageDialValue(page, dial, ps, sampler, homeFx);
}

float ApcGrid::stationDialValue(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    return pageDialValue(stationPage(), dial, ps, sampler, homeFx);
}

void ApcGrid::turnStationDial(int dial, float by, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (adjustsHeldInputs([by](float level) { return level + by; }, ps) || adjustsHeldLoop(by, ps)) return;
    if (m_heldPage >= 0) m_holdWasUsed = true;
    turnPageDial(m_heldPage >= 0 ? m_heldPage : stationPage(), dial, by, ps, sampler, homeFx);
}

bool ApcGrid::letGoOfPage(int page) {
    if (m_heldPage != page) return false;
    m_heldPage = -1;
    return m_holdWasUsed;
}

int ApcGrid::heldLoop() const {
    const uint32_t loops = loopsInHand();
    for (int lp = 0; lp < kLooperCount; lp++) if (loops >> lp & 1u) return lp;
    return -1;
}

void ApcGrid::keepLoopAsBeforeTheHold(int looper, ParamStore& ps) {
    if (!m_looperHeld[looper] || !(m_loopsMeant >> looper & 1u) || (m_loopsAdjusted >> looper & 1u)) return;
    m_looperHoldErasable[looper] = false;
    m_loopsAdjusted |= 1u << looper;
    if (m_looperPlaying[looper] == m_looperPlayingBeforePress[looper]) return;
    m_looperPlaying[looper] = m_looperPlayingBeforePress[looper];
    setLooper(ps, looper, LooperField::Play, m_looperPlaying[looper] ? 1.0f : 0.0f);
}

bool ApcGrid::adjustsHeldLoop(float by, ParamStore& ps) {
    const int looper = heldLoop();
    if (looper < 0 || !m_looperHasContent[looper]) return false;
    turnLoopValue(looper, LoopValue::Level, std::clamp(loopVolume(looper, ps) + by, 0.0f, 1.0f), ps);
    return true;
}

void ApcGrid::synthDialTurned(int lane, float before, float now, ParamStore& ps) {
    const int move = synthMoveOf(lane);
    if (move < 0) return;
    m_synthMoves.standsAt(0, move, before);
    if (m_play.mode() == PlayMode::Sequence) {
        m_synthMoves.stand(0, move, now);
        return;
    }
    if (m_wholeLoopHeld) {
        quantiseHoldEnds(ps);
        m_synthMoves.flat(0, move, now, currentPressMicros());
    } else m_synthMoves.turned(0, move, now, newestPlayingLoop(), currentPressMicros());
    if (!m_synthMoves.takeUndoable()) return;
    noteUndoable(UndoKind::SynthMove);
    refreshUndoAvailable();
}

void ApcGrid::beginBaseUndo() {
    if (m_baseGestureHasUndo) return;
    for (auto& row : m_dialsBefore) for (DialBefore& d : row) d.known = false;
    m_playersBefore = {};
    m_effectsBeforeBase.reset();
    m_synthMovesBeforeBase.reset();
    m_baseGestureHasUndo = true;
}

void ApcGrid::letSynthMovesGo() {
    beginBaseUndo();
    if (!m_synthMoves.anyRepeats()) return;
    m_synthMovesBeforeBase = m_synthMoves.takeAll();
    noteUndoable(UndoKind::DialsToBase);
    refreshUndoAvailable();
}

void ApcGrid::everythingToBase(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    m_dubHeldSince.reset();
    endBuild();
    beginBackToBase();
    letSynthMovesGo();
    for (const SoundBank bank : { SoundBank::Dub, SoundBank::DubShift, SoundBank::Build, SoundBank::BuildHold, SoundBank::Cloud, SoundBank::CloudHold, kMixBank })
        for (int dial = 0; dial < kFxKnobCount; dial++) {
            const DialHome home = homeOf(bank, dial);
            if (home.bank == bank && home.dial == dial) dialToBase(bank, dial, ps, sampler, homeFx);
        }
    m_cloudFollows = false;
    keysAndInputsToBase(ps);
    if (!m_automation.rests()) {
        beginBaseUndo();
        m_effectsBeforeBase = m_automation.takeEverything();
        m_automation.tellEveryHost();
        noteUndoable(UndoKind::DialsToBase);
    }
    hushSynth();
    beginBackToBase();
    refreshUndoAvailable();
    fprintf(stderr, "[dials] everything back to base\n");
}

void ApcGrid::keysAndInputsToBase(ParamStore& ps) {
    const std::array<float, kApcInputRouteCount> levels{ inputLevel(0, ps), inputLevel(1, ps) };
    const bool levelled = std::any_of(levels.begin(), levels.end(), [](float level) { return level != kInputLevelAtUnity; });
    if (!m_harmony.isOn() && !levelled) return;
    beginBaseUndo();
    m_playersBefore = { true, m_harmony, levels };
    m_harmony = {};
    publishHarmony(ps);
    for (const char* name : kInputLevelParams) ps.setByName(name, kInputLevelAtUnity);
    noteUndoable(UndoKind::DialsToBase);
}

void ApcGrid::restoreKeysAndInputs(ParamStore& ps) {
    if (!m_playersBefore.known) return;
    m_harmony = m_playersBefore.harmony;
    publishHarmony(ps);
    for (int input = 0; input < kApcInputRouteCount; input++) ps.setByName(kInputLevelParams[input], m_playersBefore.levels[(size_t)input]);
    m_playersBefore = {};
}

void ApcGrid::dialToBase(SoundBank bank, int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < 0) return;
    const DialHome home = homeOf(bank, dial);
    const float base = baseOfDial(home.bank, home.dial);
    if (base < 0.0f) return;
    beginBaseUndo();
    DialBefore& before = m_dialsBefore[(int)home.bank][home.dial];
    if (!before.known) before = { true, heldDialValue(bank, dial, ps, sampler, homeFx) };
    setBankDial(bank, dial, base, ps, sampler, homeFx);
    noteUndoable(UndoKind::DialsToBase);
}

void ApcGrid::playedDialToBase(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial >= 0 && dial < kPlayedDials) dialToBase(SoundBank::Dub, dial, ps, sampler, homeFx);
}

void ApcGrid::stationDialToBase(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    const int page = stationPage();
    if (page == kPlayDialPage || dial < 0 || dial >= kFxKnobCount) return;
    if (!isHoldPage(page)) { dialToBase((SoundBank)page, dial, ps, sampler, homeFx); return; }
    for (const DialHome home : { holdDialOf(page, dial).forward, holdDialOf(page, dial).back }) dialToBase(home.bank, home.dial, ps, sampler, homeFx);
}

void ApcGrid::bankToBase(int bankNote, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    const auto toBase = [&](SoundBank bank, int dial) { dialToBase(bank, dial, ps, sampler, homeFx); };
    if (bankNote == kApcHoldBigMovesNote) cleanBigMoves(ps, sampler, homeFx);
    else if (bankNote == kMapEffectsHeldNote) cleanEffects(ps, sampler, homeFx);
    else if (bankNote == kApcBtnBuild) eachDialOfStation(FxBank::Build, true, toBase);
    else if (bankNote == kApcBtnCloud) eachDialOfStation(FxBank::Cloud, true, toBase);
    else for (int dial = 0; dial < kFxKnobCount; dial++) toBase(SoundBank::Dub, dial);
}

void ApcGrid::tempoToBase(LinkBridge* link) {
    if (!link || !isEmpty()) return;
    m_tappedBpm = 0.0;
    link->imposeTempo(120.0);
    link->resetTempoAuthority();
}

void ApcGrid::hushSynth() { if (m_synth) m_synth->allNotesOff(); }

void ApcGrid::faderPlacesAre(int source, const uint8_t* places) {
    if (source < 0 || source >= kFaderSources) return;
    const auto place = [&](int fader) { return std::min(kFaderTop, (int)places[fader] << 7); };
    FaderPlaces& now = m_faderPlaces[(size_t)source] = FaderPlaces{};
    now.synth[(size_t)SynthFader::Level] = place(0);
    now.allLoops = place(1);
    now.drums = place(2);
    now.synth[(size_t)SynthFader::Length] = place(3);
}

void ApcGrid::onUndo(ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    interruptHolds(-1);
    if (m_followsMap) undoNewest(true, ps, link, audio);
    else undoNewestOrRunningTake(0, ps, link, audio);
    refreshUndoAvailable();
}

int ApcGrid::secondPageOfTheStation() const {
    return (int)(m_activeBank == FxBank::Dub ? SoundBank::DubShift : m_activeBank == FxBank::Build ? SoundBank::BuildHold : SoundBank::CloudHold);
}

void ApcGrid::onNextStation(unsigned now_ms, ParamStore& ps) {
    selectStation(m_activeBank == FxBank::Dub ? FxBank::Build : m_activeBank == FxBank::Build ? FxBank::Cloud : FxBank::Dub, now_ms, ps);
}

void ApcGrid::onStopAllPress(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (stationIsHeld() && !m_followsMap) {
        interruptHolds(-1);
        m_holdWasUsed = true;
        m_cutByStopAll = true;
        onEffectKey((int)EffectKey::Cut, true, ps, audio ? audio->homeFx() : nullptr, kStopAllHolds);
        return;
    }
    if (!m_shift) {
        const bool justStopped = (m_stoppedTogether || m_stoppedPattern) && now_ms - m_stoppedAtMs < kNoSecondThoughtMs;
        if (!justStopped) onStopOrPlay(now_ms, ps, link, audio, false);
        return;
    }
    onStopImmediate(now_ms, ps, link, audio);
    m_stoppedTogether = 0;
    m_stoppedPattern = false;
}

void ApcGrid::onStopAllRelease(ParamStore& ps, Lv2Host* homeFx) {
    if (!std::exchange(m_cutByStopAll, false)) return;
    onEffectKey((int)EffectKey::Cut, false, ps, homeFx, kStopAllHolds);
}

void ApcGrid::onStopOrPlay(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio, bool startsAnyPattern) {
    uint32_t sounding = 0, recording = 0;
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (m_looperRecording[lp]) recording |= 1u << lp;
        if (m_looperHasContent[lp] && m_looperPlaying[lp]) sounding |= 1u << lp;
    }
    if (sounding || recording || m_play.patternRuns()) {
        m_stoppedPattern = m_play.patternRuns();
        onStopImmediate(now_ms, ps, link, audio);
        m_stoppedTogether = sounding | recording;
        m_stoppedAtMs = now_ms;
        return;
    }
    interruptHolds(-1);
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (!(m_stoppedTogether >> lp & 1u) || !m_looperHasContent[lp] || m_looperRecording[lp]) continue;
        m_looperPlaying[lp] = true;
        setLooper(ps, lp, LooperField::Play, 1.0f);
    }
    if (m_play.hasPattern() && (startsAnyPattern || m_stoppedPattern)) m_play.resumePattern();
    updateLocalTransport(link);
}

void ApcGrid::onPunchPress(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (m_punchedLooper >= 0) return;
    int looper = m_followsMap ? nextEmptyLoop() : -1;
    if (m_followsMap) {
        bool finished = false;
        for (int lp = 0; lp < kLooperCount; lp++) finished = finished || (m_looperRecording[lp] && m_looperFinishTargetPending[lp] <= 0.0f);
        if (finished) finishRunningTakes(now_ms, ps, link, audio);
        else if (looper >= 0) {
            m_punchedLooper = looper;
            onPadPress(kApcLooperNote(looper), now_ms, ps, link, audio);
        }
        return;
    }
    for (int lp = 0; lp < kLooperCount && looper < 0; lp++) if (m_looperRecording[lp]) looper = lp;
    for (int lp = 0; lp < kLooperCount && looper < 0; lp++) if (!m_looperHasContent[lp]) looper = lp;
    if (looper < 0) return;
    m_punchedLooper = looper;
    onPadPress(kApcLooperNote(looper), now_ms, ps, link, audio);
}

void ApcGrid::onPunchRelease(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio) {
    if (m_punchedLooper >= 0) onPadRelease(kApcLooperNote(m_punchedLooper), now_ms, ps, link, audio);
    m_punchedLooper = -1;
}

bool ApcGrid::isEmpty() const {
    for (int lp = 0; lp < kLooperCount; lp++) if (m_looperHasContent[lp] || m_looperRecording[lp]) return false;
    return true;
}

void ApcGrid::turnDialBy(int dial, int steps, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (dial < 0 || dial >= kFxKnobCount) return;
    TurnedDial& t = m_turnedDials[dial];
    if (adjustsHeldInputs([steps](float level) { return level + (float)steps / 127.0f; }, ps)) return;
    const float shown = dialValue(dial, ps, sampler, homeFx);
    if (t.page != dialPage() || t.shown != shown) t.reached = shown;
    t.reached = std::clamp(t.reached + (float)steps / 127.0f, 0.0f, 1.0f);
    setDial(dial, t.reached, ps, sampler, homeFx);
    t.page = dialPage();
    t.shown = dialValue(dial, ps, sampler, homeFx);
}

void ApcGrid::followPattern(NoteSequencer* sequencer, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    m_play.attach(sequencer);
    m_play.follow([&](int lane, float v) {
        if (!m_silentLanes.test((size_t)lane) && !(synthMoveOf(lane) >= 0 && m_synthMoves.repeats(0, synthMoveOf(lane)))) applyBankDial(soundLaneBank(lane), soundLaneDial(lane), v, ps, sampler, homeFx);
    });
}

static unsigned nonZeroDeadline(unsigned now_ms, unsigned windowMs) {
    unsigned d = now_ms + windowMs;
    return d != 0 ? d : 1;
}

void ApcGrid::selectStation(FxBank station, unsigned now_ms, ParamStore& ps) {
    m_visit = {};
    m_play.releaseDials();
    m_synthKnobs = false;
    m_activeBank = station;
    setParam(ps, GridParam::FxBank, (float)m_activeBank);
    m_dubShiftMode = station == FxBank::Dub && m_shift;
    m_samplerPage = station == FxBank::Build && m_shift;
    m_bankFlashWhich = station;
    m_bankFlashReleaseAt = nonZeroDeadline(now_ms, kBankFlashMs);
}

void ApcGrid::holdStation(FxBank station, int page, unsigned now_ms) {
    holdPage(page);
    m_pressedStation = station;
    m_stationHold = padHoldFrom(now_ms);
    m_stationHeldByRadio = m_pressesComeByRadio;
}

static int pageOfTheHeld(FxBank station) {
    return station == FxBank::Dub ? ApcGrid::kEffectsPage : (int)(station == FxBank::Build ? SoundBank::BuildHold : SoundBank::CloudHold);
}

void ApcGrid::onStationPress(FxBank station, unsigned now_ms, ParamStore& ps) {
    interruptHolds(-1);
    if (m_shift && station == FxBank::Cloud && m_synth && m_synth->ready()) {
        onSynthGesture(ps);
        return;
    }
    if (m_shift && station == FxBank::Build) {
        selectStation(station, now_ms, ps);
        return;
    }
    if (m_shift && station == FxBank::Dub) {
        selectStation(station, now_ms, ps);
        if (!m_pressesComeByRadio) m_dubHeldSince = now_ms;
        return;
    }
    m_effectsDown = station == FxBank::Dub;
    holdStation(station, pageOfTheHeld(station), now_ms);
}

void ApcGrid::onStationRelease(FxBank station, unsigned now_ms, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (station == FxBank::Dub) {
        m_dubHeldSince.reset();
        m_effectsDown = false;
        calmRunawayEchoes(ps);
    }
    if (m_pressedStation != station) return;
    m_pressedStation.reset();
    const int page = pageOfTheHeld(station);
    if (m_heldPage != page || letGoOfPage(page)) return;
    const bool endsABuild = station == FxBank::Build && m_ride.runs();
    if (endsABuild) endBuild();
    if (dialPage() != (int)(station == FxBank::Dub ? SoundBank::Dub : station == FxBank::Build ? SoundBank::Build : SoundBank::Cloud)) {
        selectStation(station, now_ms, ps);
        return;
    }
    if (station == FxBank::Dub) return;
    const bool dropped = station == FxBank::Build ? m_droppedBuild.dropped : m_droppedCloud.dropped;
    if (endsABuild && (dropped || !stationSounds(station))) return;
    if (dropped) bringStationBack(station, true, ps, sampler, homeFx);
    else dropStation(station, true, ps, sampler, homeFx);
}

void ApcGrid::onBigMovesRelease(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx) {
    if (m_heldPage != kBigMovesPage || letGoOfPage(kBigMovesPage)) return;
    cleanBigMoves(ps, sampler, homeFx);
}

static int shuffleButtonIndex(int note) {
    for (int i = 0; i < 4; i++)
        if (note == kApcBeatPadNotes[i]) return i;
    return -1;
}
void ApcGrid::onShuffleButtonPress(int note, ParamStore& ps, LinkBridge* link) {
    interruptHolds(note);
    if (pressesTheShelf(note, ps)) return;
    if (m_shift && note == kApcBeatPadNotes[0]) {
        onTapTempo(currentPressMicros(), link);
        return;
    }
    if (stationIsHeld() && note == kApcBeatPadNotes[0]) {
        m_holdWasUsed = true;
        onStageSwitch((int)StageSwitch::FromTheTop, ps);
        return;
    }
    int i = shuffleButtonIndex(note);
    if (i < 0) return;
    if (i > 0 && buildLengthsAreOffered()) {
        startBuild(i - 1);
        return;
    }
    if (i == 0 && !m_followsMap) m_metronomePress = { true, false, m_shuffleMode, link };
    m_shuffleMode = (m_shuffleMode == i + 1) ? 0 : i + 1;
    setParam(ps, GridParam::ShuffleMode, (float)m_shuffleMode);
}
void ApcGrid::onShuffleButtonRelease(int note, ParamStore&) {
    m_shelfPads.reset((size_t)note);
    if (note == kApcBeatPadNotes[0]) m_metronomePress = {};
}
void ApcGrid::onAutomationPress(unsigned now_ms) {
    interruptHolds(-1);
    m_automation.press(now_ms, !m_shift);
}
void ApcGrid::onAutomationRelease(unsigned now_ms) { m_automation.release(now_ms); }
void ApcGrid::onAutomationHeld(bool down, unsigned now_ms) {
    if (!down) {
        m_automation.release(now_ms);
        return;
    }
    interruptHolds(-1);
    m_automation.press(now_ms, false);
}
void ApcGrid::onLoopMeant(int looper, bool down) {
    if (down) m_automation.mean(looper);
    else m_automation.letGo(looper);
}

void ApcGrid::onInputPad(int input, bool down, ParamStore& ps) {
    if (input < 0 || input >= kApcInputRouteCount) return;
    InputPad& pad = m_inputPads[input];
    if (down) {
        pad = { true, soundGoesIntoATake(), false };
        if (!pad.switchesOnRelease) switchInputRoute(input, ps);
        return;
    }
    const bool switchesNow = pad.held && pad.switchesOnRelease && !pad.turned;
    pad = {};
    if (switchesNow) switchInputRoute(input, ps);
}

bool ApcGrid::soundGoesIntoATake() const { return std::any_of(std::begin(m_looperRecording), std::end(m_looperRecording), [](bool records) { return records; }); }

int ApcGrid::heldInput() const {
    for (int input = 0; input < kApcInputRouteCount; input++) if (m_inputPads[input].held) return input;
    return -1;
}

float ApcGrid::inputLevel(int input, ParamStore& ps) const { return ps.get(kInputLevelParams[input], kInputLevelAtUnity); }

bool ApcGrid::adjustsHeldInputs(const std::function<float(float)>& turned, ParamStore& ps) {
    if (heldInput() < 0) return false;
    for (int input = 0; input < kApcInputRouteCount; input++) {
        InputPad& pad = m_inputPads[input];
        if (!pad.held) continue;
        if (!pad.turned && !pad.switchesOnRelease && !soundGoesIntoATake()) switchInputRoute(input, ps);
        pad.turned = true;
        const float before = inputLevel(input, ps), now = std::clamp(turned(before), 0.0f, 1.0f);
        const bool crossesUnity = (before - kInputLevelAtUnity) * (now - kInputLevelAtUnity) < 0.0f;
        ps.setByName(kInputLevelParams[input], crossesUnity ? kInputLevelAtUnity : now);
    }
    return true;
}

void ApcGrid::switchInputRoute(int input, ParamStore& ps) {
    if (input < 0 || input >= kApcInputRouteCount) return;
    const bool forced = inputsForcedRecordable(ko2DeviceMatchConfig(), audioDeviceConfig());
    m_inputRecordable[input] = toggledInputRecordable(m_inputRecordable[input], forced);
    setParam(ps, inputRecordableParam(input), m_inputRecordable[input] ? 1.0f : 0.0f);
    if (!forced) storeInputRecordable(m_inputRecordable);
    fprintf(stderr, "[input-route] input%d %s%s\n", input + 1,
            m_inputRecordable[input] ? "recordable" : "passthrough-only",
            forced ? " (KO2 is the audio interface)" : "");
}

void ApcGrid::followInputRoutes(ParamStore& ps) {
    const bool forced = inputsForcedRecordable(ko2DeviceMatchConfig(), audioDeviceConfig());
    if (forced == m_inputsForced) return;
    m_inputsForced = forced;
    bool modes[kApcInputRouteCount];
    loadInputModes(modes, kApcInputRouteCount, inputRecordableDefaults(), ko2DeviceMatchConfig(), audioDeviceConfig(), runStateFile("input_modes").c_str());
    for (int c = 0; c < kApcInputRouteCount; c++) {
        m_inputRecordable[c] = modes[c];
        setParam(ps, inputRecordableParam(c), m_inputRecordable[c] ? 1.0f : 0.0f);
    }
    fprintf(stderr, "[input] audio interface changed: %s\n",
            forced ? "KO2 is the audio interface, both inputs forced processed-looped" : "inputs restored to the stored modes");
}

ApcGrid::SessionBeat ApcGrid::sessionBeat(const LinkBridge* link) const {
    if (const LinkBridge::BeatNow now = link ? link->beatNow() : LinkBridge::BeatNow{}; now.valid) return { true, now.beat, now.bpm };
    return { m_loopBeat.runs(), m_loopBeat.at(m_beatAskedAtMicros), m_loopBeat.bpm() };
}

void ApcGrid::hearTheLoops(const GridTelemetry& telemetry, ParamStore& ps) {
    m_beatAskedAtMicros = telemetry.atMicros;
    const int master = (int)getParam(ps, GridParam::MasterLooper);
    const double beats = getParam(ps, GridParam::RecordedBeats), length = getParam(ps, GridParam::MasterLen);
    if (master < 0 || master >= kLooperCount || !telemetry.looperReadPos || m_masterLenSamples == 0 || beats <= 0.0 || length <= 1.0 || telemetry.looperWrapLen[master] <= 1.0f) return m_loopBeat.lose();
    const double beatLength = length / beats;
    m_loopBeat.hear(telemetry.atMicros, telemetry.looperReadPos[master] / beatLength, telemetry.looperWrapLen[master] / beatLength, getParam(ps, GridParam::RecordedBpm));
}

bool ApcGrid::takesForTheLanding(int note) {
    if (!m_landing.collects() || m_followsMap || m_shift || m_masterLenSamples == 0) return false;
    const int row = note / kApcCols, col = note % kApcCols;
    const int looper = gridLooperIndex(row, col), preset = gridPresetIndex(row, col);
    if (looper >= 0 && m_looperHasContent[looper] && !m_looperRecording[looper]) m_landing.turn(looper);
    else if (preset >= 0 && m_presets.hasArrangement(preset)) m_landing.choose(preset);
    else return false;
    m_landingPads.set((size_t)note);
    return true;
}

void ApcGrid::quantisePadLetGo(ParamStore& ps, LinkBridge* link) {
    m_wholeLoopHeld = m_quantiseIsHeld = false;
    if (!m_landing.collects()) return;
    m_beatAskedAtMicros = std::max(m_beatAskedAtMicros, currentPressMicros());
    const SessionBeat now = sessionBeat(link);
    m_landing.letGo(now.beat);
    if (!m_landing.waits()) return;
    if (!now.valid) landNow(ps);
    else if (m_ride.runs()) m_landing.landAt(m_ride.endBeat());
}

void ApcGrid::landNow(ParamStore& ps) {
    uint32_t mask = 0;
    for (int looper = 0; looper < kLooperCount; looper++) if (looperPlaysAfterTheLanding(looper)) mask |= 1u << looper;
    applyMask(mask, ps);
    m_landing.forget();
}

void ApcGrid::startBuild(int length) {
    if (length < 0 || length >= kRideLengths || m_masterLenSamples == 0) return;
    m_holdWasUsed = true;
    m_rideAsked = kRideBars[length];
}

void ApcGrid::endBuild() {
    m_rideAsked = 0;
    if (m_ride.runs()) m_rideEnds = true;
}

void ApcGrid::followRideAndLanding(unsigned now_ms, ParamStore& ps, LinkBridge* link, Lv2Host* homeFx) {
    const auto order = [&](double beatsLeft) {
        m_rideOrder++;
        if (homeFx) Lv2Host::setControlFast(lv2KnobHandles().of(*homeFx, "build/ride"), rideOrder(m_rideOrder, beatsLeft));
    };
    const bool anything = m_rideAsked || m_rideEnds || m_ride.runs() || m_landing.waits();
    if (!anything) return;
    const SessionBeat now = sessionBeat(link);
    m_lastBeat = now.beat;
    m_lastBpm = now.valid ? now.bpm : 0.0;
    m_lastBeatMs = now_ms;
    if (!now.valid || m_masterLenSamples == 0) {
        m_rideAsked = 0;
        m_rideEnds = m_rideEnds || m_ride.runs();
    }
    if (std::exchange(m_rideEnds, false)) {
        m_ride.end();
        order(0.0);
        if (m_landing.waits()) landNow(ps);
    }
    if (const int bars = std::exchange(m_rideAsked, 0)) {
        m_ride.start(now.beat, bars);
        order(m_ride.endBeat() - now.beat);
        m_landing.landAt(m_ride.endBeat());
    }
    if (m_landing.isDue(now.beat, now.bpm)) landNow(ps);
    m_ride.follow(now.beat);
    m_rideBarsLeft = m_ride.barsLeft(now.beat);
    if (const int bars = (int)std::ceil(m_rideBarsLeft); bars != m_barsSaid) setParam(ps, GridParam::BarsToTheDrop, (float)(m_barsSaid = bars));
}

void ApcGrid::quantiseHoldEnds(ParamStore& ps) {
    if (std::exchange(m_quantiseIsHeld, false)) onQuantModePadPress(ps);
}

void ApcGrid::onQuantModePadPress(ParamStore& ps) {
    m_quantAllBeats = !m_quantAllBeats;
    setParam(ps, GridParam::QuantAllBeats, m_quantAllBeats ? 1.0f : 0.0f);
    storeQuantAllBeats(m_quantAllBeats);
    fprintf(stderr, "[quant] %s\n", m_quantAllBeats ? "accept-all-beats" : "exponent-list");
}

void ApcGrid::onSidechainLooperToggle(int looper, ParamStore& ps) {
    if (looper < 0 || looper >= kLooperCount) return;
    m_looperIsSidechainSource[looper] = !m_looperIsSidechainSource[looper];
    setLooper(ps, looper, LooperField::SidechainSrc, m_looperIsSidechainSource[looper] ? 1.0f : 0.0f);
    m_holdWasUsed = true;
}

}

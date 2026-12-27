#include "grid_dispatch.h"
#include "looper_commands.h"
#include "../../src/dsp/audio_thread.h"
#include "../../src/dsp/looper_desk.h"
#include "../../src/dsp/sample_pool.h"
#include "../../src/dsp/surge_synth.h"
#include "../../src/host/lv2_host.h"
#include "../../src/link/link_bridge.h"
#include "../../src/link/peer_grid.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace aloop;

namespace {
AudioThread::Telemetry g_seen;
int failures = 0;
bool g_weOwnTheTempo = false;
LinkSnapshot g_session;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}
}

namespace aloop {
int activeSampleRate() { return 48000; }
PerformanceStore* AudioThread::performances() { return nullptr; }
int AudioThread::blockSizeSamples() const { return 64; }
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const { return g_seen; }
Sampler* AudioThread::sampler() const { return nullptr; }
SurgeSynth* AudioThread::synth() const { return nullptr; }
Lv2Host* AudioThread::homeFx() const { return nullptr; }
LinkBridge::LinkBridge() {}
LinkBridge::~LinkBridge() {}
void LinkBridge::imposeTempo(double) { g_weOwnTheTempo = true; }
void LinkBridge::resetTempoAuthority() { g_weOwnTheTempo = false; }
void LinkBridge::setLocalTransportPlaying(bool) {}
LinkBridge::BeatNow LinkBridge::beatNow() const { return {}; }
LinkSnapshot LinkBridge::audioRead() const { return g_session; }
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
constexpr int kPollEveryBlocks = 5;
constexpr int kFirstLoopPad = 2;
constexpr long kSecond = 48000;

struct ZoneUI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    void openVerticalBox(const char* l) { path.push_back(l); }
    void closeBox() { path.pop_back(); }
    void put(const char* l, float* z) { zones[path.back() + "/" + l] = z; }
    void addButton(const char* l, float* z) { put(l, z); }
    void addCheckButton(const char* l, float* z) { put(l, z); }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { put(l, z); }
    void addHorizontalBargraph(const char* l, float* z, float, float) { put(l, z); }
};

float played(long t) {
    const uint32_t mixed = (uint32_t)(t * 2654435761ull >> 7) ^ (uint32_t)t * 40503u;
    return 0.6f * ((float)(mixed & 0xffff) / 65536.0f - 0.5f);
}

struct Box {
    std::unique_ptr<ParamStore> params = std::make_unique<ParamStore>();
    std::unique_ptr<ApcGrid> grid;
    std::unique_ptr<LoopEngine> engine = std::make_unique<LoopEngine>(&samplePool());
    std::unique_ptr<LooperDesk> desk = std::make_unique<LooperDesk>(&samplePool(), 48000);
    AudioThread audio;
    LinkBridge link;
    ZoneUI ui;
    std::vector<float> in = std::vector<float>(kN), sum = std::vector<float>(kN);
    std::vector<double> phase = std::vector<double>(kN);
    std::vector<float> solo = std::vector<float>((size_t)LoopEngine::kLoopers * kN);
    int heard = -1;
    double ph = 0.0;
    float masterBefore = 0.0f;
    long t = 0, block = 0;
    long armedAt[LoopEngine::kLoopers] = {};
    bool recBefore[LoopEngine::kLoopers] = {};

    Box() {
        LooperCommand c;
        while (looperCommands().pop(c)) {}
        g_seen = {};
        ApcGrid::bindAll(*params);
        grid = std::make_unique<ApcGrid>();
        engine->buildUserInterface(&ui);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            LooperDesk::Zones z;
            z.rec = zone(lp, "rec");
            z.finishReq = zone(lp, "finishreq");
            z.finishTarget = zone(lp, "finishtarget");
            z.erase = zone(lp, "erase");
            desk->bind(lp, z);
        }
    }
    unsigned ms() const { return 10000u + (unsigned)(t / 48); }
    float* zone(int lp, const char* f) { char k[32]; std::snprintf(k, sizeof k, "looper%2d/%s", lp, f); return ui.zones.at(k); }
    float param(int lp, const char* f) const { char k[32]; std::snprintf(k, sizeof k, "looper%d/%s", lp, f); return params->get(k); }
    float masterLen() const { return params->get("cmd/master_len"); }

    template <typename Each>
    void step(Each each) {
        if (block++ % kPollEveryBlocks == 0)
            grid->pollHolds(ms(), GridTelemetry{ g_seen.looperWriteIdx, g_seen.looperStateFlags, g_seen.looperWrapLen, 0.0f }, *params, &link, &audio);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            for (const char* f : { "rec", "finishreq", "finishtarget", "erase" }) *zone(lp, f) = 0.0f;
            *zone(lp, "play") = param(lp, "play");
            *zone(lp, "latencybias") = param(lp, "latencybias");
        }
        desk->beginBlock(*engine, kN, looperCommands());
        const float master = masterLen();
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            const bool rec = *zone(lp, "rec") > 0.5f;
            if (rec && !recBefore[lp]) armedAt[lp] = t;
            recBefore[lp] = rec;
        }
        if (master <= 0.0f) ph = 0.0;
        else if (masterBefore <= 0.0f) {
            const int looper = (int)params->get("cmd/master_looper");
            ph = std::fmod((double)(looper < 0 ? t : t - armedAt[looper]), (double)master);
        }
        masterBefore = master;
        for (int i = 0; i < kN; i++) {
            in[(size_t)i] = played(t + i);
            phase[(size_t)i] = ph;
            if (master > 0.0f && (ph += 1.0) >= master) ph -= master;
        }
        desk->adoptRestores(*engine, phase[0]);
        LoopEngine::Inputs li{ in.data(), phase.data(), desk->clearAll(), 1.0f, 1.0f, master, 0.0f, params->get("cmd/recorded_beats"), 0.0f };
        li.masterLooper = (int)params->get("cmd/master_looper");
        float* solos[LoopEngine::kLoopers];
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) solos[lp] = &solo[(size_t)lp * kN];
        engine->compute(kN, li, sum.data(), solos);
        desk->noteMasterPhase(phase[kN - 1]);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            g_seen.looperWriteIdx[lp] = *zone(lp, "writeidx");
            g_seen.looperStateFlags[lp] = *zone(lp, "stateflagsdiag");
            g_seen.looperWrapLen[lp] = *zone(lp, "wraplen");
        }
        for (int i = 0; i < kN; i++) each(t + i, heard < 0 ? sum[(size_t)i] : solo[(size_t)heard * kN + (size_t)i]);
        t += kN;
    }
    void run(double seconds) { for (const long end = t + (long)(seconds * kSecond); t < end;) step([](long, float) {}); }
    void press(int note) {
        grid->onPadPress(note, ms(), *params, &link, &audio);
        run(0.04);
        grid->onPadRelease(note, ms(), *params, &link, &audio);
    }
    void loopPad(int lp) { press(kFirstLoopPad + lp); }
    void holdToErase(int lp) {
        grid->onPadPress(kFirstLoopPad + lp, ms(), *params, &link, &audio);
        run(kLoopEraseMs / 1000.0 + 0.2);
        grid->onPadRelease(kFirstLoopPad + lp, ms(), *params, &link, &audio);
        run(0.5);
    }
    bool recording(int lp) const { return engine->takeState(lp) == LoopEngine::TakeState::Recording; }
    double length(int lp) { return *zone(lp, "wraplen"); }

    double worstAgainstWhatWasPlayed(int lp, double seconds) {
        const double len = length(lp);
        const double bias = param(lp, "latencybias");
        double worst = 0.0;
        heard = lp;
        for (const long end = t + (long)(seconds * kSecond); t < end;)
            step([&](long at, float out) {
                const double into = std::fmod((double)(at - armedAt[lp]) + bias, len);
                if (into > LoopEngine::kSeam) worst = std::max(worst, (double)std::fabs(out - played(armedAt[lp] + (long)into)));
            });
        heard = -1;
        return worst;
    }
};

void aTakeLeftRunning() {
    Box box;
    box.loopPad(0);
    box.run(59.0);
    check(box.recording(0), "a first take still records after 59 s");
    box.run(2.0);
    check(!box.recording(0) && box.param(0, "play") > 0.5f, "left running, it closes itself after a minute and plays");
    check(box.length(0) == (double)LoopEngine::kLongestLoop && box.masterLen() == (float)LoopEngine::kLongestLoop, "the loop is the whole minute");
    const double worst = box.worstAgainstWhatWasPlayed(0, 61.0);
    char text[96];
    std::snprintf(text, sizeof text, "a whole turn is what was played, off by %.6f at most", worst);
    check(worst < 1e-4, text);
    box.holdToErase(0);
    box.loopPad(0);
    box.run(0.5);
    check(box.recording(0) && box.param(0, "play") < 0.5f, "a new take after it is not closed by the old take's length");
    box.run(5.5);
    box.loopPad(0);
    box.run(0.5);
    check(std::fabs(box.length(0) - 6.08 * kSecond) < 0.05 * kSecond && box.masterLen() == (float)box.length(0), "and keeps its own length");
}

void aTakeOverAnErasedOne() {
    Box box;
    box.loopPad(0);
    box.run(4.0);
    box.loopPad(0);
    box.run(1.0);
    const double before = box.length(0);
    box.holdToErase(0);
    check(box.masterLen() == 0.0f, "erasing the only loop ends its length");
    box.loopPad(0);
    box.run(9.0);
    box.loopPad(0);
    box.run(0.5);
    check(box.length(0) > before + 4.0 * kSecond && box.worstAgainstWhatWasPlayed(0, 10.0) < 1e-4, "the next first take is kept whole");
}

void theTempoIsOursUntilTheLastLoopGoes() {
    Box box;
    box.loopPad(0);
    box.run(4.0);
    box.loopPad(0);
    box.run(1.0);
    box.loopPad(1);
    box.run(4.0);
    box.loopPad(1);
    box.run(6.0);
    check(g_weOwnTheTempo, "a first loop owns the tempo");
    box.holdToErase(1);
    check(g_weOwnTheTempo && box.masterLen() > 0.0f, "erasing one of two loops keeps the tempo ours");
    box.holdToErase(0);
    check(box.masterLen() == 0.0f && !g_weOwnTheTempo, "erasing the last loop gives the tempo back to the session, so an empty slave follows peers again");
}

void aPeerHolds(double beats) {
    g_session = {};
    g_session.bpm = 120.0;
    g_session.synced = true;
    g_session.phaseValid = true;
    g_session.loopQuantumBeats = beats;
    peerGridCell().writeExclusive({ 120.0, beats, peerGridNowMicros() + 3600000000LL });
}

void noPeerHoldsAGrid() {
    g_session = {};
    peerGridCell().writeExclusive({});
}

void anEmptyBankTakesAPeersGrid() {
    for (const bool announced : { true, false }) {
        announced ? aPeerHolds(4.0) : noPeerHoldsAGrid();
        g_weOwnTheTempo = false;
        Box box;
        box.run(0.7);
        box.loopPad(0);
        box.run(2.3);
        box.loopPad(0);
        box.run(3.0);
        if (!announced) {
            check(g_weOwnTheTempo && box.masterLen() != 96000.0f, "with no peer announcing a grid, the first take is the master as before");
            continue;
        }
        check(box.masterLen() == 96000.0f && box.param(0, "play") > 0.5f, "an empty bank takes the four beats its peer announces");
        check(!g_weOwnTheTempo, "and claims no tempo for its own take");
        check(box.length(0) == 96000.0, "its take is quantised against the peer's phrase");
        check(box.worstAgainstWhatWasPlayed(0, 4.0) < 1e-4, "and plays on the grid from its own press");
        box.holdToErase(0);
        check(box.masterLen() == 0.0f, "erasing it empties the bank again");
    }
    aPeerHolds(4.0);
    {
        Box cleared;
        cleared.loopPad(0);
        cleared.run(2.3);
        cleared.loopPad(0);
        cleared.run(1.0);
        cleared.grid->onClearAll(cleared.ms(), true, *cleared.params, &cleared.link, &cleared.audio);
        cleared.run(0.1);
        cleared.grid->onClearAll(cleared.ms(), false, *cleared.params, &cleared.link, &cleared.audio);
        cleared.run(1.0);
        check(cleared.masterLen() == 0.0f, "a clear all drops a borrowed grid");
        keptLoops().cleared.store(1u);
        g_weOwnTheTempo = false;
        cleared.grid->onUndo(*cleared.params, &cleared.link, &cleared.audio);
        check(cleared.masterLen() == 96000.0f && !g_weOwnTheTempo, "and undoing it brings the grid back without claiming the tempo");
        keptLoops().cleared.store(0u);
    }
    Box box;
    box.loopPad(0);
    box.run(1.0);
    check(box.recording(0) && box.masterLen() == 96000.0f, "a take still recording keeps the grid it borrowed");
    box.grid->dropRunningTake(box.ms(), *box.params, &box.link, &box.audio);
    box.run(1.5);
    check(!box.recording(0) && box.masterLen() == 0.0f, "and throwing that take away lets the grid go");
    g_weOwnTheTempo = false;
    keptLoops().erased.store(1u);
    box.grid->undoPad(kFirstLoopPad, *box.params, &box.link, &box.audio);
    check(box.masterLen() == 96000.0f && !g_weOwnTheTempo, "bringing it back brings the borrowed grid back without claiming the tempo");
    keptLoops().erased.store(0u);
    noPeerHoldsAGrid();
}

void aLaterTakeNearTheLimit() {
    Box box;
    box.press(kApcQuantModePadNote);
    box.loopPad(0);
    box.run(3.96);
    box.loopPad(0);
    box.run(1.0);
    box.loopPad(1);
    box.run(58.5);
    box.loopPad(1);
    box.run(3.0);
    const double phrases = box.length(1) / box.masterLen();
    char text[96];
    std::snprintf(text, sizeof text, "58.5 s over a 4 s loop with all beats ends as %.4f whole loops", phrases);
    check(!box.recording(1) && phrases > 13.0 && std::fabs(phrases - std::round(phrases)) < 1e-3, text);
    box.loopPad(2);
    box.run(62.0);
    check(!box.recording(2) && box.length(2) <= (double)LoopEngine::kLongestLoop && box.param(2, "play") > 0.5f, "a later take left running closes itself on the grid");
}

void checkPlayedFromItsPress(Box& box, int lp, const char* what) {
    const double worst = box.worstAgainstWhatWasPlayed(lp, 2.0 * box.length(lp) / kSecond);
    char text[160];
    std::snprintf(text, sizeof text, "%s: loop %d plays what was played from its press, off by %.6f at most", what, lp, worst);
    check(box.param(lp, "play") > 0.5f && worst < 1e-4, text);
}

void aTakeThatOutlivesItsGrid() {
    Box box;
    box.loopPad(0);
    box.run(2.0);
    box.loopPad(0);
    box.run(3.1);
    box.loopPad(1);
    box.run(0.7);
    box.holdToErase(0);
    check(box.masterLen() == 0.0f && box.recording(1), "erasing the only finished loop ends the grid while another take records");
    box.run(1.0);
    box.loopPad(1);
    box.run(1.0);
    checkPlayedFromItsPress(box, 1, "a take that outlives its grid");
}

void twoTakesBegunBeforeAnyGrid(int first) {
    Box box;
    box.loopPad(0);
    box.run(0.7);
    box.loopPad(1);
    box.run(1.3);
    box.loopPad(first);
    box.run(2.9);
    box.loopPad(1 - first);
    box.run(6.0);
    const char* what = first == 0 ? "two takes before any grid, the older ends first" : "two takes before any grid, the younger ends first";
    checkPlayedFromItsPress(box, 0, what);
    checkPlayedFromItsPress(box, 1, what);
}

double shiftAgainstItsPress(Box& box, int lp) {
    const double len = box.length(lp);
    const double due = std::fmod((double)(box.t - 1 - box.armedAt[lp]) + box.param(lp, "latencybias"), len);
    return std::fmod(box.engine->readPosition(lp) - due + 2.0 * len, len);
}

void aTakeRunningAsUndoBringsTheGridBack() {
    Box box;
    box.loopPad(0);
    box.run(2.0);
    box.loopPad(0);
    box.run(3.1);
    box.loopPad(1);
    box.run(2.0);
    box.loopPad(1);
    box.run(1.3);
    box.holdToErase(0);
    box.loopPad(0);
    box.run(0.7);
    box.holdToErase(1);
    check(box.masterLen() == 0.0f && box.recording(0), "erasing the other loop ends the grid while the first pad records again");
    box.grid->followTheMap(true);
    box.grid->onUndo(*box.params, nullptr, &box.audio);
    box.grid->followTheMap(false);
    box.run(1.0);
    check(box.masterLen() > 0.0f && box.recording(0), "the mapped undo key brings the erased loop and its grid back while the take records");
    box.loopPad(0);
    box.run(3.0);
    const double grid = box.masterLen();
    const double apart = std::fmod(shiftAgainstItsPress(box, 0) - shiftAgainstItsPress(box, 1) + 3.0 * grid, grid);
    char text[128];
    std::snprintf(text, sizeof text, "the take and the loop undo brought back keep their places to each other, off by %.1f samples", std::min(apart, grid - apart));
    check(grid > 0.0 && std::min(apart, grid - apart) < 2.0, text);
}

void aTargetBeyondTheBuffer() {
    Box box;
    pushLooperCommand(LooperCommand::Kind::Arm, 0);
    box.run(60.5);
    pushLooperCommand(LooperCommand::Kind::Finish, 0, (float)LoopEngine::kMaxLen);
    box.run(0.1);
    check(!box.recording(0) && box.engine->takeState(0) == LoopEngine::TakeState::Settled, "a finish beyond the buffer still ends the take");
}
}

int main() {
    setenv("ALOOP_RUN_DIR", "/dev/null/aloop", 1);
    unsetenv("ALOOP_SHARED_POOL");
    samplePoolConfigure(128u * 1024u * 1024u);
    aTakeLeftRunning();
    aTakeOverAnErasedOne();
    theTempoIsOursUntilTheLastLoopGoes();
    anEmptyBankTakesAPeersGrid();
    aLaterTakeNearTheLimit();
    aTargetBeyondTheBuffer();
    aTakeThatOutlivesItsGrid();
    twoTakesBegunBeforeAnyGrid(0);
    twoTakesBegunBeforeAnyGrid(1);
    aTakeRunningAsUndoBringsTheGridBack();
    std::printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

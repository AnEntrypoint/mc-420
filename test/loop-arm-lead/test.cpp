#include "../../src/dsp/arm_lead.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using aloop::ArmLeads;
using aloop::LoopEngine;
using aloop::LooperCommand;
using aloop::LooperDesk;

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

static int failures = 0;
static void expect(const std::string& what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) failures++;
}

constexpr int kN = 64;
constexpr int kHistoryBlocks = 80;
constexpr long kTarget = 8000;
constexpr int kRecordBlocks = 12;
constexpr int kSettleBlocks = 200;

static float inputAt(long s) { return (float)(s % 20011 + 1); }

struct Rig {
    std::unique_ptr<LoopEngine> engine = std::make_unique<LoopEngine>(&aloop::samplePool());
    ZoneUI ui;
    std::vector<float> in = std::vector<float>(kN), sum = std::vector<float>(kN);
    std::vector<double> phase = std::vector<double>(kN);
    std::vector<float> heard;
    double masterLen;
    double ph;
    long t = 0;

    Rig(double len, double startPhase) : masterLen(len), ph(startPhase) { engine->buildUserInterface(&ui); }
    float* zone(const char* field) { return ui.zones.at(std::string("looper 0/") + field); }

    void block() {
        for (int i = 0; i < kN; i++) {
            in[(size_t)i] = inputAt(t + i);
            phase[(size_t)i] = ph;
            if (masterLen > 0.0) { ph += 1.0; if (ph >= masterLen) ph -= masterLen; }
        }
        LoopEngine::Inputs li{ in.data(), phase.data(), 0.0f, 1.0f, 1.0f, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine->compute(kN, li, sum.data(), nullptr);
        heard.insert(heard.end(), sum.begin(), sum.end());
        t += kN;
    }

    void skip(long frames) {
        LoopEngine::Inputs held{ nullptr, nullptr, 0.0f, 1.0f, 1.0f, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine->skip(frames, held);
        t += frames;
        if (masterLen > 0.0) ph = std::fmod(ph + (double)frames, masterLen);
    }
};

struct Take {
    std::vector<float> samples;
    std::vector<float> heard;
    double rsm = 0.0;
    double wlen = 0.0;
    long armBlockStart = 0;
    std::vector<double> armBlockPhase;
};

static Take record(bool leads, int lead, double masterLen, double startPhase, long skipFrames) {
    Rig rig(masterLen, startPhase);
    for (int b = 0; b < kHistoryBlocks; b++) rig.block();
    if (skipFrames > 0) rig.skip(skipFrames);
    Take take;
    take.armBlockStart = rig.t;
    *rig.zone("rec") = 1.0f;
    *rig.zone("finishtarget") = (float)kTarget;
    *rig.zone("play") = 1.0f;
    if (leads) rig.engine->leadArm(0, lead, masterLen > 0.0 ? 1.0 : 0.0);
    rig.block();
    take.armBlockPhase = rig.phase;
    for (int b = 0; b < kRecordBlocks; b++) rig.block();
    *rig.zone("rec") = 0.0f;
    *rig.zone("finishreq") = 1.0f;
    rig.block();
    *rig.zone("finishreq") = 0.0f;
    for (int b = 0; b < kSettleBlocks; b++) rig.block();
    LoopEngine::StoredTake stored;
    stored.track.reserve(&aloop::samplePool(), LoopEngine::kMaxLen);
    rig.engine->describeTake(0, rig.phase[kN - 1], stored);
    const bool shared = rig.engine->shareTake(0, stored);
    expect("the take is shared for reading", shared);
    take.rsm = stored.rsm;
    take.wlen = stored.wlen;
    for (long k = 0; k < kTarget; k++) take.samples.push_back(stored.track.read((int)k));
    take.heard = rig.heard;
    return take;
}

static long firstSampleOf(const Take& take, int lead) {
    const int clamped = std::max(-(kN - 1), std::min(lead, LoopEngine::kArmLeadSamples));
    return take.armBlockStart - clamped;
}

static void checkContent(const std::string& name, const Take& take, int lead, long skipFrames) {
    const long first = firstSampleOf(take, lead);
    const long skippedFrom = take.armBlockStart - skipFrames;
    long wrong = 0;
    long firstWrong = -1;
    for (long k = 0; k < kTarget; k++) {
        const long s = first + k;
        const float want = (s >= skippedFrom && s < take.armBlockStart) ? 0.0f : inputAt(s);
        if (take.samples[(size_t)k] != want) {
            if (firstWrong < 0) firstWrong = k;
            wrong++;
        }
    }
    char line[256];
    std::snprintf(line, sizeof line, "%s: take sample 0 is input sample %ld (%+d against the arm block), %ld of %ld samples differ (first at %ld)",
                  name.c_str(), first, (int)(first - take.armBlockStart), wrong, kTarget, firstWrong);
    expect(line, wrong == 0);
}

static void engineCases() {
    const double masterLen = 96000.0;
    const double startPhase = 96000.0 - 5170.0;
    const Take plain = record(false, 0, masterLen, startPhase, 0);
    const Take zero = record(true, 0, masterLen, startPhase, 0);
    expect("a lead of 0 renders the same samples as an arm without a lead", plain.heard == zero.heard && plain.samples == zero.samples && plain.rsm == zero.rsm);
    checkContent("no lead", plain, 0, 0);
    expect("no lead: the press phase is the arm block's first phase", plain.rsm == plain.armBlockPhase[0]);

    for (int lead : { 1, 37, 64, 100, 1000, LoopEngine::kArmLeadSamples }) {
        const Take t = record(true, lead, masterLen, startPhase, 0);
        checkContent("lead " + std::to_string(lead), t, lead, 0);
        char line[200];
        std::snprintf(line, sizeof line, "lead %d: press phase %.1f is the arm block's first phase %.1f less %d samples", lead, t.rsm, t.armBlockPhase[0], lead);
        expect(line, t.rsm == t.armBlockPhase[0] - (double)lead);
        expect("lead " + std::to_string(lead) + ": loop length stays the target", t.wlen == (double)kTarget);
    }

    const Take beyond = record(true, 6000, masterLen, startPhase, 0);
    checkContent("lead 6000 held to the pre-roll", beyond, 6000, 0);

    for (int lead : { -1, -20, -63 }) {
        const Take t = record(true, lead, masterLen, startPhase, 0);
        checkContent("lead " + std::to_string(lead), t, lead, 0);
        expect("lead " + std::to_string(lead) + ": press phase is the phase at the arm sample", t.rsm == t.armBlockPhase[(size_t)(-lead)]);
        long early = 0;
        for (int i = 0; i < -lead; i++) early += t.heard[(size_t)(kHistoryBlocks * kN + i)] != 0.0f ? 1 : 0;
        expect("lead " + std::to_string(lead) + ": nothing of the take sounds before the arm sample", early == 0);
    }

    const Take skipped = record(true, 300, masterLen, startPhase, 200);
    checkContent("lead 300 across 200 lost frames", skipped, 300, 200);

    const Take first = record(true, 500, 0.0, 0.0, 0);
    checkContent("first loop, lead 500", first, 500, 0);
    expect("first loop: the press phase stays 0 while no master runs", first.rsm == 0.0);
}

static void leadOfCases() {
    const auto lead = [](double recordFirst, double press) { return ArmLeads::leadOf(recordFirst, press, 48000.0, kN); };
    expect("a press 1 ms before the block's first sample leads by 48", lead(1e6, 1e6 - 1000.0).samples == 48 && !lead(1e6, 1e6 - 1000.0).clamped);
    expect("a press 0.5 ms into the block arms 24 samples in", lead(1e6, 1e6 + 500.0).samples == -24);
    expect("a press after the block's last sample arms on its last sample", lead(1e6, 1e6 + 5000.0).samples == -(kN - 1) && lead(1e6, 1e6 + 5000.0).clamped);
    expect("a press 200 ms back leads by the whole pre-roll", lead(1e6, 1e6 - 200000.0).samples == LoopEngine::kArmLeadSamples && lead(1e6, 1e6 - 200000.0).clamped);
    expect("an unreadable press time does not lead", lead(1e6, std::nan("")).samples == 0 && lead(1e6, std::nan("")).clamped);

    double phase[kN];
    for (int i = 0; i < kN; i++) phase[i] = 10.0 + i * 1.25;
    expect("phase per sample of a running master", ArmLeads::phasePerSampleOf(phase, kN, 96000.0) == 1.25);
    for (int i = 0; i < kN; i++) phase[i] = std::fmod(95990.0 + i, 96000.0);
    expect("phase per sample across the master's top", ArmLeads::phasePerSampleOf(phase, kN, 96000.0) == 1.0);
    expect("no master: the phase does not move", ArmLeads::phasePerSampleOf(phase, kN, 0.0) == 0.0);

    LoopEngine engine(&aloop::samplePool());
    ZoneUI ui;
    engine.buildUserInterface(&ui);
    aloop::LooperCommandQueue queue;
    aloop::KeptLoops kept;
    LooperDesk desk(&aloop::samplePool(), 48000, kept);
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        char key[32];
        LooperDesk::Zones z;
        std::snprintf(key, sizeof key, "looper%2d/rec", lp); z.rec = ui.zones.at(key);
        std::snprintf(key, sizeof key, "looper%2d/finishreq", lp); z.finishReq = ui.zones.at(key);
        std::snprintf(key, sizeof key, "looper%2d/finishtarget", lp); z.finishTarget = ui.zones.at(key);
        std::snprintf(key, sizeof key, "looper%2d/erase", lp); z.erase = ui.zones.at(key);
        desk.bind(lp, z);
    }
    LooperCommand arm;
    arm.kind = LooperCommand::Kind::Arm;
    arm.looper = 3;
    arm.pressMicros = 5000000;
    queue.push(arm);
    desk.beginBlock(engine, kN, queue);
    ArmLeads leads;
    leads.take(desk, 5000000.0 + 2000.0, 48000.0, kN, [] { return 0.0; });
    expect("an arm pressed 2 ms before the block's first sample leads looper 3 by 96", leads.pendingLead(3) == 96 && leads.pendingLead(2) == 0 && leads.last() == 96);
    leads.leadArms(engine, 1.0);
    expect("a lead is handed to the engine once", leads.pendingLead(3) == 0);
    leads.take(desk, 5000000.0 + 2000.0, 48000.0, kN, [] { return 0.0; });
    expect("a press is taken once", leads.pendingLead(3) == 0);

    const double firstSampleMicros = 7000000.0;
    const double microsPerBlock = kN * 1e6 / 48000.0;
    const auto beginHolding = [&](double recordFirst) {
        desk.beginBlock(engine, kN, queue, [&](int64_t press) { return ArmLeads::pressedAfterBlock(recordFirst, (double)press, 48000.0, kN); });
        leads.take(desk, recordFirst, 48000.0, kN, [] { return 0.0; });
    };
    const uint64_t clampedBefore = leads.clamped();
    arm.looper = 5;
    arm.pressMicros = (int64_t)(firstSampleMicros + 1.5 * microsPerBlock);
    queue.push(arm);
    LooperCommand finish;
    finish.kind = LooperCommand::Kind::Finish;
    finish.looper = 5;
    finish.target = 4800.0f;
    queue.push(finish);
    const float* const rec5 = ui.zones.at("looper 5/rec");
    const float* const finish5 = ui.zones.at("looper 5/finishreq");
    beginHolding(firstSampleMicros);
    expect("a press after the block's last sample waits for its own block, and the finish behind it waits too",
           *rec5 < 0.5f && *finish5 < 0.5f && leads.pendingLead(5) == 0 && desk.armsHeldBack() == 1);
    beginHolding(firstSampleMicros + microsPerBlock);
    expect("the held press arms at its own sample in the next block, not clamped",
           *rec5 > 0.5f && *finish5 < 0.5f && leads.pendingLead(5) == -32 && leads.clamped() == clampedBefore);
    leads.leadArms(engine, 1.0);
    beginHolding(firstSampleMicros + 2.0 * microsPerBlock);
    expect("the finish follows its arm one block later with its target", *finish5 > 0.5f && *ui.zones.at("looper 5/finishtarget") == 4800.0f);

    arm.looper = 6;
    arm.pressMicros = (int64_t)(firstSampleMicros + 60e6);
    queue.push(arm);
    beginHolding(firstSampleMicros + 3.0 * microsPerBlock);
    expect("a press stamped a minute ahead is not held back", *ui.zones.at("looper 6/rec") > 0.5f && desk.armsHeldBack() == 1);
    expect("without a record clock nothing is held back", !ArmLeads::pressedAfterBlock(0.0, 1e6, 48000.0, kN));

    const double monotonicNow = aloop::microsOfClock(CLOCK_MONOTONIC);
    const int64_t rawNow = (int64_t)aloop::microsOfClock(CLOCK_MONOTONIC_RAW);
    const long sinceMark = aloop::samplesFromMarkToPress(monotonicNow, rawNow - 1000, 48000.0);
    char line[160];
    std::snprintf(line, sizeof line, "a raw-clock press 1 ms before a monotonic mark is %ld samples from it (-48 within 2)", sinceMark);
    expect(line, std::labs(sinceMark + 48) <= 2);
}

int main() {
    engineCases();
    leadOfCases();
    std::printf("loop-arm-lead: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

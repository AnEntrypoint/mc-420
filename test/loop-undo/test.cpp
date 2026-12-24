#include "../../src/dsp/looper_desk.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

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
constexpr long kTake = 48000;
constexpr int kLoops = 4;

struct Rig {
    LoopEngine engine{ &aloop::samplePool() };
    aloop::LooperCommandQueue queue;
    aloop::KeptLoops kept;
    LooperDesk desk{ &aloop::samplePool(), 48000, kept };
    ZoneUI ui;
    std::vector<float> in = std::vector<float>(kN), sum = std::vector<float>(kN);
    std::vector<std::vector<float>> solo = std::vector<std::vector<float>>(LoopEngine::kLoopers, std::vector<float>(kN));
    std::vector<float*> soloPtr;
    std::vector<double> phase = std::vector<double>(kN);
    double masterLen = 0.0, ph = 0.0;
    long t = 0;
    float largestStep = 0.0f, prevSum = 0.0f;

    Rig() {
        engine.buildUserInterface(&ui);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            LooperDesk::Zones z;
            z.rec = zone(lp, "rec");
            z.finishReq = zone(lp, "finishreq");
            z.finishTarget = zone(lp, "finishtarget");
            z.erase = zone(lp, "erase");
            desk.bind(lp, z);
            soloPtr.push_back(solo[(size_t)lp].data());
        }
    }
    float* zone(int lp, const char* f) { char k[32]; std::snprintf(k, sizeof k, "looper%2d/%s", lp, f); return ui.zones.at(k); }
    void push(LooperCommand::Kind kind, int looper, float target = 0.0f) {
        LooperCommand c;
        c.kind = kind;
        c.looper = (int8_t)looper;
        c.target = target;
        queue.push(c);
    }
    template <typename Each>
    void block(Each each) {
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++)
            for (const char* f : { "rec", "finishreq", "finishtarget", "erase" }) *zone(lp, f) = 0.0f;
        desk.beginBlock(engine, kN, queue);
        for (int i = 0; i < kN; i++) {
            const long s = t + i;
            in[(size_t)i] = 0.3f * (float)std::sin(2.0 * M_PI * 220.37 * s / 48000.0) + 0.2f * (float)std::sin(2.0 * M_PI * 331.21 * s / 48000.0);
            if (masterLen > 0.0) { ph += 1.0; if (ph >= masterLen) ph -= masterLen; }
            phase[(size_t)i] = ph;
        }
        desk.adoptRestores(engine, phase[0]);
        LoopEngine::Inputs li{ in.data(), phase.data(), desk.clearAll(), 1.0f, 1.0f, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine.compute(kN, li, sum.data(), soloPtr.data());
        desk.noteMasterPhase(phase[kN - 1]);
        for (int i = 0; i < kN; i++) {
            largestStep = std::max(largestStep, std::fabs(sum[(size_t)i] - prevSum));
            prevSum = sum[(size_t)i];
            each(i);
        }
        t += kN;
    }
    void block() { block([](int) {}); }
    void blocks(long samples) { for (long end = t + samples; t < end;) block(); }
    std::vector<std::vector<float>> turn() {
        std::vector<std::vector<float>> out((size_t)kLoops, std::vector<float>((size_t)kTake, 0.0f));
        for (long end = t + kTake; t < end;)
            block([&](int i) { for (int lp = 0; lp < kLoops; lp++) out[(size_t)lp][(size_t)phase[(size_t)i]] = solo[(size_t)lp][(size_t)i]; });
        return out;
    }
};

static void recordFourLoops(Rig& r) {
    r.blocks(1024);
    r.push(LooperCommand::Kind::Arm, 0);
    r.blocks(kTake);
    r.push(LooperCommand::Kind::Finish, 0, (float)kTake);
    r.blocks(kN);
    r.masterLen = (double)kTake;
    *r.zone(0, "play") = 1.0f;
    for (int lp = 1; lp < kLoops; lp++) {
        r.blocks(kTake / 3);
        r.push(LooperCommand::Kind::Arm, lp);
        r.blocks(kTake);
        r.push(LooperCommand::Kind::Finish, lp, (float)kTake);
        r.blocks(kN);
        *r.zone(lp, "play") = 1.0f;
    }
    r.blocks(kTake);
}

static double worstDifference(const std::vector<std::vector<float>>& a, const std::vector<std::vector<float>>& b) {
    double worst = 0.0;
    for (size_t lp = 0; lp < a.size(); lp++)
        for (size_t k = 0; k < a[lp].size(); k++) worst = std::max(worst, (double)std::fabs(a[lp][k] - b[lp][k]));
    return worst;
}

static bool allSettled(const Rig& r) {
    for (int lp = 0; lp < kLoops; lp++) if (r.engine.takeState(lp) != LoopEngine::TakeState::Settled) return false;
    return true;
}

static void clearAllThenRestore() {
    Rig r;
    const uint32_t freeAtStart = aloop::samplePool().freeChunks();
    recordFourLoops(r);
    expect("four loops recorded through the command queue are settled", allSettled(r));
    const uint32_t freeWithLoops = aloop::samplePool().freeChunks();
    r.largestStep = 0.0f;
    const std::vector<std::vector<float>> before = r.turn();
    const float playingStep = r.largestStep;
    r.largestStep = 0.0f;
    r.push(LooperCommand::Kind::ClearAll, LooperCommand::kEveryLooper);
    for (int lp = 0; lp < kLoops; lp++) *r.zone(lp, "play") = 0.0f;
    r.block();
    r.blocks(4800);
    bool wiped = true;
    for (int lp = 0; lp < kLoops; lp++) wiped = wiped && r.engine.chunksHeld(lp) == 0;
    expect("CLEAR_ALL as one command wipes every loop although no level was held", wiped && r.desk.clearAll() == 0.0f);
    expect("the four takes are kept for undo", r.kept.cleared.load() == 0xFu);
    expect("keeping them copies no audio: the pool's free count is what it was with the loops playing", aloop::samplePool().freeChunks() == freeWithLoops);
    char what[200];
    std::snprintf(what, sizeof what, "the wipe fades: largest step of the sum %.4f, no larger than while the loops played (%.4f)", r.largestStep, playingStep);
    expect(what, r.largestStep <= playingStep * 1.05f + 1e-3f);
    r.blocks(kTake / 2 + 77);
    for (int lp = 0; lp < kLoops; lp++) *r.zone(lp, "play") = 1.0f;
    r.push(LooperCommand::Kind::Restore, LooperCommand::kEveryLooper);
    r.blocks(LoopEngine::kSeam + kN);
    const std::vector<std::vector<float>> first = r.turn();
    const std::vector<std::vector<float>> second = r.turn();
    const double worst = std::max(worstDifference(before, first), worstDifference(before, second));
    std::snprintf(what, sizeof what, "restored after %.2f s, every loop plays sample for sample in phase over two turns (worst difference %.3g)", (kTake / 2 + 77 + 4864) / 48000.0, worst);
    expect(what, worst == 0.0);
    expect("nothing is kept once it is restored", r.kept.any() == 0u);
    expect("the restored loops hold the same chunks as before", aloop::samplePool().freeChunks() == freeWithLoops);

    r.push(LooperCommand::Kind::Erase, 3);
    r.blocks(4800);
    expect("ERASE as one command empties the loop and keeps it", r.engine.chunksHeld(3) == 0 && r.kept.erased.load() == (1u << 3));
    r.push(LooperCommand::Kind::Arm, 5);
    r.blocks(kN * 4);
    r.push(LooperCommand::Kind::Erase, 5);
    r.blocks(4800);
    expect("erasing a take that never settled keeps the earlier erase's undo", r.engine.chunksHeld(5) == 0 && r.kept.erased.load() == (1u << 3));
    const uint32_t freeAfterErase = aloop::samplePool().freeChunks();
    r.push(LooperCommand::Kind::Arm, 3);
    r.block();
    expect("arming that looper again drops the kept take", r.kept.any() == 0u);
    r.push(LooperCommand::Kind::Erase, 3);
    r.blocks(4800);
    expect("the pool gets the kept chunks back when the undo step expires", aloop::samplePool().freeChunks() > freeAfterErase);
    r.push(LooperCommand::Kind::ClearAll, LooperCommand::kEveryLooper);
    r.blocks(4800);
    r.push(LooperCommand::Kind::Forget, LooperCommand::kEveryLooper);
    r.block();
    expect("after CLEAR_ALL and forgetting the undo, every chunk is free again", aloop::samplePool().freeChunks() == freeAtStart && r.kept.any() == 0u);
}

static void recordALongLoopOverAShortOne(Rig& r) {
    r.blocks(1024);
    r.push(LooperCommand::Kind::Arm, 0);
    r.blocks(kTake);
    r.push(LooperCommand::Kind::Finish, 0, (float)kTake);
    r.blocks(kN);
    r.masterLen = (double)kTake;
    *r.zone(0, "play") = 1.0f;
    r.blocks(kTake / 3);
    r.push(LooperCommand::Kind::Arm, 1);
    r.blocks(4 * kTake);
    r.push(LooperCommand::Kind::Finish, 1, (float)(4 * kTake));
    r.blocks(kN);
    *r.zone(1, "play") = 1.0f;
    r.blocks(kTake);
}

static void aLongLoopComesBackOnTheRightBar() {
    for (const bool fromTheTop : { false, true })
        for (int bars = 1; bars <= 5; bars++) {
            Rig stayed, away;
            const auto both = [&](auto&& act) { act(stayed); act(away); };
            both([](Rig& r) { recordALongLoopOverAShortOne(r); });
            away.push(LooperCommand::Kind::Erase, 1);
            both([&](Rig& r) {
                r.blocks(bars * kTake / 2);
                if (fromTheTop) {
                    r.engine.startEveryLoopAtTheTop({ r.ph, 0.0, 0.0 });
                    r.ph = 0.0;
                }
                r.blocks(bars * kTake / 2);
            });
            away.push(LooperCommand::Kind::Restore, 1);
            both([](Rig& r) { r.blocks(LoopEngine::kSeam + 2 * kN); });
            double worst = 0.0, place = 0.0;
            for (long k = 0; k < 4 * kTake + kN; k += kN) {
                both([](Rig& r) { r.block(); });
                for (int i = 0; i < kN; i++) worst = std::max(worst, (double)std::fabs(stayed.solo[1][(size_t)i] - away.solo[1][(size_t)i]));
                place = std::max(place, std::fabs(stayed.engine.readPosition(1) - away.engine.readPosition(1)));
            }
            char what[220];
            std::snprintf(what, sizeof what, "a four-bar loop over a one-bar loop, brought back after %d bars%s, plays as if it had never been away (worst difference %.3g, place %.3g)",
                          bars, fromTheTop ? " with FROM THE TOP between" : "", worst, place);
            expect(what, worst == 0.0 && place == 0.0);
        }
}

static void aStallLosesAndMergesNothing() {
    Rig r;
    recordFourLoops(r);
    r.push(LooperCommand::Kind::Arm, 5);
    r.push(LooperCommand::Kind::Finish, 5, 4800.0f);
    r.push(LooperCommand::Kind::Erase, 2);
    r.push(LooperCommand::Kind::Arm, 2);
    r.block();
    expect("an ARM and a FINISH queued in one stalled block arm first: looper 5 records", r.engine.takeState(5) == LoopEngine::TakeState::Recording || r.engine.takeState(5) == LoopEngine::TakeState::Settling);
    r.blocks(9600);
    expect("and the FINISH lands on the next block, so the take settles", r.engine.takeState(5) == LoopEngine::TakeState::Settled);
    expect("an ERASE then ARM queued together on one looper end with a new take recording", r.engine.takeState(2) == LoopEngine::TakeState::Recording);
    r.push(LooperCommand::Kind::Finish, 2, 4800.0f);
    r.blocks(9600);
    expect("which settles at its target", r.engine.takeState(2) == LoopEngine::TakeState::Settled);
    *r.zone(1, "play") = 1.0f;
    r.push(LooperCommand::Kind::Erase, 1);
    r.block();
    for (int b = 0; b < 4; b++) r.block();
    expect("one ERASE wipes a loud loop to the end even though no pulse is held", r.engine.chunksHeld(1) == 0);
}

static void aTakeStoppedEarlyRunsOnToItsTarget() {
    Rig r;
    recordFourLoops(r);
    const struct { long stopAt; float target; } cases[] = {
        { 47040, 48000.0f }, { 36032, 48000.0f }, { 48000, 48000.0f }, { 52800, 48000.0f }, { 27072, 27215.75f }, { 170048, 192000.0f },
    };
    for (const auto& c : cases) {
        r.push(LooperCommand::Kind::Arm, 6);
        r.blocks(c.stopAt);
        r.push(LooperCommand::Kind::Finish, 6, c.target);
        r.blocks(std::max(0L, (long)c.target - c.stopAt) + 4096);
        LoopEngine::StoredTake take;
        r.engine.describeTake(6, 0.0, take);
        char what[160];
        std::snprintf(what, sizeof what, "stopped after %ld samples with target %.2f, the loop is %.2f long", c.stopAt, (double)c.target, take.wlen);
        expect(what, r.engine.takeState(6) == LoopEngine::TakeState::Settled && std::fabs(take.wlen - (double)c.target) < 1e-6);
        r.push(LooperCommand::Kind::Erase, 6);
        r.blocks(4800);
        expect("and an erase empties it", r.engine.takeState(6) == LoopEngine::TakeState::Empty);
    }
    r.push(LooperCommand::Kind::Arm, 6);
    r.blocks(24000);
    r.push(LooperCommand::Kind::Finish, 6, 48000.0f);
    r.blocks(6400);
    r.push(LooperCommand::Kind::Erase, 6);
    r.blocks(4800);
    expect("an erase while the take still runs on to its target ends it", r.engine.takeState(6) == LoopEngine::TakeState::Empty && r.engine.chunksHeld(6) == 0);
}

static void commandsFromAnotherThread() {
    Rig r;
    std::atomic<bool> done{false};
    long pushed = 0;
    std::thread control([&] {
        for (int i = 0; i < 20000; i++) {
            LooperCommand c;
            c.kind = (LooperCommand::Kind)(i % 6);
            c.looper = (int8_t)(c.kind == LooperCommand::Kind::ClearAll ? LooperCommand::kEveryLooper : i % LoopEngine::kLoopers);
            c.target = 2400.0f;
            while (!r.queue.push(c)) std::this_thread::yield();
            pushed++;
            if (i % 64 == 0) std::this_thread::yield();
        }
        done.store(true);
    });
    long guard = 0;
    while ((!done.load() || !r.queue.empty()) && guard++ < 2000000) r.block();
    control.join();
    for (int b = 0; b < 400; b++) r.block();
    expect("20000 commands pushed from the control thread are all drained by the audio side", pushed == 20000 && r.queue.empty());
    r.push(LooperCommand::Kind::Forget, LooperCommand::kEveryLooper);
    r.block();
    expect("and nothing stays kept after forgetting", r.kept.any() == 0u);
}

static double largestStepOf(const std::vector<float>& loop) {
    double step = std::fabs(loop.front() - loop.back());
    for (size_t k = 1; k < loop.size(); k++) step = std::max(step, (double)std::fabs(loop[k] - loop[k - 1]));
    return step;
}

static void aThrownTakeComesBackAsItWouldHaveBeen() {
    const struct { const char* what; long thrownAt; float length; } cases[] = {
        { "cut back to its length", 26880, 24000.0f }, { "thrown before its length was full", 38400, 48000.0f }, { "thrown right at its length", 24000, 24000.0f },
    };
    for (const auto& c : cases) {
        Rig r;
        recordFourLoops(r);
        r.push(LooperCommand::Kind::Erase, 0);
        r.blocks(4800);
        r.push(LooperCommand::Kind::Arm, 1);
        r.push(LooperCommand::Kind::Erase, 2);
        r.push(LooperCommand::Kind::Erase, 3);
        r.push(LooperCommand::Kind::Forget, LooperCommand::kEveryLooper);
        r.push(LooperCommand::Kind::Erase, 1);
        r.blocks(4800);
        r.blocks(kN * 37);
        r.push(LooperCommand::Kind::Arm, 1);
        r.push(LooperCommand::Kind::Arm, 2);
        r.blocks(c.thrownAt);
        r.push(LooperCommand::Kind::Finish, 1, c.length);
        const uint32_t free = aloop::samplePool().freeChunks();
        r.push(LooperCommand::Kind::Erase, 2, c.length);
        r.block();
        expect(std::string(c.what) + ": the thrown take is kept and no audio is copied", (r.kept.erased.load() >> 2 & 1u) && aloop::samplePool().freeChunks() + 1 >= free);
        for (int lp : { 1, 2 }) *r.zone(lp, "play") = 1.0f;
        r.blocks(kTake + 77 * kN);
        r.push(LooperCommand::Kind::Restore, 2);
        r.blocks(LoopEngine::kSeam + 2 * kN);
        const auto heard = r.turn();
        const long length = (long)c.length, recorded = std::min(c.thrownAt, length);
        double worst = 0.0;
        for (long top = 0; top < kTake; top++) {
            const long at = (long)(r.engine.readPosition(1) + 0.5) - (long)(r.phase[kN - 1] + 0.5) + top;
            const long pos = ((at % length) + length) % length;
            if (pos <= LoopEngine::kSeam || pos >= recorded - LoopEngine::kSeam - 8) continue;
            worst = std::max(worst, (double)std::fabs(heard[1][(size_t)top] - heard[2][(size_t)top]));
        }
        char what[200];
        std::snprintf(what, sizeof what, "%s: brought back, it plays as the same take finished by a press at that moment (worst difference %.3g)", c.what, worst);
        expect(what, worst < 1e-6 && r.engine.takeState(2) == LoopEngine::TakeState::Settled && r.kept.any() == 0u);
        std::snprintf(what, sizeof what, "%s: no step at its end or its start (largest %.4f, the finished one %.4f)", c.what, largestStepOf(heard[2]), largestStepOf(heard[1]));
        expect(what, largestStepOf(heard[2]) <= largestStepOf(heard[1]) * 1.1);
    }
}

static void aThrownFirstTakeComesBack() {
    Rig r;
    r.blocks(1024);
    r.push(LooperCommand::Kind::Arm, 4);
    r.blocks(kTake);
    r.push(LooperCommand::Kind::Erase, 4, (float)kTake);
    r.blocks(kTake / 2 + 19 * kN);
    expect("a first take that is thrown is kept too", r.kept.erased.load() == (1u << 4) && r.engine.chunksHeld(4) == 0);
    r.masterLen = (double)kTake;
    r.ph = (double)(kTake / 2 + 19 * kN);
    *r.zone(4, "play") = 1.0f;
    r.push(LooperCommand::Kind::Restore, 4);
    r.blocks(LoopEngine::kSeam + 2 * kN);
    double worst = 0.0;
    for (long k = LoopEngine::kSeam + 1; k < kTake - LoopEngine::kSeam - 8; k++) {
        const double s = (double)(1024 + k);
        worst = std::max(worst, std::fabs((double)r.engine.trackOf(4).read((int)k) - (0.3 * std::sin(2.0 * M_PI * 220.37 * s / 48000.0) + 0.2 * std::sin(2.0 * M_PI * 331.21 * s / 48000.0))));
    }
    expect("and brings its own sound back", worst < 1e-5 && std::fabs(r.engine.readPosition(4) - r.phase[kN - 1]) < 1.0);
}

static void whatEndsAThrownTake() {
    Rig r;
    recordFourLoops(r);
    r.push(LooperCommand::Kind::Erase, 3);
    r.blocks(4800);
    r.push(LooperCommand::Kind::Arm, 5);
    r.blocks(9600);
    r.push(LooperCommand::Kind::Erase, 5, 12000.0f);
    r.blocks(4800);
    expect("a thrown take leaves the undo of an erased loop alone", r.kept.erased.load() == (1u << 3 | 1u << 5));
    r.push(LooperCommand::Kind::Arm, 6);
    r.blocks(9600);
    r.push(LooperCommand::Kind::Erase, 6, 12000.0f);
    r.blocks(4800);
    expect("the next thrown take takes its place", r.kept.erased.load() == (1u << 3 | 1u << 6));
    r.push(LooperCommand::Kind::Arm, 6);
    r.block();
    expect("arming its pad lets it go", r.kept.erased.load() == (1u << 3));
    r.blocks(9600);
    r.push(LooperCommand::Kind::Finish, 6, 9664.0f);
    r.blocks(2 * kN);
    while (!r.engine.writesItsTail(6) && r.engine.takeState(6) != LoopEngine::TakeState::Settled) r.block();
    const bool caught = r.engine.writesItsTail(6);
    r.push(LooperCommand::Kind::Erase, 6, 9664.0f);
    r.blocks(4800);
    expect("a take thrown while its last 5 ms are written is kept whole", caught && (r.kept.erased.load() >> 6 & 1u) && r.engine.chunksHeld(6) == 0);
    std::vector<uint32_t> taken;
    while (aloop::samplePool().freeChunks() >= aloop::samplePool().totalChunks() / LooperDesk::kReserveShareOfPool) taken.push_back(aloop::samplePool().acquire());
    r.block();
    expect("and it goes when the memory is needed", r.kept.any() == 0u);
    for (uint32_t chunk : taken) aloop::samplePool().release(chunk);
}

static void aTakeRightAfterClearAllIsWhole() {
    constexpr long kLongTake = 9 * kTake;
    long longestWait = 0;
    int lost = 0, playedOn = 0;
    for (int blocksLater = 1; blocksLater <= 4; blocksLater++) {
        Rig r;
        r.blocks(1024);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) r.push(LooperCommand::Kind::Arm, lp);
        r.blocks(kLongTake);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) r.push(LooperCommand::Kind::Finish, lp, (float)kLongTake);
        r.blocks(kN);
        r.masterLen = (double)kLongTake;
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) *r.zone(lp, "play") = 1.0f;
        r.blocks(kTake);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) playedOn += r.engine.takeState(lp) == LoopEngine::TakeState::Settled;
        r.push(LooperCommand::Kind::ClearAll, LooperCommand::kEveryLooper);
        r.blocks(blocksLater * kN);
        r.masterLen = r.ph = 0.0;
        r.push(LooperCommand::Kind::Arm, 7);
        const long pressed = r.t;
        while (r.engine.takeState(7) != LoopEngine::TakeState::Recording && r.t < pressed + kTake) r.block();
        longestWait = std::max(longestWait, r.t - pressed);
        r.blocks(kTake / 2);
        r.push(LooperCommand::Kind::Finish, 7, (float)(kTake / 2));
        r.blocks(kTake);
        lost += r.engine.takeState(7) != LoopEngine::TakeState::Settled || r.engine.chunksHeld(7) == 0;
    }
    expect("twenty long loops play before the clear", playedOn == 4 * LoopEngine::kLoopers);
    expect("a pad pressed 1 to 5 ms after CLEAR ALL records its take", lost == 0);
    char what[160];
    std::snprintf(what, sizeof what, "and starts within the %d samples its press can be backdated by, after %ld at most", LoopEngine::kArmLeadSamples, longestWait);
    expect(what, longestWait > 0 && longestWait < LoopEngine::kArmLeadSamples / 2);
}

int main() {
    aloop::samplePoolConfigure(64u * 1024u * 1024u);
    clearAllThenRestore();
    aLongLoopComesBackOnTheRightBar();
    aTakeRightAfterClearAllIsWhole();
    aStallLosesAndMergesNothing();
    aTakeStoppedEarlyRunsOnToItsTarget();
    aThrownTakeComesBackAsItWouldHaveBeen();
    aThrownFirstTakeComesBack();
    whatEndsAThrownTake();
    commandsFromAnotherThread();
    std::printf("loop-undo: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

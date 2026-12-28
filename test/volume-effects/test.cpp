#include "../../src/dsp/live_volume.h"
#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace aloop;

namespace {
constexpr int kN = 64;
constexpr double kBeat = 22154.0, kMaster = 16.0 * kBeat;
constexpr const char* kNames[kVolumeEffects] = { "PUMP", "GATE", "OFFBEAT", "GALLOP", "TREMOLO", "SHORTEN", "SWELL", "DROPS" };
using Sound = std::vector<float>;

int failures = 0;
void expect(const std::string& what, bool holds) {
    failures += !holds;
    std::printf("volume-effects: %s: %s\n", what.c_str(), holds ? "ok" : "FAIL");
}

double decibels(double x) { return 20.0 * std::log10(std::max(x, 1e-12)); }
std::string said(const char* format, double x) {
    char text[160];
    std::snprintf(text, sizeof text, format, x);
    return text;
}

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

struct Rig {
    std::unique_ptr<SamplePool> pool = std::make_unique<SamplePool>();
    std::unique_ptr<LoopEngine> engine;
    std::unique_ptr<VolumeEffects> effects = std::make_unique<VolumeEffects>();
    LiveVolume live{ kN };
    Controls ui;
    double at = 0.0, before = 0.0;
    float manual = 1.0f, wipe = 0.0f;
    bool withEffects = true;
    Sound tap = Sound(kN, 0.0f);

    Rig() {
        pool->init(64u << 20);
        engine = std::make_unique<LoopEngine>(pool.get());
        engine->buildUserInterface(&ui);
        for (int lp = 0; lp < 2; lp++) {
            set("play", 1.0, lp);
            set("latencybias", kN, lp);
        }
    }
    void set(const char* name, double v, int lp = 0) { *ui.zones.at("looper " + std::to_string(lp) + "/" + name) = (float)v; }

    struct Heard { Sound live, loop; };
    Heard block(const std::function<float(double)>& hand) {
        std::vector<double> phase(kN);
        for (int i = 0; i < kN; i++) phase[(size_t)i] = std::fmod(at + i, kMaster);
        LoopEngine::Inputs in{};
        in.masterPhase = phase.data();
        in.prevFiltIn = tap.data();
        in.masterLen = (float)kMaster;
        in.recordedBeats = 16.0f;
        in.effSpeed = in.manualSpeed = manual;
        in.clearAll = wipe;
        in.effects = withEffects ? effects.get() : nullptr;
        Heard heard{ Sound(kN), Sound(kN) };
        engine->compute(kN, in, heard.loop.data(), nullptr);
        for (int i = 0; i < kN; i++) heard.live[(size_t)i] = hand(at + i);
        tap = heard.live;
        live.beat({ kMaster, kBeat }, phase[kN - 1], SongBeat::advanceBetween(before, phase[kN - 1], kMaster, kN, kN));
        before = phase[kN - 1];
        Sound audience = heard.live, beside(kN, 0.0f);
        live.shapeWhatIsHeard(*effects, tap.data(), heard.live.data(), audience.data(), beside.data(), kN);
        at += kN;
        return heard;
    }

    void record(int beats, const std::function<float(double)>& hand, Sound* liveHeard = nullptr, const std::vector<float>& given = {}) {
        if (at == 0.0) block(hand);
        const double length = beats * kBeat;
        set("finishreq", 0.0);
        set("rec", 1.0);
        for (size_t s = 0; s < given.size(); s++) effects->set(0, (int)s, given[s]);
        const int blocks = (int)std::ceil(length / kN);
        for (int b = 0; b < blocks; b++) {
            if (b == blocks - 1) { set("finishtarget", length); set("finishreq", 1.0); set("rec", 0.0); }
            const Heard h = block(hand);
            if (liveHeard) liveHeard->insert(liveHeard->end(), h.live.begin(), h.live.end());
        }
    }
};

float tone(double at) { return 0.4f * (float)std::sin(at * 0.0131) + 0.2f * (float)std::sin(at * 0.0787); }
float steady(double) { return 0.5f; }

float worstStep(const Sound& x) {
    float worst = 0.0f;
    for (size_t i = 1; i < x.size(); i++) worst = std::max(worst, std::fabs(x[i] - x[i - 1]));
    return worst;
}

void shapesHold() {
    const float edge = (float)(SongBeat::kEdgeSamples / kBeat);
    for (int s = 0; s < kVolumeEffects; s++) {
        float lowest = 2.0f, highest = -1.0f, sharpest = 0.0f, amountStep = 0.0f, fullLowest = 2.0f, atRest = 0.0f;
        for (int a = 0; a <= 100; a++) {
            float last = volume_shapes::levelOf(s, (float)a / 100.0f, 7.9999f, edge);
            for (int k = 0; k < 16000; k++) {
                const float beat = (float)k / 2000.0f, level = volume_shapes::levelOf(s, (float)a / 100.0f, beat, edge);
                lowest = std::min(lowest, level);
                highest = std::max(highest, level);
                sharpest = std::max(sharpest, std::fabs(level - last));
                if (a == 0) atRest = std::max(atRest, std::fabs(level - 1.0f));
                if (a == 100) fullLowest = std::min(fullLowest, level);
                if (a) amountStep = std::max(amountStep, std::fabs(level - volume_shapes::levelOf(s, (float)(a - 1) / 100.0f, beat, edge)));
                last = level;
            }
        }
        char what[200];
        std::snprintf(what, sizeof what, "%s is nothing at rest, never above the sound, reaches %.2f at full, no edge under 2 ms (%.2f a sample step of %.1f), one hundredth of the dial moves it %.2f at most",
                      kNames[s], (double)fullLowest, (double)sharpest, kBeat / 2000.0, (double)amountStep);
        expect(what, atRest < 1e-6f && highest <= 1.000001f && lowest >= -1e-6f && fullLowest < 0.05f && sharpest < 0.16f && amountStep < 0.45f);
    }
    float apart = 1.0f;
    for (int a = 15; a <= 100; a += 5)
        for (int one = 0; one < kVolumeEffects; one++)
            for (int other = one + 1; other < kVolumeEffects; other++) {
                float widest = 0.0f;
                for (int k = 0; k < 4000; k++) widest = std::max(widest, std::fabs(volume_shapes::levelOf(one, (float)a / 100.0f, (float)k / 1000.0f, edge) - volume_shapes::levelOf(other, (float)a / 100.0f, (float)k / 1000.0f, edge)));
                apart = std::min(apart, widest);
            }
    expect(said("no two of them are the same at any place of the dial, the closest pair is %.2f apart", apart), apart > 0.15f);
}

void restIsUntouched() {
    Rig with, without;
    without.withEffects = false;
    bool same = true;
    for (Rig* rig : { &with, &without }) rig->record(4, tone);
    for (int b = 0; b < 3000; b++) same = same && with.block(tone).loop == without.block(tone).loop;
    expect("a loop without effects is untouched to the last bit", same);
    with.effects->set(0, 1, 0.8f);
    bool changed = false;
    for (int b = 0; b < 500; b++) changed = changed || with.block(tone).loop != without.block(tone).loop;
    with.effects->set(0, 1, 0.0f);
    for (int b = 0; b < 200; b++) { with.block(tone); without.block(tone); }
    bool back = true;
    for (int b = 0; b < 500; b++) back = back && with.block(tone).loop == without.block(tone).loop;
    expect("with an effect it changes, and taken off again it is untouched to the last bit", changed && back);
}

void takeSoundsAsPlayed(const char* name, double startBeats, int beats, const std::vector<float>& amounts) {
    Rig rig;
    for (int b = 0; b < (int)(startBeats * kBeat / kN); b++) rig.block(steady);
    for (int s = 0; s < kVolumeEffects; s++) rig.effects->set(kLiveEffectsHost, s, amounts[(size_t)s]);
    rig.effects->switchLive(true);
    for (int b = 0; b < (int)(16 * kBeat / kN); b++) rig.block(tone);
    Sound played;
    rig.record(beats, tone, &played, amounts);
    rig.effects->switchLive(false);
    Sound looped;
    while (looped.size() < played.size() * 2) {
        const Sound loop = rig.block([](double) { return 0.0f; }).loop;
        looped.insert(looped.end(), loop.begin(), loop.end());
    }
    const size_t length = (size_t)(beats * kBeat), recorded = (size_t)std::ceil(beats * kBeat / kN) * kN, late = recorded - length;
    double worst = 0.0, loudest = 0.0;
    for (size_t i = LoopEngine::kSeam; i + LoopEngine::kSeam < length; i++) {
        worst = std::max(worst, (double)std::fabs(looped[i] - played[i + late]));
        loudest = std::max(loudest, (double)std::fabs(played[i]));
    }
    expect(std::string(name) + said(": the first pass of the loop is what was heard live, %.0f dB apart", decibels(worst / loudest)), worst < 0.0001 * loudest);
}

void anOverdubSoundsAsPlayed() {
    Rig with, alone;
    const auto hand = [](double at) { return 0.3f * (float)std::sin(at * 0.041); };
    Sound second, looped, firstAlone, together;
    for (Rig* rig : { &with, &alone }) {
        rig->record(4, tone);
        rig->effects->set(0, 0, 0.7f);
        rig->effects->set(0, 7, 0.5f);
        for (int b = 0; b < (int)(2.5 * kBeat / kN); b++) rig->block(steady);
    }
    with.effects->set(kLiveEffectsHost, 1, 0.8f);
    with.effects->set(kLiveEffectsHost, 6, 0.4f);
    with.effects->switchLive(true);
    for (int b = 0; b < 100; b++) { with.block(hand); alone.block(hand); }
    const int length = (int)(4 * kBeat), blocks = (length + kN - 1) / kN;
    with.set("rec", 1.0, 1);
    with.effects->set(1, 1, 0.8f);
    with.effects->set(1, 6, 0.4f);
    for (int b = 0; b < blocks; b++) {
        if (b == blocks * 3 / 5) { with.set("finishtarget", length, 1); with.set("finishreq", 1.0, 1); with.set("rec", 0.0, 1); }
        const auto h = with.block(hand);
        second.insert(second.end(), h.live.begin(), h.live.end());
        firstAlone = alone.block(hand).loop;
        for (int i = 0; i < kN && b < blocks - 1; i++) together.push_back(h.loop[(size_t)i] - firstAlone[(size_t)i]);
    }
    bool untouched = true;
    for (const float x : together) untouched = untouched && x == 0.0f;
    expect("a loop is untouched by the live effects while a second take runs over it", untouched);
    with.effects->switchLive(false);
    while ((int)looped.size() < length) {
        const Sound both = with.block([](double) { return 0.0f; }).loop, first = alone.block([](double) { return 0.0f; }).loop;
        for (int i = 0; i < kN; i++) looped.push_back(both[(size_t)i] - first[(size_t)i]);
    }
    const size_t late = (size_t)(blocks * kN - length);
    double worst = 0.0;
    for (size_t i = LoopEngine::kSeam; i + LoopEngine::kSeam < (size_t)length; i++) worst = std::max(worst, (double)std::fabs(looped[i] - second[i + late]));
    expect(said("an overdub finished early and run on to its length sounds as it was heard live, %.0f dB apart", decibels(worst / 0.3)), worst < 0.0001 * 0.3);
}

void noClicks() {
    Rig rig;
    rig.record(3, steady);
    Sound heard;
    float sharpest = 0.0f;
    const auto run = [&](int blocks) {
        for (int b = 0; b < blocks; b++) {
            const Sound loop = rig.block(steady).loop;
            heard.insert(heard.end(), loop.begin(), loop.end());
        }
    };
    run(20);
    heard.clear();
    for (int s = 0; s < kVolumeEffects; s++) {
        rig.effects->set(0, s, 1.0f);
        run(1500);
        rig.effects->set(0, s, 0.3f);
        run(400);
        rig.effects->set(0, s, 0.0f);
        run(300);
    }
    for (int s = 0; s < kVolumeEffects; s++) rig.effects->set(0, s, 0.4f);
    run(2000);
    rig.manual = 2.0f;
    run(1000);
    rig.manual = 0.5f;
    run(1000);
    rig.manual = 1.0f;
    run(500);
    sharpest = worstStep(heard);
    expect(said("no click when one comes, moves or goes, over the loop's seam, at half and double speed: steepest %.4f a sample on a level of 0.5", (double)sharpest), sharpest < 0.5f / 45.0f);
    heard.clear();
    rig.set("play", 0.0);
    run(30);
    rig.set("play", 1.0);
    run(300);
    expect(said("no click at stop and start: steepest %.4f", (double)worstStep(heard)), worstStep(heard) < 0.5f / 60.0f);
}

void noClicksOverDoubleSpeed() {
    for (const double speed : { 2.02, 2.5 })
        for (const double beats : { 2.0, 3.0, 4.0 }) {
            auto effects = std::make_unique<VolumeEffects>();
            effects->set(0, 4, 1.0f);
            effects->set(0, 5, 0.7f);
            VolumeShaper shaper;
            float gain[kN];
            const double length = beats * kBeat;
            double phase = 0.0;
            float last = 1.0f, sharpest = 0.0f;
            for (int b = 0; b < 20000; b++) {
                if (b % 97 == 50) effects->set(0, 5, (b / 97) % 2 ? 1.0f : 0.3f);
                const double before = phase;
                phase = std::fmod(phase + speed * kN, length);
                const SongBeat song{ length, kBeat };
                shaper.take(*effects, 0, true);
                shaper.levels(song.spanEndingAt(phase, SongBeat::advanceBetween(before, phase, length, speed * kN, kN)), gain, kN);
                for (int i = 0; i < kN; i++) {
                    if (b > 10) sharpest = std::max(sharpest, std::fabs(gain[i] - last));
                    last = gain[i];
                }
            }
            char what[128];
            std::snprintf(what, sizeof what, "no click at speed %.2f over a loop of %.0f beats: steepest %.3f a sample", speed, beats, (double)sharpest);
            expect(what, sharpest < 1.0f / 20.0f);
        }
}

void aPlaceThatAllButStandsStillIsDrawnInItsBlock() {
    auto effects = std::make_unique<VolumeEffects>();
    effects->set(0, 4, 1.0f);
    effects->set(0, 5, 0.7f);
    bool inside = true, silentFault = true;
    for (const double moved : { 0.0, 1.0e-9, -1.0e-9, 1.0e-13, -1.0e-13, 1.0e-300, -1.0e-300 })
        for (const double from : { 0.0, 0.2503, 1.75, 7.999 }) {
            VolumeShaper shaper;
            float room[kN + 16];
            for (float& v : room) v = -7.0f;
            for (int b = 0; b < 3; b++) {
                shaper.take(*effects, 0, true);
                const double at = from + moved * b;
                shaper.levels({ at, at + moved, 0.01f }, room + 8, kN);
            }
            for (int i = 0; i < 8; i++) inside = inside && room[i] == -7.0f && room[kN + 8 + i] == -7.0f;
            for (int i = 0; i < kN; i++) silentFault = silentFault && room[8 + i] >= 0.0f && room[8 + i] <= 1.0f;
        }
    expect("a place that all but stands still, going either way, is drawn inside its block", inside);
    expect("and its levels stay between nothing and full", silentFault);
}

void clearKeepsItsShape() {
    Rig rig;
    rig.record(4, steady);
    rig.effects->set(0, 4, 0.567f);
    for (int b = 0; b < 700; b++) rig.block(steady);
    const auto lastOf = [&] { return rig.block(steady).loop.back(); };
    float before = lastOf();
    for (int b = 0; b < 800 && before > 0.05f; b++) before = lastOf();
    rig.wipe = 1.0f;
    rig.effects->set(0, 4, 0.0f);
    float loudest = 0.0f;
    for (int b = 0; b < 8; b++) for (const float x : rig.block(steady).loop) loudest = std::max(loudest, std::fabs(x));
    expect(said("a loop cleared in a silent moment of its effect stays silent, the effect does not fall off first (%.3f)", (double)loudest), loudest < 0.08f);
    rig.wipe = 0.0f;
    rig.record(4, steady);
    bool clean = true;
    for (int b = 0; b < 300; b++) {
        const Sound loop = rig.block(steady).loop;
        if (b > 10) clean = clean && std::all_of(loop.begin(), loop.end(), [](float x) { return x == 0.5f; });
    }
    expect("the next take on that pad starts clean", clean);
}

void staysOnItsPlace() {
    Rig rig;
    rig.record(4, steady);
    for (int s : { 0, 7 }) rig.effects->set(0, s, 0.8f);
    for (int b = 0; b < 400; b++) rig.block(steady);
    std::vector<float> atPlace((size_t)(4 * kBeat / 64) + 2, -1.0f);
    double worst = 0.0;
    int seen = 0;
    const auto look = [&](int blocks) {
        for (int b = 0; b < blocks; b++) {
            const float x = rig.block(steady).loop.back();
            const double place = rig.engine->readPosition(0);
            float& there = atPlace[(size_t)(place / 64.0)];
            if (there < 0.0f) there = x;
            else { worst = std::max(worst, (double)std::fabs(there - x)); seen++; }
        }
    };
    look(3000);
    rig.set("play", 0.0);
    for (int b = 0; b < 777; b++) rig.block(steady);
    rig.set("play", 1.0);
    for (int b = 0; b < 20; b++) rig.block(steady);
    look(3000);
    rig.manual = 0.5f;
    look(3000);
    expect(said("every pass has the same shape at the same place, also after a stop and at half speed (%.3f of 0.5 at most)", worst), worst < 0.35 && seen > 5000);
    rig.manual = 1.0f;
    rig.engine->startEveryLoopAtTheTop({ rig.before, rig.before, rig.before });
    for (int b = 0; b < 20; b++) rig.block(steady);
    worst = 0.0;
    look(3000);
    expect(said("and after a start from the top (%.3f)", worst), worst < 0.35);
}
}

int main() {
    shapesHold();
    restIsUntouched();
    for (int s = 0; s < kVolumeEffects; s++) {
        std::vector<float> one(kVolumeEffects, 0.0f);
        one[(size_t)s] = 0.7f;
        takeSoundsAsPlayed((std::string(kNames[s]) + ", from the bar, 4 beats").c_str(), 0.0, 4, one);
    }
    takeSoundsAsPlayed("three together, begun between two beats, 8 beats", 1.37, 8, { 0.6f, 0.0f, 0.0f, 0.5f, 0.0f, 0.4f, 0.0f, 0.0f });
    takeSoundsAsPlayed("all eight, 16 beats", 3.0, 16, std::vector<float>(kVolumeEffects, 0.35f));
    takeSoundsAsPlayed("a take over the end of the phrase", 14.0, 4, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.7f, 0.6f });
    anOverdubSoundsAsPlayed();
    noClicks();
    noClicksOverDoubleSpeed();
    aPlaceThatAllButStandsStillIsDrawnInItsBlock();
    clearKeepsItsShape();
    staysOnItsPlace();
    std::printf("volume-effects: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

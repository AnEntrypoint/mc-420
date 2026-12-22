#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr int kN = 64;
constexpr double kBeat = 24000.0;

double folded(double x, double len) { return x - std::floor(x / len) * len; }

struct Controls {
    std::map<std::string, float*> zones;
    bool first = false;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) first = std::strcmp(n, "looper 0") == 0; }
    void closeBox() {}
    void add(const char* n, float* z) { if (first) zones[n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

struct Case { const char* name; double masterBeats, loopBeats, swingSamples, gridBeats, skipSamples, backSamples; bool skipWhileRecording = false; };

double slipBeats(const Case& c) {
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(64u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    const double masterLen = c.masterBeats * kBeat, loopLen = c.loopBeats * kBeat;
    std::vector<double> phase(kN);
    std::vector<float> in(kN, 0.5f), out(kN);
    aloop::LoopEngine::Inputs inputs{};
    inputs.masterPhase = phase.data();
    inputs.prevFiltIn = in.data();
    inputs.masterLen = (float)masterLen;
    inputs.recordedBeats = (float)c.masterBeats;
    inputs.effSpeed = 1.0f;
    inputs.manualSpeed = 1.0f;
    Controls ui;
    engine->buildUserInterface(&ui);
    auto set = [&](const char* name, double v) { *ui.zones.at(name) = (float)v; };
    set("play", 1.0);
    double at = 0.0, first = -1.0, last = 0.0;
    const int recordFrom = (int)(masterLen / kN) * 2;
    const int recordTo = recordFrom + (int)std::ceil((loopLen - (c.skipWhileRecording ? c.skipSamples : 0.0)) / kN);
    const int blocks = recordTo + (int)(64.0 * kBeat / kN);
    for (int b = 0; b < blocks; b++) {
        if (b == recordFrom) { set("finishreq", 0.0); set("rec", 1.0); }
        if (b == recordTo) { set("finishtarget", loopLen); set("finishreq", 1.0); set("rec", 0.0); }
        if (b == recordTo + 1000) at -= c.backSamples;
        if (c.skipSamples > 0.0 && b == (c.skipWhileRecording ? recordFrom + 200 : recordTo + 1000)) {
            engine->skip((int64_t)c.skipSamples, inputs);
            at += c.skipSamples;
        }
        const bool swing = b > recordTo + 2000 && b < blocks - 500;
        for (int i = 0; i < kN; i++) {
            const double p = folded(at + i, masterLen);
            const bool odd = swing && std::fmod(std::floor(p / kBeat / c.gridBeats), 2.0) != 0.0;
            phase[(size_t)i] = folded(p - (odd ? c.swingSamples : 0.0), masterLen);
        }
        engine->compute(kN, inputs, out.data(), nullptr);
        at += kN;
        const double offset = folded((double)*ui.zones.at("readposdiag2") - (at - 1.0), loopLen);
        if (b == recordTo + 500) first = offset;
        last = offset;
    }
    const double half = loopLen * 0.5;
    return (folded(last - first + half, loopLen) - half) / kBeat;
}

struct EarlyStop { bool lengthExact; double worstSampleOffset; };

EarlyStop stoppedEarly(double masterBeats, double loopBeats, double framesShort) {
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(64u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    const double masterLen = masterBeats * kBeat, loopLen = loopBeats * kBeat;
    const double kRamp = 4194304.0;
    std::vector<double> phase(kN);
    std::vector<float> in(kN), out(kN);
    aloop::LoopEngine::Inputs inputs{};
    inputs.masterPhase = phase.data();
    inputs.prevFiltIn = in.data();
    inputs.masterLen = (float)masterLen;
    inputs.recordedBeats = (float)masterBeats;
    inputs.effSpeed = 1.0f;
    inputs.manualSpeed = 1.0f;
    Controls ui;
    engine->buildUserInterface(&ui);
    auto set = [&](const char* name, double v) { *ui.zones.at(name) = (float)v; };
    set("play", 1.0);
    const long recordFrom = 1000, stopPress = recordFrom + (long)((loopLen - framesShort) / kN);
    const long takeEnd = recordFrom + (long)(loopLen / kN) + 1;
    const long blocks = takeEnd + (long)(3.0 * loopLen / kN);
    const double armed = (double)recordFrom * kN;
    EarlyStop result{false, 0.0};
    for (long b = 0; b < blocks; b++) {
        if (b == recordFrom) { set("finishreq", 0.0); set("rec", 1.0); }
        if (b == stopPress) { set("finishtarget", loopLen); set("finishreq", 1.0); set("rec", 0.0); }
        if (b == stopPress + 40) set("finishreq", 0.0);
        const double at = (double)b * kN;
        for (int i = 0; i < kN; i++) {
            phase[(size_t)i] = folded(at + i, masterLen);
            in[(size_t)i] = (float)((at + i) / kRamp);
        }
        engine->compute(kN, inputs, out.data(), nullptr);
        if (b < takeEnd + 10) continue;
        for (int i = 0; i < kN; i++) {
            const double intoLoop = folded(at + i - armed, loopLen);
            if (intoLoop < 300.0) continue;
            const double offset = std::fabs((double)out[(size_t)i] * kRamp - (armed + intoLoop));
            if (offset > result.worstSampleOffset) result.worstSampleOffset = offset;
        }
    }
    result.lengthExact = *ui.zones.at("writeidx") == (float)loopLen && *ui.zones.at("wraplen") == (float)loopLen;
    return result;
}
}

int main() {
    const Case cases[] = {
        {"steady, 1-beat first loop, 4-beat bassline", 1, 4, 0, 0.5, 0, 0},
        {"shuffle 1/8, 1-beat first loop, 4-beat bassline", 1, 4, 1920, 0.5, 0, 0},
        {"shuffle 1/16, 4-beat first loop, 16-beat bassline", 4, 16, 960, 0.25, 0, 0},
        {"phase nudged back 100 samples, 1-beat first loop", 1, 4, 0, 0.5, 0, 100},
        {"stall of 5000 samples skipped, 1-beat first loop", 1, 4, 0, 0.5, 5000, 0},
        {"stall of 60000 samples skipped, 1-beat first loop", 1, 4, 0, 0.5, 60000, 0},
        {"stall of 20000 samples while recording", 4, 8, 0, 0.5, 20000, 0, true},
        {"shuffle 1/8, loop as long as the first loop", 4, 4, 1920, 0.5, 0, 0},
    };
    int failed = 0;
    for (const Case& c : cases) {
        const double slip = slipBeats(c);
        const bool ok = std::fabs(slip) < 0.01;
        if (!ok) failed++;
        printf("%-52s slip %+.3f beats %s\n", c.name, slip, ok ? "ok" : "SLIPPED");
    }
    const double shortBy[] = {0.0, 3600.0, 12000.0, 38400.0, 90000.0};
    for (const double framesShort : shortBy) {
        const EarlyStop take = stoppedEarly(4, 8, framesShort);
        const bool ok = take.lengthExact && take.worstSampleOffset <= 2.0;
        if (!ok) failed++;
        printf("8-beat take, stop pressed %5.0f frames early          length %s, worst sample %.2f off its place %s\n",
               framesShort, take.lengthExact ? "exact" : "WRONG", take.worstSampleOffset, ok ? "ok" : "MOVED");
    }
    printf("loop-slip: %s\n", failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}

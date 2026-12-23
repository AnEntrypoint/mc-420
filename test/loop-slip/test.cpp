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

struct UnevenMaster { double driftSamples, worstError; };

UnevenMaster laterLoopOn(double masterLen, double masterBeats, double loopBeats, double target, double minutes) {
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(64u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    const double loopLen = masterLen / masterBeats * loopBeats;
    const double cyclesPerSample = std::round(loopLen / 48.0) / loopLen;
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
    const long recordFrom = 1000, stopPress = recordFrom + (long)(loopLen / kN) - 4;
    const long takeEnd = recordFrom + (long)(loopLen / kN) + 8;
    const long blocks = takeEnd + (long)(minutes * 60.0 * 48000.0 / kN);
    UnevenMaster result{0.0, 0.0};
    for (long b = 0; b < blocks; b++) {
        if (b == recordFrom) { set("finishreq", 0.0); set("rec", 1.0); }
        if (b == stopPress) { set("finishtarget", target); set("finishreq", 1.0); set("rec", 0.0); }
        if (b == stopPress + 40) set("finishreq", 0.0);
        const double at = (double)b * kN;
        for (int i = 0; i < kN; i++) {
            phase[(size_t)i] = folded(at + i, masterLen);
            in[(size_t)i] = (float)std::sin(2.0 * M_PI * folded((at + i) * cyclesPerSample, 1.0));
        }
        engine->compute(kN, inputs, out.data(), nullptr);
        if (b < takeEnd) continue;
        for (int i = 0; i < kN; i++) result.worstError = std::max(result.worstError, std::fabs((double)out[(size_t)i] - (double)in[(size_t)i]));
        const double lead = folded((double)*ui.zones.at("readposdiag2") - (at + kN - 1.0 - (double)recordFrom * kN) + loopLen * 0.5, loopLen) - loopLen * 0.5;
        result.driftSamples = std::fabs(lead) > std::fabs(result.driftSamples) ? lead : result.driftSamples;
    }
    return result;
}

struct Journey { const char* name; double masterBeats, loopBeats, speed; bool stall, top; };

std::vector<float> placesOf(const Journey& j, float recorded) {
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(64u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    const double masterLen = j.masterBeats * kBeat, loopLen = j.loopBeats * kBeat;
    std::vector<double> phase(kN);
    std::vector<float> in(kN, recorded), out(kN), places;
    aloop::LoopEngine::Inputs inputs{};
    inputs.masterPhase = phase.data();
    inputs.prevFiltIn = in.data();
    inputs.masterLen = (float)masterLen;
    inputs.recordedBeats = (float)j.masterBeats;
    inputs.effSpeed = inputs.manualSpeed = 1.0f;
    Controls ui;
    engine->buildUserInterface(&ui);
    auto set = [&](const char* name, double v) { *ui.zones.at(name) = (float)v; };
    set("play", 1.0);
    const int recordFrom = 1000, recordTo = recordFrom + (int)(loopLen / kN), blocks = recordTo + 12000;
    double at = 0.0;
    for (int b = 0; b < blocks; b++) {
        if (b == recordFrom) { set("finishreq", 0.0); set("rec", 1.0); }
        if (b == recordTo) { set("finishtarget", loopLen); set("finishreq", 1.0); set("rec", 0.0); }
        if (b == recordTo + 40) set("finishreq", 0.0);
        if (b == recordTo + 500) inputs.effSpeed = inputs.manualSpeed = (float)j.speed;
        if (j.stall && b == recordTo + 3000) { engine->skip(37000, inputs); at += 37000.0; }
        if (j.top && b == recordTo + 5000) {
            const double now = folded(at, masterLen);
            engine->startEveryLoopAtTheTop({ now, now, now });
        }
        for (int i = 0; i < kN; i++) phase[(size_t)i] = folded(at + i, masterLen);
        engine->compute(kN, inputs, out.data(), nullptr);
        at += kN;
        if (b > recordTo + 40) places.push_back(*ui.zones.at("readposdiag2"));
    }
    return places;
}

struct Apart { double worst; bool moves; };

Apart soundlessAgainstSounding(const Journey& j) {
    const std::vector<float> with = placesOf(j, 0.5f), without = placesOf(j, 0.0f);
    const double loopLen = j.loopBeats * kBeat, half = loopLen * 0.5;
    Apart result{ 0.0, false };
    for (size_t k = 0; k < with.size(); k++) {
        result.worst = std::max(result.worst, std::fabs(folded((double)with[k] - (double)without[k] + half, loopLen) - half));
        result.moves = result.moves || without[k] != without[0];
    }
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
    struct Uneven { double masterLen, masterBeats, loopBeats, errorLimit; };
    const Uneven unevens[] = {{108863, 4, 1, 0.0001}, {108863, 4, 0.25, 0.0001}, {93397, 4, 2, 0.0001}, {72001, 3, 1, 0.15}, {108863, 4, 8, 0.0001}};
    for (const Uneven& u : unevens) {
        const double exact = u.masterLen / u.masterBeats * u.loopBeats;
        const UnevenMaster now = laterLoopOn(u.masterLen, u.masterBeats, u.loopBeats, exact, 10.0);
        const UnevenMaster rounded = laterLoopOn(u.masterLen, u.masterBeats, u.loopBeats, std::floor(exact + 0.5), 10.0);
        const bool ok = std::fabs(now.driftSamples) < 1.5 && now.worstError < u.errorLimit;
        if (!ok) failed++;
        printf("%g beats on %g samples of %g beats, 10 min: worst %.2f samples off the grid, error %.1f dBFS (whole-sample length: %.0f) %s\n",
               u.loopBeats, u.masterLen, u.masterBeats, now.driftSamples, 20.0 * std::log10(now.worstError + 1e-12), rounded.driftSamples, ok ? "ok" : "DRIFTS");
    }
    const Journey journeys[] = {
        {"4-beat loop on 1 beat", 1, 4, 1.0, false, false},
        {"1-beat loop on 4 beats, stalled for 37000 samples", 4, 1, 1.0, true, false},
        {"8-beat loop on 4 beats, sent to the top", 4, 8, 1.0, true, true},
        {"4-beat loop on 4 beats at speed 1.2", 4, 4, 1.2, true, false},
        {"4-beat loop on 4 beats at speed 0.5", 4, 4, 0.5, true, true},
    };
    for (const Journey& j : journeys) {
        const Apart apart = soundlessAgainstSounding(j);
        const bool ok = apart.moves && apart.worst < 0.1;
        if (!ok) failed++;
        printf("a take without a sound keeps the place of one with sound: %s, %.3f samples apart%s %s\n", j.name, apart.worst, apart.moves ? "" : ", STANDS STILL", ok ? "ok" : "APART");
    }
    printf("loop-slip: %s\n", failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}

#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr int kN = 64, kLoops = aloop::LoopEngine::kLoopers;
constexpr double kBeat = 24000.0, kFirst = 4 * kBeat;

struct Controls {
    std::map<std::string, float*> zones[kLoops];
    int at = -1;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) at = std::atoi(n + 6); }
    void closeBox() {}
    void add(const char* n, float* z) { if (at >= 0) zones[at][n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

struct Hash {
    uint64_t h = 1469598103934665603ull;
    void take(const float* v, int n) {
        for (int i = 0; i < n; i++) {
            uint32_t b;
            std::memcpy(&b, v + i, 4);
            h = (h ^ b) * 1099511628211ull;
        }
    }
};

template <class Engine>
auto startAtTheTop(Engine& engine, double phase, int) -> decltype(engine.startEveryLoopAtTheTop({ phase, 0.0, 0.0 })) {
    engine.startEveryLoopAtTheTop({ phase, 0.0, 0.0 });
}
template <class Engine>
void startAtTheTop(Engine&, double, long) {
    std::fprintf(stderr, "loops-bench: this engine cannot start its loops at the top\n");
    std::exit(2);
}
}

int main(int argc, char** argv) {
    const std::string scene = argc > 1 ? argv[1] : "steady";
    const int playBlocks = argc > 2 ? std::atoi(argv[2]) : 3000;
    const bool hashing = argc > 3;
    const bool floatPhase = std::getenv("LOOPS_BENCH_FLOAT_PHASE") != nullptr;
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(256u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    Controls ui;
    engine->buildUserInterface(&ui);
    std::vector<double> phase(kN);
    std::vector<float> in(kN), out(kN), soloData((size_t)kLoops * kN);
    std::vector<float*> solos;
    for (int i = 0; i < kLoops; i++) solos.push_back(soloData.data() + (size_t)i * kN);
    aloop::LoopEngine::Inputs inputs{};
    inputs.masterPhase = phase.data();
    inputs.prevFiltIn = in.data();
    inputs.masterLen = (float)kFirst;
    inputs.recordedBeats = 4.0f;
    inputs.effSpeed = 1.0f;
    inputs.manualSpeed = 1.0f;
    auto set = [&](int lp, const char* name, double v) { *ui.zones[lp].at(name) = (float)v; };
    const double beats[] = {4, 1, 2, 8, 0.5, 16, 4, 2, 1, 4};
    const int recordBlocks = (int)(16 * kBeat / kN) + 16;
    uint32_t rng = 1;
    double at = 0.0;
    Hash hash;
#ifdef ALOOP_VOLUME_SHAPER_H
    const bool shaping = scene == "shaping" || scene == "everything", shaped = scene == "shaped" || shaping;
    auto effects = std::make_unique<aloop::VolumeEffects>();
    if (shaped) inputs.effects = effects.get();
#endif
#ifdef ALOOP_LOOP_READER_H
    const bool ownMoves = scene == "own-moving" || scene == "everything", ownSound = ownMoves || scene.rfind("own", 0) == 0;
    auto strip = std::make_unique<aloop::LoopStrip>();
    auto sends = std::make_unique<aloop::LoopSends>(kN);
    inputs.strip = strip.get();
    inputs.sends = sends.get();
#endif
    const bool volumeMoves = scene == "volume", busy = scene == "busy" || volumeMoves, fromTheTop = scene == "top";
    constexpr int kBlocksPerTop = 8;
    for (int b = 0; b < recordBlocks + playBlocks; b++) {
        const int p = b - recordBlocks;
#ifdef ALOOP_VOLUME_SHAPER_H
        if (shaped && p >= 0 && (shaping ? p % 8 == 0 : p == 0))
            for (int lp = 0; lp < kLoops; lp++)
                for (int s = 0; s < aloop::kVolumeEffects; s++) effects->set(lp, s, shaping ? 0.2f + 0.6f * (float)((p / 8 + 7 * lp + 13 * s) % 64) / 64.0f : 0.3f);
#endif
#ifdef ALOOP_LOOP_READER_H
        if (ownSound && p >= 0 && (ownMoves ? p % 8 == 0 : p == 0))
            for (int lp = 0; lp < kLoops; lp++)
                for (int v = 1; v < aloop::kLoopValues; v++) {
                    const auto value = (aloop::LoopValue)v;
                    const std::string only = scene.size() > 4 && !ownMoves ? scene.substr(4) : "";
                    if ((!only.empty() && only != aloop::kLoopValueNames[v])) continue;
                    strip->set(lp, value, ownMoves ? 0.1f + 0.8f * (float)((p / 8 + 7 * lp + 13 * v) % 64) / 64.0f : value == aloop::LoopValue::Pitch ? 0.5f + 7.0f / 24.0f : 0.3f);
                }
#endif
        for (int lp = 0; lp < kLoops; lp++) {
            const double len = beats[lp % 10] * kBeat;
            if (b == 4 + lp % 5) { set(lp, "play", 1.0); set(lp, "latencybias", 100 + 13 * lp); set(lp, "finishreq", 0.0); set(lp, "rec", 1.0); }
            if (b == 4 + lp % 5 + (int)(len / kN)) { set(lp, "finishtarget", len); set(lp, "finishreq", 1.0); set(lp, "rec", 0.0); }
            if (busy && p > 0) {
                const int t = (p + lp * 37) % 900;
                if (t == 100) set(lp, "play", 0.0);
                if (t == 180) set(lp, "play", 1.0);
                if (volumeMoves && t == 300) set(lp, "vol", 0.4);
                if (volumeMoves && t == 420) set(lp, "vol", 1.0);
                if (lp == 7 && p % 2000 == 500) { set(lp, "finishreq", 0.0); set(lp, "rec", 1.0); }
                if (lp == 7 && p % 2000 == 500 + 750) { set(lp, "finishtarget", 750 * kN); set(lp, "finishreq", 1.0); set(lp, "rec", 0.0); }
                if (lp == 3 && p % 2500 == 1200) set(lp, "erase", 1.0);
                if (lp == 3 && p % 2500 == 1230) set(lp, "erase", 0.0);
            }
        }
        double speed = 1.0;
        if (busy && p > 0) {
            if (p % 1500 > 1300) speed = 0.5;
            inputs.manualSpeed = (float)speed;
            inputs.effSpeed = (float)(p % 1700 > 1600 ? speed * 1.003 : speed);
            inputs.sidechainEnv = p % 60 < 20 ? 0.5f : 0.0f;
            inputs.foldNow = p % 1100 > 1000 ? 1.0f : 0.0f;
        }
        if (fromTheTop && p > 0 && p % kBlocksPerTop == 0) {
            startAtTheTop(*engine, std::fmod(at, kFirst), 0);
            at = 0.0;
        }
        const bool swung = scene != "steady" && !fromTheTop && p > 200;
        for (int i = 0; i < kN; i++) {
            const double x = std::fmod(at, kFirst);
            const bool odd = swung && std::fmod(std::floor(x / kBeat / 0.25), 2.0) != 0.0;
            double y = x - (odd ? 960.0 : 0.0);
            const double folded = y < 0 ? y + kFirst : y;
            phase[(size_t)i] = floatPhase ? (double)(float)folded : folded;
            rng = rng * 1664525u + 1013904223u;
            in[(size_t)i] = (float)((double)rng / 4294967296.0 - 0.5);
            at += inputs.effSpeed;
        }
        engine->compute(kN, inputs, out.data(), solos.data());
        if (hashing) {
            hash.take(out.data(), kN);
            hash.take(soloData.data(), kLoops * kN);
            for (auto& z : ui.zones) for (auto& [name, v] : z) hash.take(v, 1);
        }
    }
    printf("%s %d blocks %016llx, whole-sample copy renders %llu\n", scene.c_str(), playBlocks, (unsigned long long)hash.h,
           (unsigned long long)engine->wholeSampleRenders());
    return 0;
}

#include "pitch_dial.h"
#include "pre_stage.h"
#include "post_stage.h"
#include "build_station.h"
#include "cloud_station.h"
#include "mix_controls.h"
#include "source_cut.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#if __has_include(<valgrind/callgrind.h>)
#include <valgrind/callgrind.h>
#define STAGES_BENCH_TOGGLE_COLLECT() CALLGRIND_TOGGLE_COLLECT
#else
#define STAGES_BENCH_TOGGLE_COLLECT() ((void)0)
#endif

namespace {

constexpr int kBlock = 64;
constexpr int kRate = 48000;
constexpr int kVoices = aloop::PreStage::kVoices;
constexpr int kVoiceBasePre = 3;
constexpr int kVoiceBasePost = 5;
constexpr float kVoiceNotes[kVoices] = {55.0f, 59.0f, 62.0f, 67.0f, 71.0f, 74.0f};
constexpr float kSemitoneSteps[4] = {-12.0f, -5.0f, 0.0f, 7.0f};
constexpr double kTrackedHz = 196.0;
constexpr double kLoopHz = 330.0;
constexpr double kBeatFrames = 24000.0;
constexpr double kTwoPi = 6.283185307179586;
struct StationDial { const char* name; float value; };
constexpr StationDial kBuildDials[] = {{"build/reverb", 0.6f}, {"build/roll", 0.7f}, {"build/tail", 0.7f}, {"build/gaterate", 0.7f},
                                       {"build/drive", 0.6f}, {"build/gate", 0.8f}, {"build/pump", 0.8f}, {"build/rise", 0.5f}, {"build/noise", 0.4f}};
constexpr StationDial kCloudDials[] = {{"cloud/blend", 0.9f}, {"cloud/scatter", 0.6f}, {"cloud/pitch", 0.7f},
                                       {"cloud/shimmer", 0.7f}, {"cloud/feed", 0.4f}, {"cloud/density", 1.0f}, {"cloud/reverse", 0.4f}};

struct Zones {
    std::map<std::string, float*> byLabel;
    void openTabBox(const char*) {}
    void openHorizontalBox(const char*) {}
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addButton(const char* l, float* z) { byLabel[l] = z; }
    void addCheckButton(const char* l, float* z) { byLabel[l] = z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { byLabel[l] = z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { byLabel[l] = z; }
    void addNumEntry(const char* l, float* z, float, float, float, float) { byLabel[l] = z; }
    void addHorizontalBargraph(const char* l, float* z, float, float) { byLabel[l] = z; }
    void addVerticalBargraph(const char* l, float* z, float, float) { byLabel[l] = z; }
    void declare(float*, const char*, const char*) {}
    float* operator()(const char* label) const {
        auto it = byLabel.find(label);
        if (it == byLabel.end()) {
            std::fprintf(stderr, "stages-bench: no control %s\n", label);
            std::exit(2);
        }
        return it->second;
    }
};

struct Scenario {
    bool sound;
    bool voices;
    bool controls;
    bool turningPitch = false;
};

bool scenarioNamed(const char* name, Scenario& s) {
    const std::string n = name;
    if (n == "idle") s = {false, false, false};
    else if (n == "sound") s = {true, false, false};
    else if (n == "voices") s = {true, true, false};
    else if (n == "controls") s = {true, true, true};
    else if (n == "turning") s = {true, false, false, true};
    else return false;
    return true;
}

struct Source {
    uint32_t noise = 1u;
    double sawPhase = 0.0;
    double sinePhase = 0.0;
    float nextNoise() {
        noise = noise * 1664525u + 1013904223u;
        return (float)(int32_t)noise / 2147483648.0f;
    }
    float nextDry() {
        sawPhase += kTrackedHz / kRate;
        if (sawPhase >= 1.0) sawPhase -= 1.0;
        return 0.25f * (float)(2.0 * sawPhase - 1.0) + 0.02f * nextNoise();
    }
    float nextLoop() {
        sinePhase += kLoopHz / kRate;
        if (sinePhase >= 1.0) sinePhase -= 1.0;
        return 0.2f * (float)std::sin(kTwoPi * sinePhase) + 0.02f * nextNoise();
    }
};

struct Channels {
    std::vector<std::vector<float>> data;
    std::vector<float*> ptrs;
    explicit Channels(int count) : data((size_t)count, std::vector<float>((size_t)kBlock, 0.0f)) {
        for (auto& v : data) ptrs.push_back(v.data());
    }
    float* at(int c) { return data[(size_t)c].data(); }
};

uint64_t fold(uint64_t hash, const float* x, int n) {
    for (int i = 0; i < n; i++) {
        uint32_t bits;
        std::memcpy(&bits, &x[i], sizeof bits);
        hash = (hash ^ bits) * 1099511628211ull;
    }
    return hash;
}

enum class Measured { Build, Cloud, Pre, Space, Post, Swirl, Punch, Cut };

bool measuredNamed(const char* name, Measured& m) {
    const std::string n = name;
    if (n == "build") m = Measured::Build;
    else if (n == "cloud") m = Measured::Cloud;
    else if (n == "pre") m = Measured::Pre;
    else if (n == "space") m = Measured::Space;
    else if (n == "post") m = Measured::Post;
    else if (n == "swirl") m = Measured::Swirl;
    else if (n == "punch") m = Measured::Punch;
    else if (n == "cut") m = Measured::Cut;
    else return false;
    return true;
}

}

int main(int argc, char** argv) {
    Scenario sc;
    Measured measured;
    if (argc != 4 || !measuredNamed(argv[1], measured) || !scenarioNamed(argv[2], sc)) {
        std::fprintf(stderr, "usage: stages-bench <build|cloud|pre|space|post|swirl|punch|cut> <idle|sound|voices|controls|turning> <blocks of 64 frames>\n");
        return 2;
    }
    const int blocks = std::atoi(argv[3]);

    auto build = std::make_unique<aloop::BuildStation>();
    auto cloud = std::make_unique<aloop::CloudStation>();
    auto pre = std::make_unique<aloop::PreStage>();
    auto space = std::make_unique<aloop::DubSpace>();
    auto post = std::make_unique<aloop::PostStage>();
    build->init(kRate, kBlock);
    cloud->init(kRate, kBlock);
    pre->init(kRate, kBlock);
    space->init(kRate, kBlock);
    post->init(kRate, kBlock);
    auto swirl = std::make_unique<aloop::Swirl>();
    auto punch = std::make_unique<aloop::MixPunch>();
    swirl->init(kRate, kBlock);
    punch->init(kRate, kBlock);
    aloop::SourceCut sourceCut;
    sourceCut.init(kRate, kBlock);
    Zones preZones, postZones;
    pre->buildUserInterface(&preZones);
    post->buildUserInterface(&postZones);

    aloop::MixDials mixDials;
    aloop::DubSpaceDials& spaceDials = mixDials.space;
    if (sc.controls) {
        spaceDials.delay = spaceDials.reverb = spaceDials.throwDelay = spaceDials.throwReverb = 0.5f;
        spaceDials.tone = 0.3f;
        spaceDials.warble = 0.5f;
        spaceDials.feedback = 0.8f;
        mixDials.punch.filter = 0.2f;
        for (const StationDial& d : kBuildDials) *build->controlCell(d.name) = d.value;
        for (const StationDial& d : kCloudDials) *cloud->controlCell(d.name) = d.value;
    }

    aloop::PitchDial pitchDial;
    pitchDial.init(kRate, kBlock);
    Channels dry(1), preIn(aloop::PreStage::kInputs), preOut(aloop::PreStage::kOutputs);
    Channels postIn(aloop::PostStage::kInputs), postOut(aloop::PostStage::kOutputs);
    Source src;
    uint64_t buildHash = 1469598103934665603ull, cloudHash = buildHash, preHash = buildHash, postHash = buildHash, cutHash = buildHash;
    float mix[kBlock], spaced[kBlock], cutLive[kBlock], cutLoops[kBlock], cutHarmony[kBlock], cutTap[kBlock], cutDrums[kBlock];
    for (int b = 0; b < blocks; b++) {
        const double u = (double)b / (double)blocks;
        const float freeXpose = sc.voices && u >= 0.5 ? 1.0f : 0.0f;
        if (sc.controls) {
            *preZones("HPCUT") = (float)(0.25 + 0.2 * std::sin(kTwoPi * 3.0 * u));
            *preZones("LPCUT") = (float)(1.0 - 0.6 * u);
            *preZones("LPRES") = u < 0.5 ? 0.3f : 0.8f;
            *preZones("LPSLOPE") = u < 0.4 ? 0.0f : 1.0f;
            *preZones("SEMIS") = kSemitoneSteps[(int)(u * 8.0) % 4];
            *preZones("ENGAGED") = u > 0.1 ? 1.0f : 0.0f;
            *preZones("FORMANT") = 0.5f;
            *preZones("DIV") = u > 0.3 && u < 0.8 ? 4.0f : 0.0f;
            *preZones("MLB") = 64.0f;
            *postZones("fx/dublfo/depth") = 0.7f;
            *postZones("fx/dublfo/target") = u < 0.5 ? 0.2f : 0.8f;
            *postZones("fx/dublfo/rate") = 0.5f;
            *postZones("fx/dublfo/shape") = 0.25f;
            *postZones("fx/dubgate/amt") = 0.8f;
            *postZones("fx/dubgate/pattern") = (float)((int)(u * 4.0) % 4) * 0.25f + 0.1f;
            *postZones("GLITCHFOLD") = u > 0.85 ? 1.0f : 0.0f;
            mixDials.swirl = u < 0.5 ? 0.1f : 0.9f;
            mixDials.punch.lowCut = u > 0.2 && u < 0.5 ? 1.0f : 0.0f;
            mixDials.punch.sweep = u > 0.5 && u < 0.7 ? 1.0f : 0.0f;
            mixDials.punch.tapeStop = u > 0.8 ? 1.0f : 0.0f;
        }
        if (sc.turningPitch) {
            const aloop::PitchDial::Shift shift = pitchDial.turn((float)std::round(12.0 * std::sin(kTwoPi * 3.0 * u)), false, 0.0f);
            *preZones("SEMIS") = shift.semitones;
            *preZones("ENGAGED") = shift.runs ? 1.0f : 0.0f;
        }
        const double beatStart = std::fmod((double)b * kBlock / kBeatFrames, 1.0);
        const double beatNext = std::fmod((double)(b + 1) * kBlock / kBeatFrames, 1.0);
        build->setGatePhases(beatStart, beatNext);
        post->setGatePhases(beatStart, beatNext);

        for (int i = 0; i < kBlock; i++) {
            dry.at(0)[i] = sc.sound ? src.nextDry() : 0.0f;
            preIn.at(1)[i] = sc.sound ? src.nextLoop() : 0.0f;
            preIn.at(2)[i] = freeXpose;
        }
        for (int v = 0; v < kVoices; v++) {
            const double start = 0.1 + 0.025 * v;
            const double stop = v % 2 ? 0.6 : 0.9;
            const float gate = sc.voices && u >= start && u < stop ? 1.0f : 0.0f;
            for (int i = 0; i < kBlock; i++) {
                preIn.at(kVoiceBasePre + 2 * v)[i] = kVoiceNotes[v];
                preIn.at(kVoiceBasePre + 2 * v + 1)[i] = gate;
                postIn.at(kVoiceBasePost + 2 * v)[i] = kVoiceNotes[v];
                postIn.at(kVoiceBasePost + 2 * v + 1)[i] = gate;
            }
        }

        if (measured == Measured::Cloud) STAGES_BENCH_TOGGLE_COLLECT();
        cloud->process(dry.at(0), preIn.at(1), kBlock);
        cloud->duckLoops(preIn.at(1), kBlock);
        if (measured == Measured::Cloud) STAGES_BENCH_TOGGLE_COLLECT();
        cloudHash = fold(cloudHash, dry.at(0), kBlock);
        std::memcpy(preIn.at(0), dry.at(0), sizeof(float) * kBlock);

        if (measured == Measured::Pre) STAGES_BENCH_TOGGLE_COLLECT();
        pre->compute(kBlock, preIn.ptrs.data(), preOut.ptrs.data());
        if (measured == Measured::Pre) STAGES_BENCH_TOGGLE_COLLECT();
        for (int c = 0; c < aloop::PreStage::kOutputs; c++) preHash = fold(preHash, preOut.at(c), kBlock);

        std::memcpy(cutLive, preOut.at(0), sizeof cutLive);
        std::memcpy(cutLoops, preOut.at(1), sizeof cutLoops);
        std::memcpy(cutHarmony, preOut.at(3), sizeof cutHarmony);
        std::memcpy(cutDrums, dry.at(0), sizeof cutDrums);
        if (measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();
        sourceCut.cutBeforeTheSends(sc.controls, cutLive, cutLoops, cutHarmony, kBlock);
        if (measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();

        if (measured == Measured::Swirl) STAGES_BENCH_TOGGLE_COLLECT();
        swirl->process(mixDials.swirl, mixDials.modRate, kBeatFrames, preOut.at(0), kBlock);
        if (measured == Measured::Swirl) STAGES_BENCH_TOGGLE_COLLECT();
        if (measured == Measured::Space) STAGES_BENCH_TOGGLE_COLLECT();
        space->process(preOut.at(0), spaced, kBlock, spaceDials);
        if (measured == Measured::Space) STAGES_BENCH_TOGGLE_COLLECT();
        std::memcpy(postIn.at(0), spaced, sizeof spaced);
        std::memcpy(postIn.at(1), spaced, sizeof spaced);
        std::memcpy(postIn.at(2), preOut.at(3), sizeof(float) * kBlock);
        std::memcpy(postIn.at(3), preOut.at(1), sizeof(float) * kBlock);
        for (int i = 0; i < kBlock; i++) postIn.at(4)[i] = freeXpose;
        if (measured == Measured::Post || measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();
        if (measured == Measured::Cut) post->shapeBesideTheMain(sourceCut.removedLive());
        post->compute(kBlock, postIn.ptrs.data(), postOut.ptrs.data());
        if (measured == Measured::Post || measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();
        std::memcpy(cutTap, postOut.at(2), sizeof cutTap);
        if (measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();
        sourceCut.giveBackToTheTake(cutTap, kBlock);
        sourceCut.silence(cutDrums, kBlock);
        sourceCut.giveBackToTheResample(cutLoops, kBlock);
        if (measured == Measured::Cut) STAGES_BENCH_TOGGLE_COLLECT();
        for (const float* x : { cutLive, cutLoops, cutHarmony, cutTap, cutDrums }) cutHash = fold(cutHash, x, kBlock);
        for (int c = 0; c < aloop::PostStage::kOutputs; c++) postHash = fold(postHash, postOut.at(c), kBlock);

        std::memcpy(mix, postOut.at(0), sizeof mix);
        if (measured == Measured::Build) STAGES_BENCH_TOGGLE_COLLECT();
        build->process(mix, kBlock);
        if (measured == Measured::Build) STAGES_BENCH_TOGGLE_COLLECT();
        if (measured == Measured::Punch) STAGES_BENCH_TOGGLE_COLLECT();
        punch->process(mix, kBlock, mixDials.punch, kBeatFrames);
        if (measured == Measured::Punch) STAGES_BENCH_TOGGLE_COLLECT();
        buildHash = fold(buildHash, mix, kBlock);
    }
    std::printf("%s %d blocks build %016llx cloud %016llx pre %016llx post %016llx cut %016llx\n", argv[2], blocks, (unsigned long long)buildHash,
                (unsigned long long)cloudHash, (unsigned long long)preHash, (unsigned long long)postHash, (unsigned long long)cutHash);
    return 0;
}

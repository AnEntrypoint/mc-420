#include "remembered_math.h"
#include "snacPeriodTracker.h"

#include <algorithm>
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
#define FAUST_SPEED_TOGGLE_COLLECT() CALLGRIND_TOGGLE_COLLECT
#else
#define FAUST_SPEED_TOGGLE_COLLECT() ((void)0)
#endif

#define FAUSTFLOAT float
struct FaustMeta { void declare(const char*, const char*) {} };
struct FaustUI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    std::string full(const char* label) const {
        std::string p;
        for (auto& g : path) if (!g.empty()) { p += g; p += "/"; }
        p += label;
        return p;
    }
    void openTabBox(const char* l) { path.push_back(l ? l : ""); }
    void openHorizontalBox(const char* l) { path.push_back(l ? l : ""); }
    void openVerticalBox(const char* l) { path.push_back(l ? l : ""); }
    void closeBox() { if (!path.empty()) path.pop_back(); }
    void addButton(const char* l, float* z) { zones[full(l)] = z; }
    void addCheckButton(const char* l, float* z) { zones[full(l)] = z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addNumEntry(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalBargraph(const char* l, float* z, float, float) { zones[full(l)] = z; }
    void addVerticalBargraph(const char* l, float* z, float, float) { zones[full(l)] = z; }
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
    float* zone(const char* name) {
        static float unknownZone = 0.0f;
        const std::string suffix = std::string("/") + name;
        for (auto& kv : zones) {
            const std::string& k = kv.first;
            if (k == name || (k.size() >= suffix.size() && k.compare(k.size() - suffix.size(), suffix.size(), suffix) == 0)) return kv.second;
        }
        std::fprintf(stderr, "stage: no zone %s\n", name);
        return &unknownZone;
    }
};
#define Meta FaustMeta
#define UI FaustUI
#define dsp FaustDspBase
struct FaustDspBase { virtual ~FaustDspBase() {} };
#include "pitch_ffi.h"
#if __has_include("fastmath.cpp")
#include "fastmath.cpp"
#endif
namespace aloopfaustpre {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_pre.cpp"
}
namespace aloopfaustpost {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_post.cpp"
}
#undef dsp

using PreDsp = aloopfaustpre::AloopPreDsp;
using PostDsp = aloopfaustpost::AloopPostDsp;

extern "C" [[gnu::noinline]] void measure_pre(PreDsp* d, int frames, float** in, float** out) {
    d->compute(frames, in, out);
    __asm__ __volatile__("" ::: "memory");
}
extern "C" [[gnu::noinline]] void measure_post(PostDsp* d, int frames, float** in, float** out) {
    d->compute(frames, in, out);
    __asm__ __volatile__("" ::: "memory");
}

namespace {

constexpr int kVoices = 6;
constexpr float kVoiceNotes[kVoices] = {55.0f, 59.0f, 62.0f, 67.0f, 71.0f, 74.0f};
constexpr float kSemitoneSteps[4] = {-12.0f, -5.0f, 0.0f, 7.0f};
constexpr float kTrackedHz = 196.0f;
constexpr double kSampleRate = 48000.0;

struct Scenario {
    bool sound;
    bool voices;
    bool movedControls;
};

bool scenarioNamed(const std::string& name, Scenario& s) {
    if (name == "idle") { s = {false, false, false}; return true; }
    if (name == "sound") { s = {true, false, false}; return true; }
    if (name == "voices") { s = {true, true, false}; return true; }
    if (name == "controls") { s = {true, true, true}; return true; }
    return false;
}

struct Channels {
    std::vector<std::vector<float>> data;
    std::vector<float*> ptrs;
    Channels(int count, int frames) : data((size_t)count, std::vector<float>((size_t)frames, 0.0f)) {
        for (auto& v : data) ptrs.push_back(v.data());
    }
    float* at(int c) { return data[(size_t)c].data(); }
};

struct Source {
    uint32_t noise = 1u;
    double sawPhase = 0.0;
    double sinePhase = 0.0;
    float nextNoise() {
        noise = noise * 1664525u + 1013904223u;
        return (float)(int32_t)noise / 2147483648.0f;
    }
    float nextDry() {
        sawPhase += kTrackedHz / kSampleRate;
        if (sawPhase >= 1.0) sawPhase -= 1.0;
        return 0.25f * (float)(2.0 * sawPhase - 1.0) + 0.02f * nextNoise();
    }
    float nextLoop() {
        sinePhase += 330.0 / kSampleRate;
        if (sinePhase >= 1.0) sinePhase -= 1.0;
        return 0.2f * (float)std::sin(6.283185307179586 * sinePhase) + 0.02f * nextNoise();
    }
};

uint64_t fold(uint64_t hash, const float* x, int n) {
    for (int i = 0; i < n; i++) hash = (hash ^ aloop::floatBits(x[i])) * 1099511628211ull;
    return hash;
}

}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: stage <idle|sound|voices|controls> <frames> <blocks> [raw float dump]\n");
        return 2;
    }
    Scenario sc;
    if (!scenarioNamed(argv[1], sc)) { std::fprintf(stderr, "stage: unknown scenario %s\n", argv[1]); return 2; }
    const int frames = std::atoi(argv[2]);
    const int blocks = std::atoi(argv[3]);
    std::FILE* dump = argc > 4 && std::strcmp(argv[4], "-") != 0 ? std::fopen(argv[4], "wb") : nullptr;
    const char* collected = std::getenv("FAUST_SPEED_COLLECT");
    const bool collectPre = collected && std::strcmp(collected, "pre") == 0;
    const bool collectPost = collected && std::strcmp(collected, "post") == 0;

    auto pre = std::make_unique<PreDsp>();
    auto post = std::make_unique<PostDsp>();
    pre->init((int)kSampleRate);
    post->init((int)kSampleRate);
    FaustUI preUi, postUi;
    pre->buildUserInterface(&preUi);
    post->buildUserInterface(&postUi);

    Channels preIn(pre->getNumInputs(), frames), preOut(pre->getNumOutputs(), frames);
    Channels postIn(post->getNumInputs(), frames), postOut(post->getNumOutputs(), frames);
    const int preVoiceBase = 3, postVoiceBase = 5;

    float* extFreq = preUi.zone("fx/extfreqdet");
    float* hpCut = preUi.zone("HPCUT");
    float* lpCut = preUi.zone("LPCUT");
    float* lpRes = preUi.zone("LPRES");
    float* lpSlope = preUi.zone("LPSLOPE");
    float* semis = preUi.zone("SEMIS");
    float* engaged = preUi.zone("ENGAGED");
    float* formant = preUi.zone("FORMANT");
    float* divisor = preUi.zone("DIV");
    float* masterLoopBlocks = preUi.zone("MLB");
    float* lfoDepth = postUi.zone("fx/dublfo/depth");
    float* lfoTarget = postUi.zone("fx/dublfo/target");
    float* lfoRate = postUi.zone("fx/dublfo/rate");
    float* lfoShape = postUi.zone("fx/dublfo/shape");
    float* gateAmount = postUi.zone("fx/dubgate/amt");
    float* gatePattern = postUi.zone("fx/dubgate/pattern");
    float* gateClock = postUi.zone("fx/dubgate/clockphase");
    float* glitchFold = postUi.zone("GLITCHFOLD");

    Source src;
    uint64_t preHash = 1469598103934665603ull, postHash = 1469598103934665603ull;
    for (int b = 0; b < blocks; b++) {
        const double u = (double)b / (double)blocks;
        const float freeXpose = sc.voices && u >= 0.5 ? 1.0f : 0.0f;
        if (sc.voices) *extFreq = kTrackedHz;
        if (sc.movedControls) {
            *hpCut = (float)(0.25 + 0.2 * std::sin(6.283185307179586 * 3.0 * u));
            *lpCut = (float)(1.0 - 0.6 * u);
            *lpRes = u < 0.5 ? 0.3f : 0.8f;
            *lpSlope = u < 0.4 ? 0.0f : 1.0f;
            *semis = kSemitoneSteps[(int)(u * 8.0) % 4];
            *engaged = u > 0.1 ? 1.0f : 0.0f;
            *formant = 0.5f;
            *divisor = u > 0.3 && u < 0.8 ? 4.0f : 0.0f;
            *masterLoopBlocks = 64.0f;
            *lfoDepth = 0.7f;
            *lfoTarget = u < 0.5 ? 0.2f : 0.8f;
            *lfoRate = 0.5f;
            *lfoShape = 0.25f;
            *gateAmount = 0.8f;
            *gatePattern = (float)((int)(u * 4.0) % 4) * 0.25f + 0.1f;
            *gateClock = (float)std::fmod((double)b * frames / 24000.0, 1.0);
            *glitchFold = u > 0.85 ? 1.0f : 0.0f;
        }
        for (int i = 0; i < frames; i++) {
            preIn.at(0)[i] = sc.sound ? src.nextDry() : 0.0f;
            preIn.at(1)[i] = sc.sound ? src.nextLoop() : 0.0f;
            preIn.at(2)[i] = freeXpose;
        }
        for (int v = 0; v < kVoices; v++) {
            const double start = 0.1 + 0.025 * v;
            const double stop = v % 2 ? 0.6 : 0.9;
            const float gate = sc.voices && u >= start && u < stop ? 1.0f : 0.0f;
            for (int i = 0; i < frames; i++) {
                preIn.at(preVoiceBase + 2 * v)[i] = kVoiceNotes[v];
                preIn.at(preVoiceBase + 2 * v + 1)[i] = gate;
                postIn.at(postVoiceBase + 2 * v)[i] = kVoiceNotes[v];
                postIn.at(postVoiceBase + 2 * v + 1)[i] = gate;
            }
        }
        if (collectPre) FAUST_SPEED_TOGGLE_COLLECT();
        measure_pre(pre.get(), frames, preIn.ptrs.data(), preOut.ptrs.data());
        if (collectPre) FAUST_SPEED_TOGGLE_COLLECT();
        for (int i = 0; i < frames; i++) {
            postIn.at(0)[i] = preOut.at(0)[i];
            postIn.at(1)[i] = preOut.at(2)[i];
            postIn.at(2)[i] = preOut.at(3)[i];
            postIn.at(3)[i] = preOut.at(1)[i];
            postIn.at(4)[i] = freeXpose;
        }
        if (collectPost) FAUST_SPEED_TOGGLE_COLLECT();
        measure_post(post.get(), frames, postIn.ptrs.data(), postOut.ptrs.data());
        if (collectPost) FAUST_SPEED_TOGGLE_COLLECT();
        for (int c = 0; c < pre->getNumOutputs(); c++) {
            preHash = fold(preHash, preOut.at(c), frames);
            if (dump) std::fwrite(preOut.at(c), sizeof(float), (size_t)frames, dump);
        }
        for (int c = 0; c < post->getNumOutputs(); c++) {
            postHash = fold(postHash, postOut.at(c), frames);
            if (dump) std::fwrite(postOut.at(c), sizeof(float), (size_t)frames, dump);
        }
    }
    if (dump) std::fclose(dump);
    std::printf("%s %d %d pre %016llx %d post %016llx %d\n", argv[1], frames, blocks, (unsigned long long)preHash, pre->getNumOutputs(), (unsigned long long)postHash, post->getNumOutputs());
    return 0;
}

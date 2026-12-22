#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <math.h>
#include <string>
#include <vector>

#ifndef FAUSTFLOAT
#define FAUSTFLOAT float
#endif

struct Meta {
    virtual ~Meta() {}
    virtual void declare(const char*, const char*) {}
};

struct UI {
    std::map<std::string, float*> zones;
    virtual ~UI() {}
    void remember(const char* label, float* zone)
    {
        std::string full(label);
        zones[full] = zone;
        size_t slash = full.rfind('/');
        if (slash != std::string::npos) zones[full.substr(slash + 1)] = zone;
    }
    void openTabBox(const char*) {}
    void openHorizontalBox(const char*) {}
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addButton(const char* label, float* zone) { remember(label, zone); }
    void addCheckButton(const char* label, float* zone) { remember(label, zone); }
    void addVerticalSlider(const char* label, float* zone, float, float, float, float) { remember(label, zone); }
    void addHorizontalSlider(const char* label, float* zone, float, float, float, float) { remember(label, zone); }
    void addNumEntry(const char* label, float* zone, float, float, float, float) { remember(label, zone); }
    void addHorizontalBargraph(const char*, float*, float, float) {}
    void addVerticalBargraph(const char*, float*, float, float) {}
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
    bool set(const char* label, float value)
    {
        std::map<std::string, float*>::iterator it = zones.find(label);
        if (it == zones.end()) return false;
        *it->second = value;
        return true;
    }
};

struct dsp {
    virtual ~dsp() {}
    virtual int getNumInputs() = 0;
    virtual int getNumOutputs() = 0;
    virtual void buildUserInterface(UI* ui_interface) = 0;
    virtual void init(int sample_rate) = 0;
    virtual void compute(int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) = 0;
};

namespace before {
#include "before/gen_lfx.cpp"
#include "before/gen_flanger.cpp"
#include "before/gen_phaser.cpp"
#include "before/gen_distortion.cpp"
#include "before/gen_bitcrush.cpp"
#include "before/gen_microrepeat.cpp"
}

namespace after {
#include "after/gen_lfx.cpp"
#include "after/gen_flanger.cpp"
#include "after/gen_phaser.cpp"
#include "after/gen_distortion.cpp"
#include "after/gen_bitcrush.cpp"
#include "after/gen_microrepeat.cpp"
}

namespace {

const int kSampleRate = 48000;
const int kBlock = 64;

typedef dsp* (*MakeDsp)();

template <class T>
dsp* makeOf()
{
    return new T();
}

struct Target {
    const char* name;
    MakeDsp makeBefore;
    MakeDsp makeAfter;
};

const Target kTargets[] = {
    {"lfx", makeOf<before::GuitarLofiFx_before>, makeOf<after::GuitarLofiFx_after>},
    {"flanger", makeOf<before::StageFlanger_before>, makeOf<after::StageFlanger_after>},
    {"phaser", makeOf<before::StagePhaser_before>, makeOf<after::StagePhaser_after>},
    {"distortion", makeOf<before::StageDistortion_before>, makeOf<after::StageDistortion_after>},
    {"bitcrush", makeOf<before::StageBitcrush_before>, makeOf<after::StageBitcrush_after>},
    {"microrepeat", makeOf<before::MicrorepeatControls_before>, makeOf<after::MicrorepeatControls_after>},
};
const int kTargetCount = (int)(sizeof kTargets / sizeof kTargets[0]);

const Target* findTarget(const std::string& name)
{
    for (int i = 0; i < kTargetCount; i++) {
        if (name == kTargets[i].name) return &kTargets[i];
    }
    return 0;
}

const char* const kChainAmountsKeptBelowBitcrush[] = {"FLANGEAMT", "TREMOLOAMT", "PHASERAMT", "DISTAMT", "VINYLAMT", "FLUTTERAMT"};
const int kChainAmountCount = (int)(sizeof kChainAmountsKeptBelowBitcrush / sizeof kChainAmountsKeptBelowBitcrush[0]);

enum SceneKind { kIdle, kAmountsAndRateSwept, kFullAmountRateSwept, kFullAmountLoud };

struct Scene {
    const char* name;
    SceneKind kind;
    float inputGain;
};

const Scene kScenes[] = {
    {"idle", kIdle, 1.0f},
    {"amounts_and_rate_swept", kAmountsAndRateSwept, 1.0f},
    {"full_amount_rate_swept", kFullAmountRateSwept, 1.0f},
    {"full_amount_plus12db", kFullAmountLoud, 4.0f},
};
const int kSceneCount = (int)(sizeof kScenes / sizeof kScenes[0]);

float sceneAmount(SceneKind kind, double progress)
{
    if (kind == kIdle) return 0.0f;
    if (kind == kAmountsAndRateSwept) return (float)progress;
    return 1.0f;
}

float sceneRate(SceneKind kind, double progress)
{
    if (kind == kIdle) return 0.5f;
    if (kind == kAmountsAndRateSwept) return (float)(1.0 - progress);
    if (kind == kFullAmountRateSwept) return (float)progress;
    return 0.7f;
}

void applyScene(UI& ui, SceneKind kind, double progress)
{
    float amount = sceneAmount(kind, progress);
    for (int i = 0; i < kChainAmountCount; i++) ui.set(kChainAmountsKeptBelowBitcrush[i], amount);
    ui.set("BITCRUSHAMT", amount);
    ui.set("BANKSPEED", sceneRate(kind, progress));
}

void applySceneToChainWithBitcrushAtRest(UI& ui, SceneKind kind, double progress)
{
    applyScene(ui, kind, progress);
    ui.set("BITCRUSHAMT", 0.0f);
}

unsigned long readLe32(const unsigned char* p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

unsigned readLe16(const unsigned char* p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

bool readPcm16Mono(const char* path, std::vector<float>& out)
{
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::vector<unsigned char> bytes;
    unsigned char chunk[65536];
    size_t got;
    while ((got = std::fread(chunk, 1, sizeof chunk, f)) > 0) bytes.insert(bytes.end(), chunk, chunk + got);
    std::fclose(f);
    if (bytes.size() < 12 || std::memcmp(&bytes[0], "RIFF", 4) != 0 || std::memcmp(&bytes[8], "WAVE", 4) != 0) return false;
    unsigned channels = 0, bits = 0, format = 0;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        unsigned long size = readLe32(&bytes[pos + 4]);
        const unsigned char* body = &bytes[pos + 8];
        if (std::memcmp(&bytes[pos], "fmt ", 4) == 0) {
            format = readLe16(body);
            channels = readLe16(body + 2);
            bits = readLe16(body + 14);
        } else if (std::memcmp(&bytes[pos], "data", 4) == 0) {
            if (format != 1 || bits != 16 || channels < 1) return false;
            size_t frames = size / (2 * channels);
            out.assign(frames, 0.0f);
            for (size_t i = 0; i < frames; i++) {
                float sum = 0.0f;
                for (unsigned c = 0; c < channels; c++) {
                    short v = (short)readLe16(body + 2 * (i * channels + c));
                    sum += (float)v / 32768.0f;
                }
                out[i] = sum / (float)channels;
            }
            return true;
        }
        pos += 8 + size + (size & 1UL);
    }
    return false;
}

bool sameBits(float a, float b)
{
    return std::memcmp(&a, &b, sizeof a) == 0;
}

bool finite(float v)
{
    return v == v && v < 1.0e30f && v > -1.0e30f;
}

struct DiffStats {
    double maxAbs;
    double sumSqDiff;
    double sumSqRef;
    long long samples;
    long long differing;
    long long nonFiniteBefore;
    long long nonFiniteAfter;
    DiffStats() : maxAbs(0), sumSqDiff(0), sumSqRef(0), samples(0), differing(0), nonFiniteBefore(0), nonFiniteAfter(0) {}
};

double dbfs(double v)
{
    return v > 0.0 ? 20.0 * std::log10(v) : -999.0;
}

typedef void (*SceneApplier)(UI&, SceneKind, double);

void renderPair(const Target& target, SceneApplier applier, const Scene& scene, const std::vector<float>& input, DiffStats& stats)
{
    dsp* b = target.makeBefore();
    dsp* a = target.makeAfter();
    b->init(kSampleRate);
    a->init(kSampleRate);
    UI ub, ua;
    b->buildUserInterface(&ub);
    a->buildUserInterface(&ua);
    float inB[kBlock], inA[kBlock], outB[kBlock], outA[kBlock];
    size_t total = input.size();
    for (size_t base = 0; base < total; base += kBlock) {
        double progress = (double)base / (double)total;
        applier(ub, scene.kind, progress);
        applier(ua, scene.kind, progress);
        for (int i = 0; i < kBlock; i++) {
            size_t at = base + (size_t)i;
            float v = at < total ? input[at] * scene.inputGain : 0.0f;
            inB[i] = v;
            inA[i] = v;
        }
        float* ip = inB;
        float* op = outB;
        b->compute(kBlock, &ip, &op);
        ip = inA;
        op = outA;
        a->compute(kBlock, &ip, &op);
        for (int i = 0; i < kBlock && base + (size_t)i < total; i++) {
            if (!finite(outB[i])) stats.nonFiniteBefore++;
            if (!finite(outA[i])) stats.nonFiniteAfter++;
            if (!sameBits(outB[i], outA[i])) stats.differing++;
            double d = (double)outA[i] - (double)outB[i];
            if (d < 0) d = -d;
            if (d > stats.maxAbs) stats.maxAbs = d;
            stats.sumSqDiff += d * d;
            stats.sumSqRef += (double)outB[i] * (double)outB[i];
            stats.samples++;
        }
    }
    delete b;
    delete a;
}

int errorsMode(double rmsCeilingDb, double peakCeilingDb, int fileCount, char** files)
{
    std::vector<std::vector<float> > corpus((size_t)fileCount);
    for (int f = 0; f < fileCount; f++) {
        if (!readPcm16Mono(files[f], corpus[(size_t)f])) {
            std::printf("cannot read %s as 16-bit PCM\n", files[f]);
            return 2;
        }
    }
    int failures = 0;
    std::printf("target\tscene\tfiles\tsamples\tdiffering\tpeak_diff_dbfs\trms_diff_dbfs\tref_rms_dbfs\tnonfinite_before\tnonfinite_after\tverdict\n");
    for (int t = 0; t < kTargetCount; t++) {
        const Target& target = kTargets[t];
        if (std::string(target.name) == "microrepeat") continue;
        bool chain = std::string(target.name) == "lfx";
        SceneApplier applier = chain ? applySceneToChainWithBitcrushAtRest : applyScene;
        for (int s = 0; s < kSceneCount; s++) {
            DiffStats stats;
            for (int f = 0; f < fileCount; f++) renderPair(target, applier, kScenes[s], corpus[(size_t)f], stats);
            double rms = stats.samples ? std::sqrt(stats.sumSqDiff / (double)stats.samples) : 0.0;
            double refRms = stats.samples ? std::sqrt(stats.sumSqRef / (double)stats.samples) : 0.0;
            bool pass = stats.nonFiniteAfter == 0 && dbfs(rms) <= rmsCeilingDb && dbfs(stats.maxAbs) <= peakCeilingDb;
            if (!pass) failures++;
            std::printf("%s\t%s\t%d\t%lld\t%lld\t%.1f\t%.1f\t%.1f\t%lld\t%lld\t%s\n", target.name, kScenes[s].name, fileCount,
                        stats.samples, stats.differing, dbfs(stats.maxAbs), dbfs(rms), dbfs(refRms), stats.nonFiniteBefore,
                        stats.nonFiniteAfter, stats.differing == 0 ? "identical" : (pass ? "within" : "OVER"));
        }
    }
    std::printf("errors ceiling rms %.1f dBFS peak %.1f dBFS: %s\n", rmsCeilingDb, peakCeilingDb, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

struct GlitchSetting {
    float div;
    float mlb;
    float beats;
};

uint32_t stepLcg(uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return state;
}

int microrepeatSequencesMode(int fileCount, char** files)
{
    const float divs[] = {0, 1, 2, 3, 4, 8, 16, 0, 4};
    const float mlbs[] = {0, 3, 16, 64, 375, 1500, 4096, 1500, 750};
    const float beats[] = {1, 3, 4, 16, 128, 4, 16};
    const int spansInBlocks[] = {1, 7, 37, 375, 1100, 1600, 2};
    long long samples = 0, differing = 0, nonFiniteBefore = 0, nonFiniteAfter = 0, engagedBlocks = 0, blocks = 0;
    const int blockSizes[] = {64, 128};
    for (int bs = 0; bs < 2; bs++) {
        int block = blockSizes[bs];
        for (int f = 0; f < fileCount; f++) {
            std::vector<float> input;
            if (!readPcm16Mono(files[f], input)) {
                std::printf("cannot read %s as 16-bit PCM\n", files[f]);
                return 2;
            }
            dsp* b = new before::MicrorepeatControls_before();
            dsp* a = new after::MicrorepeatControls_after();
            b->init(kSampleRate);
            a->init(kSampleRate);
            UI ub, ua;
            b->buildUserInterface(&ub);
            a->buildUserInterface(&ua);
            uint32_t rng = 0x9e3779b9u ^ (uint32_t)(f * 7919 + bs);
            int blocksLeftInSpan = 0;
            GlitchSetting setting = {0, 0, 16};
            std::vector<float> inB((size_t)block), inA((size_t)block), outB((size_t)block), outA((size_t)block);
            for (size_t base = 0; base < input.size(); base += (size_t)block) {
                if (blocksLeftInSpan <= 0) {
                    setting.div = divs[stepLcg(rng) % (sizeof divs / sizeof divs[0])];
                    setting.mlb = mlbs[stepLcg(rng) % (sizeof mlbs / sizeof mlbs[0])];
                    setting.beats = beats[stepLcg(rng) % (sizeof beats / sizeof beats[0])];
                    blocksLeftInSpan = spansInBlocks[stepLcg(rng) % (sizeof spansInBlocks / sizeof spansInBlocks[0])];
                }
                blocksLeftInSpan--;
                ub.set("DIV", setting.div);
                ua.set("DIV", setting.div);
                ub.set("MLB", setting.mlb);
                ua.set("MLB", setting.mlb);
                ub.set("RECORDEDBEATS", setting.beats);
                ua.set("RECORDEDBEATS", setting.beats);
                if (setting.div != 0 && setting.mlb >= std::max(1.0f, setting.beats)) engagedBlocks++;
                blocks++;
                for (int i = 0; i < block; i++) {
                    size_t at = base + (size_t)i;
                    inB[(size_t)i] = at < input.size() ? input[at] : 0.0f;
                    inA[(size_t)i] = inB[(size_t)i];
                }
                float* ip = &inB[0];
                float* op = &outB[0];
                b->compute(block, &ip, &op);
                ip = &inA[0];
                op = &outA[0];
                a->compute(block, &ip, &op);
                for (int i = 0; i < block; i++) {
                    samples++;
                    if (!sameBits(outB[(size_t)i], outA[(size_t)i])) differing++;
                    if (!finite(outB[(size_t)i])) nonFiniteBefore++;
                    if (!finite(outA[(size_t)i])) nonFiniteAfter++;
                }
            }
            delete b;
            delete a;
        }
    }
    bool pass = differing == 0 && nonFiniteAfter == 0 && engagedBlocks > 0;
    std::printf("microrepeat sequences: files %d, block sizes 64 and 128, samples %lld, blocks %lld, engaged blocks %lld, differing samples %lld, nonfinite before %lld after %lld: %s\n",
                fileCount, samples, blocks, engagedBlocks, differing, nonFiniteBefore, nonFiniteAfter, pass ? "IDENTICAL" : "FAIL");
    return pass ? 0 : 1;
}

int sliceLenOf(float div, float mlb, float beats)
{
    double beatsSafe = std::max(1.0, (double)beats);
    int beatBlocks = std::max(1, (int)std::floor(mlb / beatsSafe + 0.5));
    int sliceBlocks = std::max(1, (int)std::floor((double)beatBlocks / std::max(1.0, (double)div) + 0.5));
    return std::min(96000, sliceBlocks * kBlock);
}

int microrepeatLongMode(const std::string& side, const std::string& scene)
{
    bool engaged = scene == "engaged";
    dsp* m = side == "before" ? (dsp*)new before::MicrorepeatControls_before() : (dsp*)new after::MicrorepeatControls_after();
    m->init(kSampleRate);
    UI ui;
    m->buildUserInterface(&ui);
    const float div = engaged ? 4.0f : 0.0f, mlb = 1500.0f, beats = 4.0f;
    ui.set("DIV", div);
    ui.set("MLB", mlb);
    ui.set("RECORDEDBEATS", beats);
    const int sliceLen = sliceLenOf(4.0f, mlb, beats);
    const unsigned long long oldWrapAt = 1ULL << 31;
    const unsigned long long total = oldWrapAt + 16ULL * 96000ULL;
    std::vector<float> captured((size_t)sliceLen);
    float in[kBlock], out[kBlock];
    uint32_t noise = 1;
    int slotInSlice = 0;
    long long mismatchBefore = 0, mismatchAfter = 0, nonFiniteBefore = 0, nonFiniteAfter = 0;
    for (unsigned long long base = 0; base < total; base += kBlock) {
        if (base == oldWrapAt - kBlock) {
            std::printf("microrepeat long %s %s: reached sample %llu, the last block before the old int wrap, mismatches %lld, nonfinite %lld\n",
                        side.c_str(), scene.c_str(), base, mismatchBefore, nonFiniteBefore);
            std::fflush(stdout);
        }
        for (int i = 0; i < kBlock; i++) in[i] = 0.3f * (float)(int32_t)stepLcg(noise) / 2147483648.0f;
        float* ip = in;
        float* op = out;
        m->compute(kBlock, &ip, &op);
        for (int i = 0; i < kBlock; i++) {
            unsigned long long t = base + (unsigned long long)i;
            if (t < (unsigned long long)sliceLen) captured[(size_t)t] = in[i];
            float expected = in[i];
            bool checked = true;
            if (engaged) {
                checked = t >= (unsigned long long)sliceLen;
                expected = captured[(size_t)slotInSlice];
            }
            if (++slotInSlice == sliceLen) slotInSlice = 0;
            bool afterWrap = t >= oldWrapAt;
            if (!finite(out[i])) (afterWrap ? nonFiniteAfter : nonFiniteBefore)++;
            if (checked && !(out[i] == expected)) (afterWrap ? mismatchAfter : mismatchBefore)++;
        }
    }
    bool pass = mismatchBefore == 0 && mismatchAfter == 0 && nonFiniteBefore == 0 && nonFiniteAfter == 0;
    std::printf("microrepeat long %s %s: %llu samples (old int wrap at %llu), slice %d, expected-output mismatches before wrap %lld after wrap %lld, nonfinite before wrap %lld after wrap %lld: %s\n",
                side.c_str(), scene.c_str(), total, oldWrapAt, sliceLen, mismatchBefore, mismatchAfter, nonFiniteBefore, nonFiniteAfter,
                pass ? "FINITE_AND_AS_EXPECTED" : "BROKEN");
    delete m;
    return pass ? 0 : 1;
}

void applyBenchScene(UI& ui, const std::string& scene)
{
    float amount = scene == "allon" ? 1.0f : 0.0f;
    for (int i = 0; i < kChainAmountCount; i++) ui.set(kChainAmountsKeptBelowBitcrush[i], amount);
    ui.set("BITCRUSHAMT", amount);
    ui.set("GATEAMT", amount);
    ui.set("BANKSPEED", 0.5f);
    if (scene == "engaged") {
        ui.set("DIV", 4.0f);
        ui.set("MLB", 1500.0f);
        ui.set("RECORDEDBEATS", 4.0f);
    }
}

}

extern "C" __attribute__((noinline)) void lofi_measured_blocks(dsp* d, int blocks, float* input, float* output)
{
    for (int b = 0; b < blocks; b++) {
        float* ip = input + (size_t)b * kBlock;
        float* op = output;
        d->compute(kBlock, &ip, &op);
    }
}

namespace {

dsp* prepareBench(const std::string& targetName, const std::string& side, const std::string& scene, int blocks, std::vector<float>& input)
{
    const Target* target = findTarget(targetName);
    if (!target) return 0;
    dsp* d = side == "before" ? target->makeBefore() : target->makeAfter();
    d->init(kSampleRate);
    UI ui;
    d->buildUserInterface(&ui);
    applyBenchScene(ui, scene);
    input.assign((size_t)blocks * kBlock, 0.0f);
    uint32_t noise = 1;
    if (scene != "idle") {
        for (size_t i = 0; i < input.size(); i++) input[i] = 0.3f * (float)(int32_t)stepLcg(noise) / 2147483648.0f;
    }
    return d;
}

int benchMode(const std::string& targetName, const std::string& side, const std::string& scene, int blocks)
{
    std::vector<float> input;
    dsp* d = prepareBench(targetName, side, scene, blocks, input);
    if (!d) return 2;
    std::vector<float> output(kBlock);
    lofi_measured_blocks(d, blocks, &input[0], &output[0]);
    delete d;
    return 0;
}

double nowNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

int timeMode(const std::string& targetName, const std::string& scene, int blocks, int reps)
{
    std::vector<float> inputB, inputA;
    dsp* b = prepareBench(targetName, "before", scene, blocks, inputB);
    dsp* a = prepareBench(targetName, "after", scene, blocks, inputA);
    if (!b || !a) return 2;
    std::vector<float> output(kBlock);
    double bestB = 1e300, bestA = 1e300;
    for (int r = 0; r < reps; r++) {
        double t0 = nowNs();
        lofi_measured_blocks(b, blocks, &inputB[0], &output[0]);
        double t1 = nowNs();
        lofi_measured_blocks(a, blocks, &inputA[0], &output[0]);
        double t2 = nowNs();
        bestB = std::min(bestB, (t1 - t0) / blocks);
        bestA = std::min(bestA, (t2 - t1) / blocks);
    }
    std::printf("time\t%s\t%s\tbefore_ns_per_block\t%.1f\tafter_ns_per_block\t%.1f\tratio\t%.3f\n", targetName.c_str(), scene.c_str(), bestB, bestA,
                bestA / bestB);
    delete b;
    delete a;
    return 0;
}

}

int main(int argc, char** argv)
{
    std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "errors" && argc > 4) return errorsMode(std::atof(argv[2]), std::atof(argv[3]), argc - 4, argv + 4);
    if (mode == "microrepeat-sequences" && argc > 2) return microrepeatSequencesMode(argc - 2, argv + 2);
    if (mode == "microrepeat-long" && argc > 3) return microrepeatLongMode(argv[2], argv[3]);
    if (mode == "bench" && argc > 5) return benchMode(argv[2], argv[3], argv[4], std::atoi(argv[5]));
    if (mode == "time" && argc > 5) return timeMode(argv[2], argv[3], std::atoi(argv[4]), std::atoi(argv[5]));
    std::printf("usage: harness errors <rms ceiling dB> <peak ceiling dB> <wav...> | microrepeat-sequences <wav...> | microrepeat-long <before|after> <engaged|idle> | bench <target> <before|after> <idle|noise|allon|engaged> <blocks> | time <target> <scene> <blocks> <reps>\n");
    return 2;
}

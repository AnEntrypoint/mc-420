#include "remembered_math.h"
#include "pre_stage.h"
#include "pitch_lock_guard.h"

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
#include <math.h>

#if __has_include(<valgrind/callgrind.h>)
#include <valgrind/callgrind.h>
#define PARITY_TOGGLE_COLLECT() CALLGRIND_TOGGLE_COLLECT
#else
#define PARITY_TOGGLE_COLLECT() ((void)0)
#endif

#define FAUSTFLOAT float
struct Meta { void declare(const char*, const char*) {} };
struct UI {
    std::map<std::string, float*> zones;
    void openTabBox(const char*) {}
    void openHorizontalBox(const char*) {}
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addButton(const char* l, float* z) { zones[l] = z; }
    void addCheckButton(const char* l, float* z) { zones[l] = z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { zones[l] = z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { zones[l] = z; }
    void addNumEntry(const char* l, float* z, float, float, float, float) { zones[l] = z; }
    void addHorizontalBargraph(const char* l, float* z, float, float) { zones[l] = z; }
    void addVerticalBargraph(const char* l, float* z, float, float) { zones[l] = z; }
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
    float* zone(const char* name) {
        auto it = zones.find(name);
        if (it == zones.end()) { std::fprintf(stderr, "no zone %s\n", name); std::exit(2); }
        return it->second;
    }
};
struct dsp { virtual ~dsp() {} };

#include "pitch_ffi.h"
namespace pre {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_pre.cpp"
}

namespace {

constexpr int kBlock = 64;
constexpr int kVoices = 6;
constexpr double kRate = 48000.0;
constexpr int kAlignSamples = 16;
constexpr int kFirstWindowSamples = 9600;

std::vector<float> readWav(const char* path) {
    std::vector<float> out;
    FILE* f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", path); std::exit(2); }
    std::vector<unsigned char> bytes;
    unsigned char buf[65536];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    std::fclose(f);
    size_t at = 12;
    int channels = 1, bits = 16;
    while (at + 8 <= bytes.size()) {
        uint32_t size;
        std::memcpy(&size, &bytes[at + 4], 4);
        if (std::memcmp(&bytes[at], "fmt ", 4) == 0) {
            uint16_t ch, bps;
            std::memcpy(&ch, &bytes[at + 10], 2);
            std::memcpy(&bps, &bytes[at + 22], 2);
            channels = ch;
            bits = bps;
        } else if (std::memcmp(&bytes[at], "data", 4) == 0) {
            const size_t frameBytes = (size_t)channels * (size_t)bits / 8;
            const size_t frames = std::min<size_t>(size, bytes.size() - at - 8) / frameBytes;
            for (size_t i = 0; i < frames; i++) {
                int16_t w;
                std::memcpy(&w, &bytes[at + 8 + i * frameBytes], 2);
                out.push_back((float)w / 32768.0f);
            }
            break;
        }
        at += 8 + size + (size & 1);
    }
    return out;
}

struct Controls {
    float free = 0.0f;
    float notes[kVoices] = {60.0f, 64.0f, 67.0f, 72.0f, 55.0f, 52.0f};
    float gates[kVoices] = {};
    float semis = 0.0f;
    float engaged = 0.0f;
    float formant = 0.0f;
    float div = 0.0f;
    float mlb = 0.0f;
    float beats = 16.0f;
    float hp = 0.0f;
    float lp = 1.0f;
    float res = 0.0f;
    float slope = 0.0f;
    float multimode = 0.0f;
};

struct Random {
    uint32_t state;
    explicit Random(uint32_t seed) : state(seed) {}
    uint32_t next() { state = state * 1664525u + 1013904223u; return state >> 8; }
    double unit() { return (double)next() / 16777216.0; }
    int blocksBetween(double fromSeconds, double toSeconds) {
        return (int)((fromSeconds + unit() * (toSeconds - fromSeconds)) * kRate / kBlock) + 1;
    }
};

bool has(const std::string& scenario, const char* part) {
    return scenario == part || scenario == "controls";
}

void scheduleVoices(std::vector<Controls>& t, uint32_t seed) {
    const int blocks = (int)t.size();
    for (int v = 0; v < kVoices; v++) {
        Random r(seed + 97u * (uint32_t)v);
        int b = r.blocksBetween(0.2, 1.5);
        while (b < blocks) {
            const int len = r.blocksBetween(0.15, 2.2);
            const float note = (float)(48 + (int)(r.unit() * 29.0));
            for (int k = b; k < b + len && k < blocks; k++) {
                t[(size_t)k].gates[v] = 1.0f;
                t[(size_t)k].notes[v] = note;
            }
            for (int k = b + len; k < blocks; k++) t[(size_t)k].notes[v] = note;
            b += len + r.blocksBetween(0.1, 1.8);
        }
    }
}

void scheduleSegments(std::vector<Controls>& t, uint32_t seed, double onFrom, double onTo, double offFrom, double offTo,
                      void (*apply)(Controls&, Random&, bool)) {
    const int blocks = (int)t.size();
    Random r(seed);
    int b = r.blocksBetween(offFrom, offTo);
    while (b < blocks) {
        const int len = r.blocksBetween(onFrom, onTo);
        Random value(r.next());
        for (int k = b; k < b + len && k < blocks; k++) {
            Random same = value;
            apply(t[(size_t)k], same, true);
        }
        b += len + r.blocksBetween(offFrom, offTo);
    }
}

std::vector<Controls> parityTimeline(const std::string& scenario, int blocks) {
    std::vector<Controls> t((size_t)blocks);
    if (has(scenario, "voices") || has(scenario, "fold")) scheduleVoices(t, 11u);
    if (has(scenario, "mono")) {
        scheduleSegments(t, 23u, 0.5, 3.0, 0.3, 2.0, [](Controls& c, Random&, bool) { c.engaged = 1.0f; });
        const int steps = blocks / 300 + 1;
        Random r(29u);
        for (int s = 0; s < steps; s++) {
            static const float kSteps[7] = {-12.0f, -7.0f, -5.0f, 0.0f, 3.0f, 7.0f, 12.0f};
            const float semis = kSteps[r.next() % 7u];
            for (int k = s * 300; k < (s + 1) * 300 && k < blocks; k++) t[(size_t)k].semis = semis;
        }
    }
    if (has(scenario, "micro")) {
        scheduleSegments(t, 31u, 0.3, 2.0, 0.2, 1.0, [](Controls& c, Random& r, bool) {
            static const float kDivs[6] = {1.0f, 2.0f, 3.0f, 4.0f, 8.0f, 16.0f};
            static const float kLoops[5] = {64.0f, 128.0f, 256.0f, 512.0f, 1024.0f};
            c.div = kDivs[r.next() % 6u];
            c.mlb = kLoops[r.next() % 5u];
            c.beats = 16.0f;
        });
    }
    if (has(scenario, "filters")) {
        for (int k = 0; k < blocks; k++) {
            const double u = (double)k / (double)blocks;
            Controls& c = t[(size_t)k];
            const double hp = 0.25 + 0.3 * std::sin(6.283185307179586 * 3.0 * u);
            c.hp = hp > 0.0 ? (float)hp : 0.0f;
            c.lp = (float)(1.0 - 0.75 * (0.5 - 0.5 * std::cos(6.283185307179586 * 2.0 * u)));
            static const float kRes[3] = {0.0f, 0.3f, 0.8f};
            c.res = kRes[(int)(u * 6.0) % 3];
            c.slope = ((int)(u * 5.0) % 2) ? 1.0f : 0.0f;
        }
    }
    if (has(scenario, "fold")) {
        scheduleSegments(t, 37u, 0.5, 3.0, 1.0, 6.0, [](Controls& c, Random&, bool) { c.free = 1.0f; });
    }
    if (scenario == "controls") {
        for (int k = 0; k < blocks; k++) {
            const double u = (double)k / (double)blocks;
            t[(size_t)k].formant = u > 0.33 && u < 0.66 ? 0.6f : 0.0f;
            t[(size_t)k].multimode = u > 0.75 && u < 0.9 ? 1.0f : 0.0f;
        }
    }
    return t;
}

std::vector<Controls> costTimeline(const std::string& scenario, int blocks) {
    static const float kVoiceNotes[kVoices] = {55.0f, 59.0f, 62.0f, 67.0f, 71.0f, 74.0f};
    static const float kSemitoneSteps[4] = {-12.0f, -5.0f, 0.0f, 7.0f};
    std::vector<Controls> t((size_t)blocks);
    const bool voices = scenario == "voices" || scenario == "controls";
    const bool moving = scenario == "controls";
    for (int b = 0; b < blocks; b++) {
        const double u = (double)b / (double)blocks;
        Controls& c = t[(size_t)b];
        c.free = voices && u >= 0.5 ? 1.0f : 0.0f;
        for (int v = 0; v < kVoices; v++) {
            const double start = 0.1 + 0.025 * v;
            const double stop = v % 2 ? 0.6 : 0.9;
            c.notes[v] = kVoiceNotes[v];
            c.gates[v] = voices && u >= start && u < stop ? 1.0f : 0.0f;
        }
        if (moving) {
            c.hp = (float)(0.25 + 0.2 * std::sin(6.283185307179586 * 3.0 * u));
            c.lp = (float)(1.0 - 0.6 * u);
            c.res = u < 0.5 ? 0.3f : 0.8f;
            c.slope = u < 0.4 ? 0.0f : 1.0f;
            c.semis = kSemitoneSteps[(int)(u * 8.0) % 4];
            c.engaged = u > 0.1 ? 1.0f : 0.0f;
            c.formant = 0.5f;
            c.div = u > 0.3 && u < 0.8 ? 4.0f : 0.0f;
            c.mlb = 64.0f;
        }
    }
    return t;
}

struct Inputs {
    std::vector<float> dry;
    std::vector<float> loop;
};

Inputs makeInputs(const std::string& scenario, const std::vector<float>& corpus, size_t frames) {
    Inputs in;
    in.dry.assign(frames, 0.0f);
    in.loop.assign(frames, 0.0f);
    if (scenario == "idle") return in;
    if (scenario == "noise") {
        Random r(5u);
        for (size_t i = 0; i < frames; i++) in.dry[i] = (float)(0.2 * (2.0 * r.unit() - 1.0));
    } else {
        for (size_t i = 0; i < frames; i++) in.dry[i] = corpus[i % corpus.size()];
    }
    const size_t loopDelay = (size_t)(1.5 * kRate);
    for (size_t i = loopDelay; i < frames; i++) in.loop[i] = 0.6f * in.dry[i - loopDelay];
    return in;
}

struct Channels {
    std::vector<std::vector<float>> data;
    std::vector<float*> ptrs;
    explicit Channels(int count) : data((size_t)count, std::vector<float>((size_t)kBlock, 0.0f)) {
        for (auto& v : data) ptrs.push_back(v.data());
    }
};

void fillInputs(Channels& ins, const Inputs& src, size_t at, const Controls& c) {
    for (int i = 0; i < kBlock; i++) {
        ins.data[0][(size_t)i] = src.dry[at + (size_t)i];
        ins.data[1][(size_t)i] = src.loop[at + (size_t)i];
        ins.data[2][(size_t)i] = c.free;
    }
    for (int v = 0; v < kVoices; v++) {
        std::fill(ins.data[(size_t)(3 + 2 * v)].begin(), ins.data[(size_t)(3 + 2 * v)].end(), c.notes[v]);
        std::fill(ins.data[(size_t)(4 + 2 * v)].begin(), ins.data[(size_t)(4 + 2 * v)].end(), c.gates[v]);
    }
}

struct Zones {
    float* semis; float* engaged; float* formant; float* div; float* mlb; float* beats;
    float* hp; float* lp; float* res; float* slope; float* multimode;
    explicit Zones(UI& ui)
        : semis(ui.zone("SEMIS")), engaged(ui.zone("ENGAGED")), formant(ui.zone("FORMANT")), div(ui.zone("DIV")),
          mlb(ui.zone("MLB")), beats(ui.zone("RECORDEDBEATS")), hp(ui.zone("HPCUT")), lp(ui.zone("LPCUT")),
          res(ui.zone("LPRES")), slope(ui.zone("LPSLOPE")), multimode(ui.zone("fx/keys/multimode")) {}
    void set(const Controls& c) const {
        *semis = c.semis; *engaged = c.engaged; *formant = c.formant; *div = c.div; *mlb = c.mlb; *beats = c.beats;
        *hp = c.hp; *lp = c.lp; *res = c.res; *slope = c.slope; *multimode = c.multimode;
    }
};

struct FaustPath {
    std::unique_ptr<pre::AloopPreDsp> dsp;
    UI ui;
    std::unique_ptr<Zones> zones;
    float* ext;
    std::unique_ptr<SnacPeriodTracker> leader;
    aloop::PitchLockGuard guard;
    aloop::OctaveRestore restore;
    float extNow = 0.0f;
    FaustPath() : dsp(new pre::AloopPreDsp()), leader(new SnacPeriodTracker()) {
        dsp->init((int)kRate);
        dsp->buildUserInterface(&ui);
        zones.reset(new Zones(ui));
        ext = ui.zone("fx/extfreqdet");
        leader->setSampleRate((float)kRate);
        guard.setUpdateInterval((float)kBlock / (float)kRate);
    }
    void run(const Controls& c, Channels& ins, Channels& outs) {
        zones->set(c);
        pre::dubfx_poly_lead_shared_tracker(*leader, ins.ptrs[0], kBlock, ins.data[2][0] != 0.0f);
        const float heard = leader->frequencyHz((float)kRate);
        const float anchor = restore.apply(guard.update(heard), heard, leader->octavesLow());
        extNow = anchor > 1500.0f ? 1500.0f : anchor;
        *ext = extNow;
        dsp->compute(kBlock, ins.ptrs.data(), outs.ptrs.data());
    }
};

struct PrePath {
    std::unique_ptr<aloop::PreStage> stage;
    UI ui;
    std::unique_ptr<Zones> zones;
    explicit PrePath(bool continuous) : stage(new aloop::PreStage()) {
        stage->init((int)kRate, kBlock);
        stage->buildUserInterface(&ui);
        stage->setContinuousAnalysis(continuous);
        zones.reset(new Zones(ui));
    }
    void run(const Controls& c, Channels& ins, Channels& outs) {
        zones->set(c);
        stage->compute(kBlock, ins.ptrs.data(), outs.ptrs.data());
    }
};

struct Difference {
    double peak = 0.0;
    double sumSq = 0.0;
    uint64_t samples = 0;
    void add(double d) {
        const double a = std::fabs(d);
        if (a > peak) peak = a;
        sumSq += d * d;
        samples++;
    }
    void merge(const Difference& o) {
        if (o.peak > peak) peak = o.peak;
        sumSq += o.sumSq;
        samples += o.samples;
    }
    static double dbfs(double x) { return x > 0.0 ? 20.0 * std::log10(x) : -999.0; }
    double peakDbfs() const { return dbfs(peak); }
    double rmsDbfs() const { return samples ? dbfs(std::sqrt(sumSq / (double)samples)) : -999.0; }
};

struct AlignedComparison {
    Difference plain[2];
    Difference aligned[2];
    std::vector<float> tail[2];
    AlignedComparison() {
        for (int c = 0; c < 2; c++) tail[c].assign((size_t)kAlignSamples, 0.0f);
    }
    void add(const Channels& reference, const Channels& candidate) {
        for (int c = 0; c < 2; c++) {
            const float* ref = reference.ptrs[(size_t)c];
            const float* cand = candidate.ptrs[(size_t)c];
            Difference now, shifted;
            for (int i = 0; i < kBlock; i++) {
                now.add((double)ref[i] - (double)cand[i]);
                const float earlier = i >= kAlignSamples ? cand[i - kAlignSamples] : tail[c][(size_t)i];
                shifted.add((double)ref[i] - (double)earlier);
            }
            for (int i = 0; i < kAlignSamples; i++) tail[c][(size_t)i] = cand[kBlock - kAlignSamples + i];
            plain[c].merge(now);
            aligned[c].merge(shifted.sumSq < now.sumSq ? shifted : now);
        }
    }
};

struct LevelComparison {
    static constexpr int kFrameSamples = 1024;
    static constexpr double kAudibleRms = 1.0e-3;
    static constexpr double kSilentRms = 1.0e-5;
    static constexpr double kRmsLimitDb = 0.25;
    static constexpr double kSteadyMedianLimitDb = 0.75;
    double frameRef = 0.0, frameCand = 0.0;
    int frameFill = 0;
    double totalRef = 0.0, totalCand = 0.0;
    uint64_t samples = 0;
    int samplesSinceChange = 0;
    bool frameSteady = true;
    int onePathSteady = 0, onePathAfterChange = 0;
    std::vector<double> frameDb, steadyDb;
    void controlsChanged() { samplesSinceChange = 0; }
    void add(const float* ref, const float* cand, int n) {
        for (int i = 0; i < n; i++) {
            if (samplesSinceChange < kFirstWindowSamples) {
                frameSteady = false;
                samplesSinceChange++;
            }
            const double r = ref[i], c = cand[i];
            frameRef += r * r;
            frameCand += c * c;
            totalRef += r * r;
            totalCand += c * c;
            samples++;
            if (++frameFill < kFrameSamples) continue;
            const double rr = std::sqrt(frameRef / kFrameSamples), cr = std::sqrt(frameCand / kFrameSamples);
            if (rr > kAudibleRms || cr > kAudibleRms) {
                const double db = 20.0 * std::log10((cr + 1.0e-9) / (rr + 1.0e-9));
                frameDb.push_back(db);
                if (frameSteady) steadyDb.push_back(db);
                if (std::min(rr, cr) < kSilentRms) (frameSteady ? onePathSteady : onePathAfterChange)++;
            }
            frameRef = frameCand = 0.0;
            frameFill = 0;
            frameSteady = true;
        }
    }
    static double quantileAbsOf(const std::vector<double>& db, double q) {
        if (db.empty()) return 0.0;
        std::vector<double> a;
        for (double d : db) a.push_back(std::fabs(d));
        std::sort(a.begin(), a.end());
        return a[(size_t)(q * (double)(a.size() - 1))];
    }
    double quantileAbs(double q) const { return quantileAbsOf(frameDb, q); }
    double rmsDifferenceDb() const { return totalRef > 0.0 && totalCand > 0.0 ? 10.0 * std::log10(totalCand / totalRef) : 0.0; }
    bool levelHolds() const {
        return std::fabs(rmsDifferenceDb()) <= kRmsLimitDb && quantileAbsOf(steadyDb, 0.5) <= kSteadyMedianLimitDb && onePathSteady == 0;
    }
    double meanDb() const {
        double s = 0.0;
        for (double d : frameDb) s += d;
        return frameDb.empty() ? 0.0 : s / (double)frameDb.size();
    }
};

void printLevels(const std::string& scenario, const LevelComparison* levels) {
    static const char* kChannel[2] = {"preFilterOut", "loopHarmonyWet"};
    for (int c = 0; c < 2; c++) {
        const LevelComparison& l = levels[c];
        const double n = l.samples ? (double)l.samples : 1.0;
        std::printf("%s\tlevel\t%s\tfaust rms %.1f dBFS\tprestage rms %.1f dBFS\t1024-sample frame level prestage-faust mean %+.2f dB\t|median| %.2f dB\t|p99| %.2f dB\t|max| %.2f dB\tframes %zu\n",
                    scenario.c_str(), kChannel[c], Difference::dbfs(std::sqrt(l.totalRef / n)), Difference::dbfs(std::sqrt(l.totalCand / n)),
                    l.meanDb(), l.quantileAbs(0.5), l.quantileAbs(0.99), l.quantileAbs(1.0), l.frameDb.size());
        std::printf("%s\tsteady-level\t%s\tframes from 200 ms after the last key, engage or pitch change %zu\t|median| %.2f dB\t|p99| %.2f dB\t|max| %.2f dB\tframes sounding in one path only: steady %d, within 200 ms of a change %d\n",
                    scenario.c_str(), kChannel[c], l.steadyDb.size(), LevelComparison::quantileAbsOf(l.steadyDb, 0.5),
                    LevelComparison::quantileAbsOf(l.steadyDb, 0.99), LevelComparison::quantileAbsOf(l.steadyDb, 1.0), l.onePathSteady, l.onePathAfterChange);
    }
    std::printf("%s\tsteady-verdict\t%s\tRMS prestage-faust %+.2f and %+.2f dB\n", scenario.c_str(), levels[0].levelHolds() && levels[1].levelHolds() ? "PASS" : "FAIL",
                levels[0].rmsDifferenceDb(), levels[1].rmsDifferenceDb());
}

bool discreteControlsDiffer(const Controls& a, const Controls& b) {
    for (int v = 0; v < kVoices; v++)
        if (a.gates[v] != b.gates[v] || a.notes[v] != b.notes[v]) return true;
    return a.free != b.free || a.semis != b.semis || a.engaged != b.engaged || a.formant != b.formant || a.div != b.div || a.mlb != b.mlb ||
           a.beats != b.beats || a.multimode != b.multimode;
}

void printComparison(const std::string& scenario, const char* what, const AlignedComparison& cmp) {
    static const char* kChannel[2] = {"preFilterOut", "loopHarmonyWet"};
    for (int c = 0; c < 2; c++) {
        std::printf("%s\t%s\t%s\tpeak %.1f dBFS\trms %.1f dBFS\taligned peak %.1f dBFS\taligned rms %.1f dBFS\n",
                    scenario.c_str(), what, kChannel[c], cmp.plain[c].peakDbfs(), cmp.plain[c].rmsDbfs(),
                    cmp.aligned[c].peakDbfs(), cmp.aligned[c].rmsDbfs());
    }
}

bool anyGate(const Controls& c) {
    for (int v = 0; v < kVoices; v++) if (c.gates[v] > 0.5f) return true;
    return false;
}

bool gateRises(const Controls& now, const Controls* before) {
    for (int v = 0; v < kVoices; v++)
        if (now.gates[v] > 0.5f && (!before || before->gates[v] <= 0.5f)) return true;
    return false;
}

int compare(const std::string& scenario, const std::vector<float>& corpus) {
    const int blocks = (int)(corpus.size() / (size_t)kBlock);
    const std::vector<Controls> timeline = parityTimeline(scenario, blocks);
    const Inputs src = makeInputs(scenario, corpus, (size_t)blocks * kBlock);
    std::unique_ptr<FaustPath> faust(new FaustPath());
    std::unique_ptr<PrePath> onDemand(new PrePath(false));
    std::unique_ptr<PrePath> always(new PrePath(true));
    Channels ins(15), faustOut(4), demandOut(4), alwaysOut(4);
    AlignedComparison faustVsDemand, faustVsAlways;
    LevelComparison levels[2];
    Difference firstWindow[2];
    double anchorGapFaust = 0.0, anchorGapFirst = 0.0;
    int windowLeft = 0;
    int analysingBlocks = 0;
    for (int b = 0; b < blocks; b++) {
        const Controls& c = timeline[(size_t)b];
        fillInputs(ins, src, (size_t)b * kBlock, c);
        faust->run(c, ins, faustOut);
        onDemand->run(c, ins, demandOut);
        always->run(c, ins, alwaysOut);
        faustVsDemand.add(faustOut, demandOut);
        if (b > 0 && discreteControlsDiffer(c, timeline[(size_t)b - 1]))
            for (LevelComparison& l : levels) l.controlsChanged();
        for (int ch = 0; ch < 2; ch++) levels[ch].add(faustOut.ptrs[(size_t)ch], demandOut.ptrs[(size_t)ch], kBlock);
        faustVsAlways.add(faustOut, alwaysOut);
        if (onDemand->stage->analysing()) analysingBlocks++;
        if (anyGate(c)) {
            const double gap = std::fabs((double)faust->extNow - (double)onDemand->stage->extFreqDetHz());
            if (gap > anchorGapFaust) anchorGapFaust = gap;
        }
        if (gateRises(c, b ? &timeline[(size_t)b - 1] : nullptr)) windowLeft = kFirstWindowSamples;
        if (windowLeft > 0) {
            for (int ch = 0; ch < 2; ch++)
                for (int i = 0; i < kBlock; i++)
                    firstWindow[ch].add((double)alwaysOut.data[(size_t)ch][(size_t)i] - (double)demandOut.data[(size_t)ch][(size_t)i]);
            const double gap = std::fabs((double)always->stage->extFreqDetHz() - (double)onDemand->stage->extFreqDetHz());
            if (gap > anchorGapFirst) anchorGapFirst = gap;
            windowLeft -= kBlock;
        }
    }
    printComparison(scenario, "faust-vs-prestage", faustVsDemand);
    printComparison(scenario, "faust-vs-prestage-always-analysing", faustVsAlways);
    printLevels(scenario, levels);
    static const char* kChannel[2] = {"preFilterOut", "loopHarmonyWet"};
    for (int ch = 0; ch < 2; ch++) {
        std::printf("%s\tfirst-200ms-on-demand-vs-always\t%s\tpeak %.1f dBFS\trms %.1f dBFS\twindows %llu samples\n",
                    scenario.c_str(), kChannel[ch], firstWindow[ch].peakDbfs(), firstWindow[ch].rmsDbfs(),
                    (unsigned long long)firstWindow[ch].samples);
    }
    std::printf("%s\tanchor\tmax |faust - prestage| while a key is held %.2f Hz\tmax |always - on-demand| in the first 200 ms %.2f Hz\tanalysing %d of %d blocks\n",
                scenario.c_str(), anchorGapFaust, anchorGapFirst, analysingBlocks, blocks);
    return 0;
}

int cost(const std::string& scenario, const std::string& impl, int blocks, const std::vector<float>& corpus) {
    const std::vector<Controls> timeline = costTimeline(scenario, blocks);
    const Inputs src = makeInputs(scenario, corpus, (size_t)blocks * kBlock);
    Channels ins(15), outs(4);
    std::unique_ptr<FaustPath> faust;
    std::unique_ptr<PrePath> stage;
    if (impl == "faust") faust.reset(new FaustPath());
    else if (impl == "prestage") stage.reset(new PrePath(false));
    else if (impl == "prestage-always-analysing") stage.reset(new PrePath(true));
    else { std::fprintf(stderr, "unknown implementation %s\n", impl.c_str()); return 2; }
    uint64_t hash = 1469598103934665603ull;
    for (int b = 0; b < blocks; b++) {
        const Controls& c = timeline[(size_t)b];
        fillInputs(ins, src, (size_t)b * kBlock, c);
        PARITY_TOGGLE_COLLECT();
        if (faust) faust->run(c, ins, outs);
        else stage->run(c, ins, outs);
        PARITY_TOGGLE_COLLECT();
        for (int i = 0; i < kBlock; i++) hash = (hash ^ aloop::floatBits(outs.data[0][(size_t)i])) * 1099511628211ull;
    }
    std::printf("cost\t%s\t%s\tblocks %d\thash %016llx\n", scenario.c_str(), impl.c_str(), blocks, (unsigned long long)hash);
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: harness compare <scenario> <wav>...\n       harness cost <scenario> <faust|prestage|prestage-always-analysing> <blocks> <wav>...\n");
        return 2;
    }
    const std::string mode = argv[1];
    const std::string scenario = argv[2];
    const int firstWav = mode == "cost" ? 5 : 3;
    if (argc <= firstWav) return 2;
    std::vector<float> corpus;
    for (int a = firstWav; a < argc; a++) {
        const std::vector<float> w = readWav(argv[a]);
        corpus.insert(corpus.end(), w.begin(), w.end());
    }
    if (corpus.empty()) return 2;
    if (mode == "compare") return compare(scenario, corpus);
    if (mode == "cost") return cost(scenario, argv[3], std::atoi(argv[4]), corpus);
    return 2;
}

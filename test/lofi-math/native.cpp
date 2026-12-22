#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <math.h>
#include <memory>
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
    std::vector<std::string> path;
    virtual ~UI() {}
    std::string full(const char* label) const
    {
        std::string p;
        for (const std::string& g : path) {
            if (!g.empty()) p += g + "/";
        }
        return p + label;
    }
    void openTabBox(const char* l) { path.push_back(l ? l : ""); }
    void openHorizontalBox(const char* l) { path.push_back(l ? l : ""); }
    void openVerticalBox(const char* l) { path.push_back(l ? l : ""); }
    void closeBox()
    {
        if (!path.empty()) path.pop_back();
    }
    void addButton(const char* l, float* z) { zones[full(l)] = z; }
    void addCheckButton(const char* l, float* z) { zones[full(l)] = z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addNumEntry(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalBargraph(const char*, float*, float, float) {}
    void addVerticalBargraph(const char*, float*, float, float) {}
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
    float* find(const std::string& name) const
    {
        std::map<std::string, float*>::const_iterator it = zones.find(name);
        if (it != zones.end()) return it->second;
        const std::string suffix = "/" + name;
        for (const auto& kv : zones) {
            const std::string& k = kv.first;
            if (k.size() > suffix.size() && k.compare(k.size() - suffix.size(), suffix.size(), suffix) == 0) return kv.second;
        }
        return nullptr;
    }
    float* require(const std::string& name) const
    {
        float* z = find(name);
        if (!z) {
            std::fprintf(stderr, "no zone %s\n", name.c_str());
            std::exit(2);
        }
        return z;
    }
    void set(const std::string& name, float v) { *require(name) = v; }
};

struct dsp {
    virtual ~dsp() {}
    virtual int getNumInputs() = 0;
    virtual int getNumOutputs() = 0;
    virtual void buildUserInterface(UI* ui_interface) = 0;
    virtual void init(int sample_rate) = 0;
    virtual void compute(int count, FAUSTFLOAT** inputs, FAUSTFLOAT** outputs) = 0;
};

namespace reflfx {
#include "gen_lfx.cpp"
}

namespace refpost {
#include "gen_post.cpp"
}

#include "src/dsp/lofi_chain.h"
#include "src/dsp/post_stage.h"

namespace {

const int kRate = 48000;
const int kBlock = 64;
const double kBpm = 120.0;
const size_t kSecond = 48000;
const size_t kMs = 48;
const size_t kExcerpt = kSecond;
const size_t kPhraseSamples = 8 * kSecond;
const size_t kEngageAt = 2 * kSecond;
const size_t kReleaseAt = 6 * kSecond;
const double kIdentityCeilingDb = -130.0;
const double kSmoothedIdentityCeilingDb = -110.0;
const double kParityRmsCeilingDb = -80.0;

unsigned readLe16(const unsigned char* p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
unsigned long readLe32(const unsigned char* p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

bool readPcm16(const char* path, std::vector<float>& out)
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
        const unsigned long size = readLe32(&bytes[pos + 4]);
        const unsigned char* body = &bytes[pos + 8];
        if (std::memcmp(&bytes[pos], "fmt ", 4) == 0) {
            format = readLe16(body);
            channels = readLe16(body + 2);
            bits = readLe16(body + 14);
        } else if (std::memcmp(&bytes[pos], "data", 4) == 0) {
            if (format != 1 || bits != 16 || channels < 1) return false;
            const size_t available = std::min((size_t)size, bytes.size() - pos - 8);
            const size_t frames = available / (2 * channels);
            out.assign(frames, 0.0f);
            for (size_t i = 0; i < frames; i++) out[i] = (float)(short)readLe16(body + 2 * i * channels) / 32768.0f;
            return true;
        }
        pos += 8 + size + (size & 1UL);
    }
    return false;
}

struct Excerpt {
    double rms;
    std::vector<float> samples;
};

bool loudestSecondOf(const char* path, Excerpt& e)
{
    std::vector<float> clip;
    if (!readPcm16(path, clip) || clip.size() < kExcerpt) return false;
    size_t best = 0;
    double bestSq = -1.0;
    for (size_t from = 0; from + kExcerpt <= clip.size(); from += kSecond / 10) {
        double sq = 0.0;
        for (size_t i = from; i < from + kExcerpt; i++) sq += (double)clip[i] * clip[i];
        if (sq > bestSq) {
            bestSq = sq;
            best = from;
        }
    }
    float peak = 0.0f;
    for (size_t i = best; i < best + kExcerpt; i++) peak = std::max(peak, std::fabs(clip[i]));
    if (peak < 1.0e-4f) return false;
    const float gain = 0.7f / peak;
    e.samples.assign(clip.begin() + (long)best, clip.begin() + (long)(best + kExcerpt));
    for (float& v : e.samples) v *= gain;
    e.rms = std::sqrt(bestSq / (double)kExcerpt) * gain;
    return true;
}

void appendPluckedSaws(std::vector<float>& phrase)
{
    const double notes[4] = {110.0, 146.83, 196.0, 246.94};
    const size_t start = phrase.size();
    for (size_t i = start; i < kPhraseSamples; i++) {
        const size_t local = i - start;
        const double t = (double)(local % (kSecond / 4)) / kRate;
        const double f = notes[(local / (kSecond / 4)) % 4];
        const double saw = 2.0 * (f * t - std::floor(f * t)) - 1.0;
        phrase.push_back((float)(0.6 * std::exp(-4.0 * t) * saw));
    }
}

std::vector<float> phraseFrom(int count, char** paths)
{
    std::vector<Excerpt> excerpts;
    for (int i = 0; i < count; i++) {
        Excerpt e;
        if (loudestSecondOf(paths[i], e)) excerpts.push_back(e);
    }
    std::sort(excerpts.begin(), excerpts.end(), [](const Excerpt& a, const Excerpt& b) { return a.rms > b.rms; });
    std::vector<float> phrase;
    phrase.reserve(kPhraseSamples);
    for (const Excerpt& e : excerpts) {
        if (phrase.size() + kExcerpt > kPhraseSamples) break;
        phrase.insert(phrase.end(), e.samples.begin(), e.samples.end());
    }
    std::printf("#material\t%zu loud one-second excerpts, %zu synthetic samples\n", phrase.size() / kExcerpt, kPhraseSamples - phrase.size());
    appendPluckedSaws(phrase);
    return phrase;
}

double gatePhaseAt(size_t sample)
{
    const double beatLen = (double)kRate * 60.0 / kBpm;
    return std::fmod((double)sample / beatLen, 4.0) / 4.0;
}

double dbfs(double v) { return v > 0.0 ? 20.0 * std::log10(v) : -999.0; }

struct Diff {
    double peak = 0.0;
    double sumSq = 0.0;
    double refSq = 0.0;
    size_t samples = 0;
    size_t nonFinite = 0;

    void add(const float* ref, const float* got, size_t from, size_t to)
    {
        for (size_t i = from; i < to; i++) {
            if (!std::isfinite(ref[i]) || !std::isfinite(got[i])) {
                nonFinite++;
                continue;
            }
            const double e = (double)got[i] - (double)ref[i];
            peak = std::max(peak, std::fabs(e));
            sumSq += e * e;
            refSq += (double)ref[i] * (double)ref[i];
            samples++;
        }
    }
    double peakDb() const { return dbfs(peak); }
    double rmsDb() const { return samples ? dbfs(std::sqrt(sumSq / (double)samples)) : -999.0; }
    double refRmsDb() const { return samples ? dbfs(std::sqrt(refSq / (double)samples)) : -999.0; }
};

struct Window {
    const char* name;
    size_t from;
    size_t to;
    bool identity;
};

std::vector<Window> windowsAround(size_t engageAt, size_t releaseAt, size_t end)
{
    std::vector<Window> w;
    if (engageAt > 0) w.push_back(Window{"before_engage", 0, engageAt, true});
    w.push_back(Window{"engage_0_1ms", engageAt, engageAt + kMs, false});
    w.push_back(Window{"engage_1_50ms", engageAt + kMs, engageAt + 50 * kMs, false});
    w.push_back(Window{"engage_50_500ms", engageAt + 50 * kMs, engageAt + 500 * kMs, false});
    w.push_back(Window{"engaged_settled", engageAt + 500 * kMs, releaseAt, false});
    w.push_back(Window{"after_release_50ms", releaseAt + 50 * kMs, end, true});
    return w;
}

struct Verdict {
    bool pass = true;
    void require(bool ok, const std::string& what)
    {
        if (ok) return;
        pass = false;
        std::printf("#FAIL\t%s\n", what.c_str());
    }
};

struct LofiCase {
    const char* name;
    const char* controls[8];
    int controlCount;
    float value;
    bool shapedByDesign;
};

const LofiCase kLofiCases[] = {
    {"flanger", {"FLANGEAMT"}, 1, 0.7f, false},
    {"tremolo", {"TREMOLOAMT"}, 1, 0.7f, false},
    {"phaser", {"PHASERAMT"}, 1, 0.7f, false},
    {"distortion", {"DISTAMT"}, 1, 0.7f, false},
    {"bitcrush", {"BITCRUSHAMT"}, 1, 0.7f, false},
    {"vinyl", {"VINYLAMT"}, 1, 0.7f, false},
    {"flutter", {"FLUTTERAMT"}, 1, 0.7f, false},
    {"gate", {"GATEAMT"}, 1, 1.0f, true},
    {"allon", {"FLANGEAMT", "TREMOLOAMT", "PHASERAMT", "DISTAMT", "BITCRUSHAMT", "VINYLAMT", "FLUTTERAMT", "GATEAMT"}, 8, 0.7f, true},
};

const LofiCase* lofiCaseNamed(const std::string& name)
{
    for (const LofiCase& c : kLofiCases) {
        if (name == c.name) return &c;
    }
    return nullptr;
}

struct LofiPair {
    std::unique_ptr<reflfx::GuitarLofiFxRef> faust{new reflfx::GuitarLofiFxRef()};
    std::unique_ptr<aloop::LofiChain> native{new aloop::LofiChain()};
    UI ui;
    float* faustCells[8] = {};
    float* nativeCells[8] = {};
    float* faustGatePhase = nullptr;
    const LofiCase* engaged = nullptr;

    explicit LofiPair(const LofiCase* c) : engaged(c)
    {
        faust->init(kRate);
        faust->buildUserInterface(&ui);
        native->init(kRate, kBlock);
        faustGatePhase = ui.require("GATEPHASE");
        for (int k = 0; c && k < c->controlCount; k++) {
            faustCells[k] = ui.require(c->controls[k]);
            nativeCells[k] = native->controlCell((std::string("fx2/") + c->controls[k]).c_str());
            if (!nativeCells[k]) {
                std::fprintf(stderr, "LofiChain has no cell fx2/%s\n", c->controls[k]);
                std::exit(2);
            }
        }
    }
    void engage(float v)
    {
        for (int k = 0; engaged && k < engaged->controlCount; k++) {
            *faustCells[k] = v;
            *nativeCells[k] = v;
        }
    }
};

void runLofi(const std::vector<float>& input, const LofiCase& c, size_t engageAt, size_t releaseAt, std::vector<float>& faustOut,
             std::vector<float>& nativeOut, bool& bypassedAtEnd)
{
    LofiPair pair(&c);
    faustOut.assign(input.size(), 0.0f);
    nativeOut = input;
    for (size_t at = 0; at + kBlock <= input.size(); at += kBlock) {
        pair.engage(at >= engageAt && at < releaseAt ? c.value : 0.0f);
        const double start = gatePhaseAt(at);
        *pair.faustGatePhase = (float)start;
        pair.native->setGatePhases(start, gatePhaseAt(at + kBlock));
        float* in = const_cast<float*>(&input[at]);
        float* out = &faustOut[at];
        pair.faust->compute(kBlock, &in, &out);
        pair.native->process(&nativeOut[at], kBlock);
    }
    bypassedAtEnd = pair.native->bypassed();
}

double floatAccumulatedTurn(float turnsPerSample, size_t samples)
{
    float t = 0.0f;
    for (size_t i = 0; i < samples; i++) {
        const float next = t + turnsPerSample;
        t = next - std::floor(next);
    }
    return t;
}

void noteLfoPhaseOffsets()
{
    const float bankTurnsPerSample = 0.1f / (float)kRate * std::pow(10.0f, 2.0f * 0.5f);
    const float flutterTurnsPerSample = 9.0f / (float)kRate;
    const float dubTurnsPerSample = 0.02f / (float)kRate * std::pow(10.0f, 3.0f * 0.5f);
    const float rates[3] = {bankTurnsPerSample, flutterTurnsPerSample, dubTurnsPerSample};
    const char* names[3] = {"bank_lfo_1hz", "flutter_lfo_9hz", "dub_lfo_rate_0.5"};
    for (int k = 0; k < 3; k++) {
        const double accumulated = floatAccumulatedTurn(rates[k], kEngageAt);
        const double exact = std::fmod((double)rates[k] * (double)kEngageAt, 1.0);
        double offset = accumulated - exact;
        offset -= std::floor(offset + 0.5);
        std::printf("#lfo_phase_at_engage\t%s\tfaust_float_accumulator_minus_exact_turns\t%.3e\n", names[k], offset);
    }
}

int lofiParity(const std::vector<float>& phrase)
{
    Verdict verdict;
    noteLfoPhaseOffsets();
    std::printf("suite\tcase\tmode\twindow\tsamples\tpeak_diff_dbfs\trms_diff_dbfs\tref_rms_dbfs\tnonfinite\n");
    for (const LofiCase& c : kLofiCases) {
        for (int mode = 0; mode < 2; mode++) {
            const bool midPhrase = mode == 0;
            const size_t engageAt = midPhrase ? kEngageAt : 0;
            std::vector<float> faustOut, nativeOut;
            bool bypassedAtEnd = false;
            runLofi(phrase, c, engageAt, kReleaseAt, faustOut, nativeOut, bypassedAtEnd);
            const char* modeName = midPhrase ? "mid_phrase" : "from_start";
            verdict.require(bypassedAtEnd, std::string("lofi ") + c.name + " " + modeName + " not bypassed after release");
            for (const Window& w : windowsAround(engageAt, kReleaseAt, phrase.size())) {
                Diff d;
                d.add(&faustOut[0], &nativeOut[0], w.from, w.to);
                std::printf("lofi\t%s\t%s\t%s\t%zu\t%.1f\t%.1f\t%.1f\t%zu\n", c.name, modeName, w.name, d.samples, d.peakDb(), d.rmsDb(),
                            d.refRmsDb(), d.nonFinite);
                const std::string where = std::string("lofi ") + c.name + " " + modeName + " " + w.name;
                verdict.require(d.nonFinite == 0, where + " non-finite");
                if (w.identity) verdict.require(d.peakDb() <= kIdentityCeilingDb, where + " not identical to the Faust stage");
                const bool settled = std::strcmp(w.name, "engaged_settled") == 0 || std::strcmp(w.name, "engage_50_500ms") == 0;
                if (!midPhrase && settled && !c.shapedByDesign) verdict.require(d.rmsDb() <= kParityRmsCeilingDb, where + " differs from the Faust maths");
            }
        }
    }
    std::printf("#lofi_parity\t%s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict.pass ? 0 : 1;
}

struct Setting {
    const char* zone;
    float value;
    size_t from;
    size_t to;
};

enum class PostExpect { Identity, SmoothedIdentity, LfoParity, ShapedByDesign };

struct PostCase {
    const char* name;
    Setting settings[6];
    int count;
    PostExpect expect;
};

const size_t kEnd = kPhraseSamples;

const PostCase kPostCases[] = {
    {"idle", {}, 0, PostExpect::Identity},
    {"folds",
     {{"MONITORFOLD", 1.0f, kSecond, 3 * kSecond},
      {"SUSTAINGATE", 1.0f, kSecond / 2, 4 * kSecond},
      {"in:freeXpose", 1.0f, 2 * kSecond, 5 * kSecond},
      {"in:g0", 1.0f, 5 * kSecond / 2, 7 * kSecond / 2},
      {"GLITCHFOLD", 1.0f, 5 * kSecond, 11 * kSecond / 2}},
     5,
     PostExpect::SmoothedIdentity},
    {"gate_p0", {{"fx/dubgate/amt", 1.0f, kEngageAt, kReleaseAt}, {"fx/dubgate/pattern", 0.0f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"gate_p1", {{"fx/dubgate/amt", 1.0f, kEngageAt, kReleaseAt}, {"fx/dubgate/pattern", 0.25f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"gate_p2", {{"fx/dubgate/amt", 1.0f, kEngageAt, kReleaseAt}, {"fx/dubgate/pattern", 0.5f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"gate_p3", {{"fx/dubgate/amt", 1.0f, kEngageAt, kReleaseAt}, {"fx/dubgate/pattern", 0.75f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"lfo_sine_from_start", {{"fx/dublfo/depth", 1.0f, 0, kReleaseAt}, {"fx/dublfo/rate", 0.5f, 0, kEnd}}, 2, PostExpect::LfoParity},
    {"lfo_sine_mid_phrase", {{"fx/dublfo/depth", 1.0f, kEngageAt, kReleaseAt}, {"fx/dublfo/rate", 0.5f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"lfo_square_from_start",
     {{"fx/dublfo/depth", 1.0f, 0, kReleaseAt}, {"fx/dublfo/shape", 1.0f, 0, kEnd}, {"fx/dublfo/rate", 0.5f, 0, kEnd}},
     3,
     PostExpect::ShapedByDesign},
    {"lfo_wobble_from_start",
     {{"fx/dublfo/depth", 1.0f, 0, kReleaseAt}, {"fx/dublfo/target", 1.0f, 0, kEnd}, {"fx/dublfo/rate", 0.5f, 0, kEnd}},
     3,
     PostExpect::ShapedByDesign},
    {"lfo_mixed_from_start",
     {{"fx/dublfo/depth", 0.6f, 0, kReleaseAt},
      {"fx/dublfo/shape", 0.4f, 0, kEnd},
      {"fx/dublfo/target", 0.5f, 0, kEnd},
      {"fx/dublfo/phase", 0.25f, 0, kEnd},
      {"fx/dublfo/rate", 0.6f, 0, kEnd}},
     5,
     PostExpect::ShapedByDesign},
};

const PostCase* postCaseNamed(const std::string& name)
{
    for (const PostCase& c : kPostCases) {
        if (name == c.name) return &c;
    }
    return nullptr;
}

float defaultOf(const char* zone) { return std::strcmp(zone, "fx/dublfo/rate") == 0 ? 0.3f : 0.0f; }

const char* kPostOutputNames[4] = {"filtOut", "loopSumOut", "recordTap", "inputFxOut"};

struct PostInputs {
    std::vector<float> cue, loopSum, harmony;
    std::vector<float> freeXpose = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> zeros = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> gate0 = std::vector<float>((size_t)kBlock, 0.0f);

    explicit PostInputs(const std::vector<float>& phrase) : cue(phrase), loopSum(phrase.size()), harmony(phrase.size())
    {
        const size_t n = phrase.size();
        for (size_t i = 0; i < n; i++) {
            loopSum[i] = 0.5f * phrase[(i + 13 * kSecond / 10) % n];
            harmony[i] = 0.25f * phrase[(i + 29 * kSecond / 10) % n];
        }
    }
    void wire(size_t at, float** ins)
    {
        ins[0] = &cue[at];
        ins[1] = &cue[at];
        ins[2] = &loopSum[at];
        ins[3] = &harmony[at];
        ins[4] = &freeXpose[0];
        for (int v = 0; v < 6; v++) {
            ins[5 + 2 * v] = &zeros[0];
            ins[6 + 2 * v] = v == 0 ? &gate0[0] : &zeros[0];
        }
        ins[17] = nullptr;
    }
};

struct PostPair {
    std::unique_ptr<refpost::AloopPostRef> faust{new refpost::AloopPostRef()};
    std::unique_ptr<aloop::PostStage> native{new aloop::PostStage()};
    UI faustUi;
    UI nativeUi;
    float* faustClock = nullptr;

    PostPair()
    {
        faust->init(kRate);
        faust->buildUserInterface(&faustUi);
        native->init(kRate, kBlock);
        native->buildUserInterface(&nativeUi);
        faustClock = faustUi.require("fx/dubgate/clockphase");
    }
    void apply(const PostCase& c, size_t at, PostInputs& inputs)
    {
        for (int k = 0; k < c.count; k++) {
            const Setting& s = c.settings[k];
            const float v = at >= s.from && at < s.to ? s.value : defaultOf(s.zone);
            if (std::strcmp(s.zone, "in:freeXpose") == 0) {
                std::fill(inputs.freeXpose.begin(), inputs.freeXpose.end(), v);
            } else if (std::strcmp(s.zone, "in:g0") == 0) {
                std::fill(inputs.gate0.begin(), inputs.gate0.end(), v);
            } else {
                faustUi.set(s.zone, v);
                nativeUi.set(s.zone, v);
            }
        }
        const double start = gatePhaseAt(at);
        *faustClock = (float)start;
        native->setGatePhases(start, gatePhaseAt(at + kBlock));
    }
};

void engageSpan(const PostCase& c, size_t& engageAt, size_t& releaseAt)
{
    engageAt = kEnd;
    releaseAt = 0;
    for (int k = 0; k < c.count; k++) {
        const Setting& s = c.settings[k];
        if (s.from == 0 && s.to == kEnd) continue;
        engageAt = std::min(engageAt, s.from);
        releaseAt = std::max(releaseAt, s.to);
    }
}

int postParity(const std::vector<float>& phrase)
{
    Verdict verdict;
    std::printf("suite\tcase\twindow\tworst_output\tsamples\tpeak_diff_dbfs\trms_diff_dbfs\tref_rms_dbfs\tnonfinite\n");
    for (const PostCase& c : kPostCases) {
        PostInputs inputs(phrase);
        PostPair pair;
        std::vector<float> faustOut[4], nativeOut[4];
        for (int o = 0; o < 4; o++) {
            faustOut[o].assign(phrase.size(), 0.0f);
            nativeOut[o].assign(phrase.size(), 0.0f);
        }
        float* ins[18];
        for (size_t at = 0; at + kBlock <= phrase.size(); at += kBlock) {
            pair.apply(c, at, inputs);
            inputs.wire(at, ins);
            float* fo[4] = {&faustOut[0][at], &faustOut[1][at], &faustOut[2][at], &faustOut[3][at]};
            float* no[4] = {&nativeOut[0][at], &nativeOut[1][at], &nativeOut[2][at], &nativeOut[3][at]};
            pair.faust->compute(kBlock, ins, fo);
            pair.native->compute(kBlock, ins, no);
        }
        size_t engageAt = 0, releaseAt = 0;
        engageSpan(c, engageAt, releaseAt);
        std::vector<Window> windows;
        if (c.expect == PostExpect::Identity || c.expect == PostExpect::SmoothedIdentity)
            windows.push_back(Window{"whole", 0, phrase.size(), true});
        else
            windows = windowsAround(engageAt == kEnd ? 0 : engageAt, releaseAt, phrase.size());
        for (const Window& w : windows) {
            Diff worst;
            int worstOutput = 0;
            size_t nonFinite = 0;
            for (int o = 0; o < 4; o++) {
                Diff d;
                d.add(&faustOut[o][0], &nativeOut[o][0], w.from, w.to);
                nonFinite += d.nonFinite;
                if (o == 0 || d.peak > worst.peak) {
                    worst = d;
                    worstOutput = o;
                }
            }
            std::printf("post\t%s\t%s\t%s\t%zu\t%.1f\t%.1f\t%.1f\t%zu\n", c.name, w.name, kPostOutputNames[worstOutput], worst.samples,
                        worst.peakDb(), worst.rmsDb(), worst.refRmsDb(), nonFinite);
            const std::string where = std::string("post ") + c.name + " " + w.name;
            verdict.require(nonFinite == 0, where + " non-finite");
            const double ceiling = c.expect == PostExpect::SmoothedIdentity ? kSmoothedIdentityCeilingDb : kIdentityCeilingDb;
            if (w.identity) verdict.require(worst.peakDb() <= ceiling, where + " not identical to the Faust stage");
            const bool settled = std::strcmp(w.name, "engaged_settled") == 0;
            if (c.expect == PostExpect::LfoParity && settled) verdict.require(worst.rmsDb() <= kParityRmsCeilingDb, where + " differs from the Faust maths");
        }
    }
    std::printf("#post_parity\t%s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict.pass ? 0 : 1;
}

struct BlockRunner {
    virtual ~BlockRunner() {}
    virtual void block(size_t at) = 0;
};

struct LofiFaustRunner : BlockRunner {
    LofiPair pair;
    const std::vector<float>& input;
    std::vector<float> output;
    LofiFaustRunner(const LofiCase* c, const std::vector<float>& in) : pair(c), input(in), output(in.size())
    {
        if (c) pair.engage(c->value);
    }
    void block(size_t at) override
    {
        *pair.faustGatePhase = (float)gatePhaseAt(at);
        float* in = const_cast<float*>(&input[at]);
        float* out = &output[at];
        pair.faust->compute(kBlock, &in, &out);
    }
};

struct LofiNativeRunner : BlockRunner {
    LofiPair pair;
    std::vector<float> buffer;
    LofiNativeRunner(const LofiCase* c, const std::vector<float>& in) : pair(c), buffer(in)
    {
        if (c) pair.engage(c->value);
    }
    void block(size_t at) override
    {
        pair.native->setGatePhases(gatePhaseAt(at), gatePhaseAt(at + kBlock));
        pair.native->process(&buffer[at], kBlock);
    }
};

struct PostRunner : BlockRunner {
    PostInputs inputs;
    PostPair pair;
    const PostCase* scene;
    bool faust;
    std::vector<float> out[4];
    float* ins[18] = {};
    PostRunner(const PostCase* c, const std::vector<float>& phrase, bool useFaust) : inputs(phrase), scene(c), faust(useFaust)
    {
        for (int o = 0; o < 4; o++) out[o].assign((size_t)kBlock, 0.0f);
        if (scene) pair.apply(*scene, kEngageAt, inputs);
    }
    void block(size_t at) override
    {
        const double start = gatePhaseAt(at);
        inputs.wire(at, ins);
        float* outs[4] = {&out[0][0], &out[1][0], &out[2][0], &out[3][0]};
        if (faust) {
            *pair.faustClock = (float)start;
            pair.faust->compute(kBlock, ins, outs);
        } else {
            pair.native->setGatePhases(start, gatePhaseAt(at + kBlock));
            pair.native->compute(kBlock, ins, outs);
        }
    }
};

const PostCase kPostBenchScenes[] = {
    {"idle", {}, 0, PostExpect::Identity},
    {"gate", {{"fx/dubgate/amt", 1.0f, 0, kEnd}, {"fx/dubgate/pattern", 0.75f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"lfo_vol", {{"fx/dublfo/depth", 1.0f, 0, kEnd}, {"fx/dublfo/shape", 0.5f, 0, kEnd}}, 2, PostExpect::ShapedByDesign},
    {"lfo_wobble",
     {{"fx/dublfo/depth", 1.0f, 0, kEnd}, {"fx/dublfo/shape", 0.5f, 0, kEnd}, {"fx/dublfo/target", 1.0f, 0, kEnd}},
     3,
     PostExpect::ShapedByDesign},
};

}

extern "C" __attribute__((noinline)) void native_measured_blocks(BlockRunner* runner, size_t firstAt, int blocks)
{
    for (int b = 0; b < blocks; b++) runner->block(firstAt + (size_t)b * (size_t)kBlock);
}

namespace {

int bench(const std::string& suite, const std::string& impl, const std::string& scene, int blocks, const std::vector<float>& phrase)
{
    const int warmup = 128;
    const int available = (int)(phrase.size() / (size_t)kBlock) - warmup - 1;
    blocks = std::max(1, std::min(blocks, available));
    std::unique_ptr<BlockRunner> runner;
    if (suite == "lofi") {
        const LofiCase* c = scene == "idle" ? nullptr : lofiCaseNamed(scene);
        if (scene != "idle" && !c) return 2;
        if (impl == "faust") runner.reset(new LofiFaustRunner(c, phrase));
        else runner.reset(new LofiNativeRunner(c, phrase));
    } else {
        const PostCase* c = nullptr;
        for (const PostCase& s : kPostBenchScenes) {
            if (scene == s.name) c = &s;
        }
        if (!c) return 2;
        runner.reset(new PostRunner(c, phrase, impl == "faust"));
    }
    for (int b = 0; b < warmup; b++) runner->block((size_t)b * (size_t)kBlock);
    native_measured_blocks(runner.get(), (size_t)warmup * (size_t)kBlock, blocks);
    std::printf("bench\t%s\t%s\t%s\t%d\n", suite.c_str(), impl.c_str(), scene.c_str(), blocks);
    return 0;
}

}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: native lofi-parity|post-parity <wav...> | bench lofi|post faust|native <scene> <blocks> <wav...>\n");
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "lofi-parity") return lofiParity(phraseFrom(argc - 2, argv + 2));
    if (mode == "post-parity") return postParity(phraseFrom(argc - 2, argv + 2));
    if (mode == "bench" && argc >= 6) return bench(argv[2], argv[3], argv[4], std::atoi(argv[5]), phraseFrom(argc - 6, argv + 6));
    return 2;
}

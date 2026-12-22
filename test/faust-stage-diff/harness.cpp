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

#include "remembered_math.h"
#include "snacPeriodTracker.h"
#include "pitch_ffi.h"
#include "pitch_poly_ffi.h"

#define FAUSTFLOAT float
struct Meta { void declare(const char*, const char*) {} };
struct UI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    std::string full(const char* label) const {
        std::string p;
        for (const std::string& g : path) if (!g.empty()) { p += g; p += "/"; }
        return p + label;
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
    float* find(const std::string& name) const {
        auto it = zones.find(name);
        if (it != zones.end()) return it->second;
        for (const auto& kv : zones) {
            const std::string& k = kv.first;
            if (k.size() >= name.size() && k.compare(k.size() - name.size(), name.size(), name) == 0) return kv.second;
        }
        return nullptr;
    }
};
struct dsp { virtual ~dsp() {} };

namespace pre {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_pre.cpp"
}
namespace post {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_post.cpp"
}

static std::vector<float> readWav(const char* path) {
    std::vector<float> out;
    FILE* f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", path); std::exit(2); }
    std::vector<unsigned char> bytes;
    unsigned char buf[65536];
    size_t got;
    while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    std::fclose(f);
    size_t at = 12;
    int channels = 1, bits = 16, format = 1;
    while (at + 8 <= bytes.size()) {
        uint32_t size;
        std::memcpy(&size, &bytes[at + 4], 4);
        if (std::memcmp(&bytes[at], "fmt ", 4) == 0) {
            uint16_t fmt, chs, bps;
            std::memcpy(&fmt, &bytes[at + 8], 2);
            std::memcpy(&chs, &bytes[at + 10], 2);
            std::memcpy(&bps, &bytes[at + 22], 2);
            format = fmt; channels = chs; bits = bps;
        } else if (std::memcmp(&bytes[at], "data", 4) == 0) {
            const size_t frameBytes = (size_t)channels * (size_t)bits / 8;
            const size_t frames = std::min<size_t>(size, bytes.size() - at - 8) / frameBytes;
            for (size_t i = 0; i < frames; i++) {
                const unsigned char* s = &bytes[at + 8 + i * frameBytes];
                float v;
                if (format == 3 && bits == 32) std::memcpy(&v, s, 4);
                else if (bits == 16) { int16_t w; std::memcpy(&w, s, 2); v = (float)w / 32768.0f; }
                else if (bits == 24) { int32_t w = (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24); v = (float)(w >> 8) / 8388608.0f; }
                else { int32_t w; std::memcpy(&w, s, 4); v = (float)w / 2147483648.0f; }
                out.push_back(v);
            }
            break;
        }
        at += 8 + size + (size & 1);
    }
    return out;
}

struct Stage {
    UI ui;
    void set(const char* name, float v) const { if (float* z = ui.find(name)) *z = v; }
};

static float ramp(double t, double from, double to, float a, float b) {
    if (t <= from) return a;
    if (t >= to) return b;
    return a + (b - a) * (float)((t - from) / (to - from));
}

static bool inSpan(double t, double from, double to) { return t >= from && t < to; }

int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: harness <block> <out.f32> <wav>...\n"); return 2; }
    const int n = std::atoi(argv[1]);
    std::vector<float> input;
    for (int a = 3; a < argc; a++) {
        std::vector<float> w = readWav(argv[a]);
        input.insert(input.end(), w.begin(), w.end());
    }
    const double sr = 48000.0;
    const size_t loopDelay = (size_t)(1.5 * sr);
    auto a = std::make_unique<pre::AloopPreDsp>();
    auto b = std::make_unique<post::AloopPostDsp>();
    a->init(48000);
    b->init(48000);
    Stage sa, sb;
    a->buildUserInterface(&sa.ui);
    b->buildUserInterface(&sb.ui);
    auto tracker = std::make_unique<SnacPeriodTracker>();
    tracker->setSampleRate((float)sr);
    const int preIn = a->getNumInputs(), preOut = a->getNumOutputs();
    const int postIn = b->getNumInputs(), postOut = b->getNumOutputs();
    std::vector<std::vector<float>> pi((size_t)preIn, std::vector<float>((size_t)n)), po((size_t)preOut, std::vector<float>((size_t)n));
    std::vector<std::vector<float>> qi((size_t)postIn, std::vector<float>((size_t)n)), qo((size_t)postOut, std::vector<float>((size_t)n));
    std::vector<float*> pip, pop, qip, qop;
    for (auto& v : pi) pip.push_back(v.data());
    for (auto& v : po) pop.push_back(v.data());
    for (auto& v : qi) qip.push_back(v.data());
    for (auto& v : qo) qop.push_back(v.data());
    FILE* of = std::fopen(argv[2], "wb");
    if (!of) return 2;
    const int channels = preOut + postOut;
    std::vector<float> frame((size_t)n * (size_t)channels);
    const size_t blocks = input.size() / (size_t)n;
    for (size_t blk = 0; blk < blocks; blk++) {
        const double t = (double)(blk * (size_t)n) / sr;
        const float free = inSpan(t, 36.0, 37.0) ? 1.0f : 0.0f;
        for (int i = 0; i < n; i++) {
            const size_t at = blk * (size_t)n + (size_t)i;
            pi[0][(size_t)i] = input[at];
            pi[1][(size_t)i] = at >= loopDelay ? 0.6f * input[at - loopDelay] : 0.0f;
            pi[2][(size_t)i] = free;
        }
        const float notes[6] = { 64.0f, 67.0f, 55.0f, 60.0f, 72.0f, 48.0f };
        for (int v = 0; v < 6; v++) {
            const bool gate = (v < 3 && inSpan(t, 2.0, 5.0)) || (v == 3 && inSpan(t, 30.0, 33.0)) || (v == 4 && inSpan(t, 36.0, 38.0));
            std::fill(pi[(size_t)(3 + 2 * v)].begin(), pi[(size_t)(3 + 2 * v)].end(), notes[v]);
            std::fill(pi[(size_t)(4 + 2 * v)].begin(), pi[(size_t)(4 + 2 * v)].end(), gate ? 1.0f : 0.0f);
        }
        sa.set("HPCUT", inSpan(t, 4.0, 12.0) ? ramp(t, 4.0, 8.0, 0.0f, 0.6f) : 0.0f);
        sa.set("LPCUT", inSpan(t, 8.0, 16.0) ? ramp(t, 8.0, 12.0, 1.0f, 0.2f) : 1.0f);
        sa.set("LPRES", inSpan(t, 8.0, 16.0) ? 0.5f : 0.0f);
        sa.set("LPSLOPE", inSpan(t, 12.0, 16.0) ? 1.0f : 0.0f);
        sa.set("ENGAGED", inSpan(t, 16.0, 20.0) ? 1.0f : 0.0f);
        sa.set("SEMIS", inSpan(t, 16.0, 20.0) ? 7.0f : 0.0f);
        sa.set("FORMANT", inSpan(t, 16.0, 20.0) ? 0.5f : 0.0f);
        sa.set("DIV", inSpan(t, 20.0, 24.0) ? 4.0f : 0.0f);
        sa.set("MLB", 1500.0f);
        sa.set("RECORDEDBEATS", 4.0f);
        const float hz = tracker->frequencyHz((float)sr);
        sa.set("fx/extfreqdet", hz > 1500.0f ? 1500.0f : hz);
        for (int i = 0; i < n; i++) tracker->tick(pi[0][(size_t)i]);
        sb.set("fx/dubgate/amt", inSpan(t, 24.0, 28.0) ? 0.8f : 0.0f);
        sb.set("fx/dubgate/pattern", ramp(t, 24.0, 28.0, 0.0f, 1.0f));
        sb.set("fx/dubgate/clockphase", (float)std::fmod(t * 0.5, 1.0));
        sb.set("fx/dublfo/depth", inSpan(t, 28.0, 34.0) ? 0.7f : 0.0f);
        sb.set("fx/dublfo/rate", 0.5f);
        sb.set("fx/dublfo/shape", 0.2f);
        sb.set("fx/dublfo/target", ramp(t, 28.0, 34.0, 0.0f, 1.0f));
        sb.set("SUSTAINGATE", inSpan(t, 34.0, 35.0) ? 0.0f : 1.0f);
        sb.set("MONITORFOLD", free);
        a->compute(n, pip.data(), pop.data());
        for (int i = 0; i < n; i++) {
            qi[0][(size_t)i] = po[0][(size_t)i];
            qi[1][(size_t)i] = po[std::min(2, preOut - 1)][(size_t)i];
            qi[2][(size_t)i] = po[std::min(3, preOut - 1)][(size_t)i];
            qi[3][(size_t)i] = po[1][(size_t)i];
            for (int c = 4; c < postIn; c++) qi[(size_t)c][(size_t)i] = pi[(size_t)(c - 2)][(size_t)i];
        }
        b->compute(n, qip.data(), qop.data());
        for (int i = 0; i < n; i++) {
            for (int c = 0; c < preOut; c++) frame[(size_t)i * (size_t)channels + (size_t)c] = po[(size_t)c][(size_t)i];
            for (int c = 0; c < postOut; c++) frame[(size_t)i * (size_t)channels + (size_t)(preOut + c)] = qo[(size_t)c][(size_t)i];
        }
        std::fwrite(frame.data(), sizeof(float), frame.size(), of);
    }
    std::fclose(of);
    std::printf("blocks %zu channels %d\n", blocks, channels);
    return 0;
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <math.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "remembered_math.h"
#include "snacPeriodTracker.h"
#include "pitch_ffi.h"
#include "pitch_poly_ffi.h"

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

namespace pre {
ALOOP_REMEMBER_FAUST_MATH
#include "loop_pre.cpp"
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
            uint16_t fmt, ch, bps;
            std::memcpy(&fmt, &bytes[at + 8], 2);
            std::memcpy(&ch, &bytes[at + 10], 2);
            std::memcpy(&bps, &bytes[at + 22], 2);
            format = fmt; channels = ch; bits = bps;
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

struct Span { double from, to; };

static bool within(const std::vector<Span>& spans, double t) {
    for (const Span& s : spans) if (t >= s.from && t < s.to) return true;
    return false;
}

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
    auto stage = std::make_unique<pre::AloopPreDsp>();
    stage->init(48000);
    UI ui;
    stage->buildUserInterface(&ui);
    float* extFreqDet = ui.zone("fx/extfreqdet");
    float* formant = ui.zone("FORMANT");
    auto leader = std::make_unique<SnacPeriodTracker>();
    leader->setSampleRate((float)sr);

    const std::vector<Span> shift = { {5.0, 6.0}, {15.0, 16.5}, {28.0, 29.0} };
    struct Voice { std::vector<Span> spans; float note; };
    const Voice voices[6] = {
        { { {2.0, 5.0}, {20.0, 26.0} }, 64.0f },
        { { {3.0, 7.0}, {22.0, 27.0} }, 67.0f },
        { { {10.0, 14.0}, {30.0, 34.0} }, 55.0f },
        { { {24.0, 30.0} }, 60.0f },
        { { {12.0, 13.0}, {35.0, 37.0} }, 72.0f },
        { { {36.0, 38.0} }, 48.0f },
    };

    std::vector<std::vector<float>> in(15, std::vector<float>((size_t)n, 0.0f));
    std::vector<std::vector<float>> out(4, std::vector<float>((size_t)n, 0.0f));
    float* ins[15];
    float* outs[4];
    for (int c = 0; c < 15; c++) ins[c] = in[(size_t)c].data();
    for (int c = 0; c < 4; c++) outs[c] = out[(size_t)c].data();
    FILE* of = std::fopen(argv[2], "wb");
    if (!of) return 2;
    std::vector<float> frame((size_t)n * 4);
    const size_t blocks = input.size() / (size_t)n;
    for (size_t b = 0; b < blocks; b++) {
        const double t = (double)(b * (size_t)n) / sr;
        for (int i = 0; i < n; i++) {
            const size_t at = b * (size_t)n + (size_t)i;
            in[0][(size_t)i] = input[at];
            in[1][(size_t)i] = at >= loopDelay ? 0.6f * input[at - loopDelay] : 0.0f;
        }
        const float free = within(shift, t) ? 1.0f : 0.0f;
        std::fill(in[2].begin(), in[2].end(), free);
        for (int v = 0; v < 6; v++) {
            std::fill(in[(size_t)(3 + 2 * v)].begin(), in[(size_t)(3 + 2 * v)].end(), voices[v].note);
            std::fill(in[(size_t)(4 + 2 * v)].begin(), in[(size_t)(4 + 2 * v)].end(), within(voices[v].spans, t) ? 1.0f : 0.0f);
        }
        *formant = t >= 18.0 ? 0.6f : 0.0f;
#if FOLLOW
        dubfx_poly_lead_shared_tracker(*leader, in[0].data(), n, free != 0.0f);
#else
        for (int i = 0; i < n; i++) leader->tick(in[0][(size_t)i]);
#endif
        float hz = leader->frequencyHz((float)sr);
        *extFreqDet = hz > 1500.0f ? 1500.0f : hz;
        stage->compute(n, ins, outs);
        for (int i = 0; i < n; i++)
            for (int c = 0; c < 4; c++) frame[(size_t)i * 4 + (size_t)c] = out[(size_t)c][(size_t)i];
        std::fwrite(frame.data(), sizeof(float), frame.size(), of);
    }
    std::fclose(of);
#if FOLLOW
    std::printf("blocks %zu followed %llu own %llu\n", blocks, (unsigned long long)dubfx_poly_bank.feed.followedBlocks, (unsigned long long)dubfx_poly_bank.feed.ownBlocks);
#else
    std::printf("blocks %zu followed 0 own %zu\n", blocks, blocks);
#endif
    return 0;
}

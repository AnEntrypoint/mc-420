#include "../../src/dsp/remembered_math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <math.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include "pitch_poly_ffi.h"

#define FAUSTFLOAT float
struct Meta { void declare(const char*, const char*) {} };
struct UI {
    void openTabBox(const char*) {}
    void openHorizontalBox(const char*) {}
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addButton(const char*, float*) {}
    void addCheckButton(const char*, float*) {}
    void addVerticalSlider(const char*, float*, float, float, float, float) {}
    void addHorizontalSlider(const char*, float*, float, float, float, float) {}
    void addNumEntry(const char*, float*, float, float, float, float) {}
    void addHorizontalBargraph(const char*, float*, float, float) {}
    void addVerticalBargraph(const char*, float*, float, float) {}
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
};
struct dsp { virtual ~dsp() {} };

namespace pre {
#ifdef REMEMBER
ALOOP_REMEMBER_FAUST_MATH
#endif
#include "loop_pre.cpp"
}
namespace post {
#ifdef REMEMBER
ALOOP_REMEMBER_FAUST_MATH
#endif
#include "loop_post.cpp"
}

template <class Dsp>
static uint64_t run(Dsp& d, int blocks, bool sound) {
    constexpr int kN = 64;
    std::vector<std::vector<float>> in(64, std::vector<float>(kN)), out(64, std::vector<float>(kN));
    std::vector<float*> ip, op;
    for (auto& v : in) ip.push_back(v.data());
    for (auto& v : out) op.push_back(v.data());
    uint64_t hash = 1469598103934665603ull;
    uint32_t noise = 1;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < kN; i++) {
            noise = noise * 1664525u + 1013904223u;
            in[0][(size_t)i] = sound ? 0.3f * (float)(int32_t)noise / 2147483648.0f : 0.0f;
        }
        d.compute(kN, ip.data(), op.data());
        for (int c = 0; c < d.getNumOutputs(); c++)
            for (float x : out[(size_t)c]) hash = (hash ^ aloop::floatBits(x)) * 1099511628211ull;
    }
    return hash;
}

int main(int argc, char** argv) {
    const int blocks = argc > 1 ? atoi(argv[1]) : 750;
    const bool sound = argc > 2 && std::string(argv[2]) == "sound";
    auto a = std::make_unique<pre::AloopPreDsp>();
    auto b = std::make_unique<post::AloopPostDsp>();
    a->init(48000);
    b->init(48000);
    printf("%016llx %016llx\n", (unsigned long long)run(*a, blocks, sound), (unsigned long long)run(*b, blocks, sound));
    return 0;
}

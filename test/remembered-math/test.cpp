#include "../../src/dsp/remembered_math.h"

#include <cstdio>
#include <random>

namespace plain {
float mix(float a, float b) { return std::tan(a) + std::sin(a) + std::cos(b) + std::exp(b) + std::log(a) + std::pow(a, b) + tanhf(a) + std::max<float>(a, b); }
}
namespace quick {
ALOOP_REMEMBER_FAUST_MATH
float mix(float a, float b) { return std::tan(a) + std::sin(a) + std::cos(b) + std::exp(b) + std::log(a) + std::pow(a, b) + tanhf(a) + std::max<float>(a, b); }
}

int main() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(0.01f, 3.0f);
    long wrong = 0;
    float a = 1.0f, b = -0.0f;
    for (long i = 0; i < 4000000; i++) {
        if (i % 3 == 0) a = u(rng);
        if (i % 5 == 0) b = i % 10 ? 0.0f : i % 20 ? -0.0f : u(rng);
        if (aloop::floatBits(plain::mix(a, b)) != aloop::floatBits(quick::mix(a, b))) wrong++;
        if (aloop::floatBits(aloop::remembered<sinf>(b)) != aloop::floatBits(sinf(b))) wrong++;
    }
    std::uniform_real_distribution<double> len(100.0, 3.0e6), pos(-1.2, 2.6);
    for (long i = 0; i < 4000000; i++) {
        const double l = (double)(float)len(rng), p = i % 1000 ? pos(rng) * l : (double)(i / 1000 % 4 - 1) * l;
        double r = std::fmod(p, l);
        if (r < 0.0) r += l;
        if (r != aloop::foldOnce(p, l)) wrong++;
    }
    printf("remembered-math: %ld of 12000000 results differ from libm and fmod: %s\n", wrong, wrong ? "FAIL" : "PASS");
    return wrong ? 1 : 0;
}

#ifndef ALOOP_BY_EAR_MATERIAL_H
#define ALOOP_BY_EAR_MATERIAL_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace by_ear {

using Sound = std::vector<float>;

inline constexpr double kRate = 48000.0, kBeat = kRate * 60.0 / 128.0;
inline constexpr int kN = 64, kBar = (int)(4 * kBeat);
inline uint32_t noiseState = 1;
inline double noise() { noiseState = noiseState * 1664525u + 1013904223u; return (double)(int32_t)noiseState / 2147483648.0; }
inline double saw(double cycles) { return 2.0 * (cycles - std::floor(cycles)) - 1.0; }

inline Sound lowPassed(Sound x, const std::function<double(int)>& hertz) {
    double a = 0.0, b = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        const double k = 1.0 - std::exp(-6.283185307 * hertz((int)i) / kRate);
        a += k * (x[i] - a);
        b += k * (a - b);
        x[i] = (float)b;
    }
    return x;
}

inline Sound pad() {
    Sound x((size_t)kBar);
    for (int i = 0; i < kBar; i++) for (const double hz : { 110.0, 164.81, 196.0, 261.63, 329.63 })
        for (const double off : { -0.004, 0.0, 0.0047 }) x[(size_t)i] += (float)(0.05 * saw(std::round(hz * (1.0 + off) * kBar / kRate) * i / kBar));
    return lowPassed(x, [](int i) { return 1400.0 + 500.0 * std::sin(6.283185307 * i / kBar); });
}

inline Sound bass() {
    Sound x((size_t)kBar);
    for (int i = 0; i < kBar; i++) x[(size_t)i] = (float)(0.75 * saw(std::round(55.0 * kBar / kRate) * i / kBar));
    return lowPassed(x, [](int i) { return 260.0 + 900.0 * std::exp(-std::fmod(i, kBeat / 4) / 1500.0); });
}

inline void strike(Sound& x, double beat, int kind, double level) {
    const int from = (int)(beat * kBeat);
    double last = 0.0;
    for (int i = 0; i < 14000; i++) {
        const double t = i / kRate, n = noise(), high = n - last;
        last = n;
        double y = 0.0;
        if (kind == 0) y = std::sin(6.283185307 * (48.0 * t + 5.5 * (1.0 - std::exp(-t * 38.0)))) * std::exp(-t * 9.0);
        if (kind == 1) y = 0.6 * n * std::exp(-t * 17.0) + 0.5 * std::sin(6.283185307 * 190.0 * t) * std::exp(-t * 24.0);
        if (kind == 2) y = 0.35 * high * std::exp(-t * 60.0);
        x[(size_t)((from + i) % kBar)] += (float)(level * y);
    }
}

inline Sound drumBreak() {
    Sound x((size_t)kBar);
    for (const double b : { 0.0, 0.5, 2.5, 2.75 }) strike(x, b, 0, 0.6);
    for (const double b : { 1.0, 3.0 }) strike(x, b, 1, 0.55);
    for (const double b : { 1.75, 2.25, 3.75 }) strike(x, b, 1, 0.16);
    for (int s = 0; s < 16; s++) strike(x, s / 4.0, 2, s % 2 ? 0.3 : 0.5);
    return x;
}

inline Sound fullLoop() {
    Sound x = pad(), low = bass(), drums = drumBreak();
    for (size_t i = 0; i < x.size(); i++) x[i] = 0.55f * x[i] + 0.5f * low[i] + 0.7f * drums[i];
    return x;
}

inline void save(const Sound& out, const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    const uint32_t bytes = (uint32_t)out.size() * 2, riff = 36 + bytes, sixteen = 16, rate = (uint32_t)kRate, perSecond = rate * 2;
    const uint16_t pcm = 1, mono = 1, frame = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&sixteen, 4, 1, f);
    std::fwrite(&pcm, 2, 1, f); std::fwrite(&mono, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&perSecond, 4, 1, f);
    std::fwrite(&frame, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
    double peak = 0.0;
    for (const float x : out) {
        peak = std::max(peak, (double)std::fabs(x));
        const int16_t s = (int16_t)std::lrint(std::fmax(-1.0, std::fmin(1.0, (double)x)) * 32767.0);
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
    std::printf("%s: %.1f s, peak %.2f\n", path.c_str(), (double)out.size() / kRate, peak);
}

}

#endif

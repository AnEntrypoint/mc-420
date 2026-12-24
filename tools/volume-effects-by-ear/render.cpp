#include "../../src/dsp/live_volume.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace aloop;
using Sound = std::vector<float>;

namespace {
constexpr double kRate = 48000.0, kBeat = kRate * 60.0 / 128.0;
constexpr int kN = 64, kBar = (int)(4 * kBeat);
constexpr const char* kNames[kVolumeEffects] = { "pump", "gate", "offbeat", "gallop", "tremolo", "shorten", "swell", "drops" };
uint32_t noiseState = 1;
double noise() { noiseState = noiseState * 1664525u + 1013904223u; return (double)(int32_t)noiseState / 2147483648.0; }
double saw(double cycles) { return 2.0 * (cycles - std::floor(cycles)) - 1.0; }

Sound lowPassed(Sound x, const std::function<double(int)>& hertz) {
    double a = 0.0, b = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        const double k = 1.0 - std::exp(-6.283185307 * hertz((int)i) / kRate);
        a += k * (x[i] - a);
        b += k * (a - b);
        x[i] = (float)b;
    }
    return x;
}

Sound pad() {
    Sound x((size_t)kBar);
    for (int i = 0; i < kBar; i++) for (const double hz : { 110.0, 164.81, 196.0, 261.63, 329.63 })
        for (const double off : { -0.004, 0.0, 0.0047 }) x[(size_t)i] += (float)(0.05 * saw(std::round(hz * (1.0 + off) * kBar / kRate) * i / kBar));
    return lowPassed(x, [](int i) { return 1400.0 + 500.0 * std::sin(6.283185307 * i / kBar); });
}

Sound bass() {
    Sound x((size_t)kBar);
    for (int i = 0; i < kBar; i++) x[(size_t)i] = (float)(0.75 * saw(std::round(55.0 * kBar / kRate) * i / kBar));
    return lowPassed(x, [](int i) { return 260.0 + 900.0 * std::exp(-std::fmod(i, kBeat / 4) / 1500.0); });
}

void strike(Sound& x, double beat, int kind, double level) {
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

Sound drumBreak() {
    Sound x((size_t)kBar);
    for (const double b : { 0.0, 0.5, 2.5, 2.75 }) strike(x, b, 0, 0.6);
    for (const double b : { 1.0, 3.0 }) strike(x, b, 1, 0.55);
    for (const double b : { 1.75, 2.25, 3.75 }) strike(x, b, 1, 0.16);
    for (int s = 0; s < 16; s++) strike(x, s / 4.0, 2, s % 2 ? 0.3 : 0.5);
    return x;
}

Sound fullLoop() {
    Sound x = pad(), low = bass(), drums = drumBreak();
    for (size_t i = 0; i < x.size(); i++) x[i] = 0.55f * x[i] + 0.5f * low[i] + 0.7f * drums[i];
    return x;
}

struct Player {
    VolumeEffects effects;
    LiveVolume live{ kN };
    Sound out;
    double at = 0.0;
    void amounts(const std::vector<float>& a) { for (int s = 0; s < kVolumeEffects; s++) effects.set(kLiveEffectsHost, s, a[(size_t)s]); }
    void play(const Sound& loop, int bars) {
        effects.switchLive(true);
        const double end = at + (double)bars * kBar;
        while (at < end) {
            at += kN;
            live.beat({ 4.0 * kBar, kBeat }, std::fmod(at - 1.0, 4.0 * kBar), kN);
            Sound take(kN), audience(kN), beside(kN, 0.0f);
            for (int i = 0; i < kN; i++) take[(size_t)i] = loop[(size_t)((int64_t)(at - kN + i) % kBar)];
            Sound cue = take;
            audience = take;
            live.shapeWhatIsHeard(effects, take.data(), cue.data(), audience.data(), beside.data(), kN);
            out.insert(out.end(), cue.begin(), cue.end());
        }
    }
    void save(const std::string& path) const {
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
};
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const std::string into = std::string(argv[1]) + "/volume-";
    const std::vector<Sound> sounds = { pad(), bass(), drumBreak(), fullLoop() };
    for (int s = 0; s < kVolumeEffects; s++) {
        Player p;
        for (const Sound& sound : sounds)
            for (const float amount : { 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f }) {
                std::vector<float> a(kVolumeEffects, 0.0f);
                a[(size_t)s] = amount;
                p.amounts(a);
                p.play(sound, 1);
            }
        p.save(into + kNames[s] + ".wav");
    }
    const struct { const char* name; int sound; std::vector<float> amounts; } mixtures[] = {
        { "mix-dub-techno", 0, { 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.4f, 0.0f, 0.6f } },
        { "mix-psytrance", 1, { 0.0f, 0.0f, 0.0f, 0.75f, 0.0f, 0.45f, 0.0f, 0.0f } },
        { "mix-techno", 3, { 0.55f, 0.35f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.35f } },
    };
    for (const auto& m : mixtures) {
        Player p;
        p.amounts(std::vector<float>(kVolumeEffects, 0.0f));
        p.play(sounds[(size_t)m.sound], 2);
        p.amounts(m.amounts);
        p.play(sounds[(size_t)m.sound], 4);
        p.save(into + m.name + ".wav");
    }
    return 0;
}

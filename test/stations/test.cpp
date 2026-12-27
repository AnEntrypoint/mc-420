#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "src/dsp/build_station.h"
#include "src/dsp/cloud_station.h"

namespace {

using namespace aloop;
using Sound = std::vector<float>;

constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kPi = 3.14159265358979323846;
constexpr float kLoudestAboveDry = 5.0f;
constexpr float kMostPeak = 2.0f;
constexpr float kClickCeilingDb = -36.0f;

int failures = 0;

void require(bool ok, const std::string& what) {
    if (ok) return;
    failures++;
    std::printf("FAIL\t%s\n", what.c_str());
}

double rmsOf(const Sound& x, size_t from, size_t to) {
    double sum = 0.0;
    to = std::min(to, x.size());
    for (size_t i = from; i < to; i++) sum += (double)x[i] * x[i];
    return to > from ? std::sqrt(sum / (double)(to - from)) : 0.0;
}
double peakOf(const Sound& x, size_t from, size_t to) {
    double p = 0.0;
    for (size_t i = from; i < std::min(to, x.size()); i++) p = std::max(p, (double)std::fabs(x[i]));
    return p;
}
double decibels(double v) { return 20.0 * std::log10(std::max(v, 1.0e-9)); }
bool finite(const Sound& x) { return std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); }); }

Sound highPassed(const Sound& x, double hz) {
    Sound y = x;
    for (int pass = 0; pass < 4; pass++) {
        const double pole = std::exp(-2.0 * kPi * hz / kRate);
        double low = 0.0;
        for (float& v : y) {
            low = v + pole * (low - v);
            v = (float)(v - low);
        }
    }
    return y;
}

struct Beat {
    double bpm;
    double barsPerSample() const { return bpm / 60.0 / kRate / 4.0; }
    double samplesPerBeat() const { return 60.0 * kRate / bpm; }
};

Sound drumLoop(double seconds, const Beat& beat) {
    Sound x((size_t)(seconds * kRate));
    StationNoise noise;
    double phase = 0.0;
    float low = 0.0f;
    for (size_t i = 0; i < x.size(); i++) {
        const double b = (double)i / beat.samplesPerBeat();
        const double kickAge = (b - std::floor(b)) * beat.samplesPerBeat() / kRate;
        phase += (48.0 + 180.0 * std::exp(-kickAge * 45.0)) / kRate;
        const double hatAt = b + 0.5;
        const double hatAge = (hatAt - std::floor(hatAt)) * beat.samplesPerBeat() / kRate;
        const float hiss = noise.bipolar();
        low += 0.5f * (hiss - low);
        const double bassAt = b * 4.0;
        const double bassAge = bassAt - std::floor(bassAt);
        const double bass = ((int)bassAt % 4 == 0 ? 0.0 : 0.16) * (2.0 * std::fmod((double)i * 55.0 / kRate, 1.0) - 1.0) * std::exp(-bassAge * 2.0);
        x[i] = (float)(0.45 * std::exp(-kickAge * 9.0) * std::sin(2.0 * kPi * phase) + 0.09 * std::exp(-hatAge * 30.0) * (hiss - low) + bass);
    }
    return x;
}

Sound tone(double seconds, double hz, float level) {
    Sound x((size_t)(seconds * kRate));
    for (size_t i = 0; i < x.size(); i++) x[i] = level * (float)std::sin(2.0 * kPi * hz * (double)i / kRate);
    return x;
}

using Moves = std::function<void(size_t, const std::function<void(const char*, float)>&)>;

Sound throughBuild(const Sound& dry, const Beat& beat, const Moves& moves) {
    auto station = std::make_unique<BuildStation>();
    station->init(kRate, kBlock);
    const auto set = [&](const char* name, float v) {
        float* cell = station->controlCell(name);
        if (!cell) { std::printf("no control %s\n", name); std::exit(2); }
        *cell = v;
    };
    Sound out = dry;
    double bar = 0.0;
    for (size_t at = 0; at + kBlock <= out.size(); at += kBlock) {
        moves(at, set);
        const double next = std::fmod(bar + beat.barsPerSample() * kBlock, 1.0);
        station->setGatePhases(bar, next);
        station->process(out.data() + at, kBlock);
        bar = next;
    }
    return out;
}

Sound throughCloud(const Sound& loop, const Sound& live, const Moves& moves) {
    auto station = std::make_unique<CloudStation>();
    station->init(kRate, kBlock);
    const auto set = [&](const char* name, float v) {
        float* cell = station->controlCell(name);
        if (!cell) { std::printf("no control %s\n", name); std::exit(2); }
        *cell = v;
    };
    Sound out(loop.size(), 0.0f);
    float previousLoop[kBlock] = {};
    for (size_t at = 0; at + kBlock <= out.size(); at += kBlock) {
        moves(at, set);
        float in[kBlock], loops[kBlock];
        for (int i = 0; i < kBlock; i++) {
            in[i] = at + (size_t)i < live.size() ? live[at + (size_t)i] : 0.0f;
            loops[i] = loop[at + (size_t)i];
        }
        station->process(in, previousLoop, kBlock);
        std::memcpy(previousLoop, loops, sizeof loops);
        station->duckLoops(loops, kBlock);
        for (int i = 0; i < kBlock; i++) out[at + (size_t)i] = in[i] + loops[i];
    }
    return out;
}

struct Swept { const char* name; const char* with; float withValue; float base; };

constexpr Swept kBuildSweeps[] = {
    { "build/reverb", nullptr, 0.0f, 0.0f }, { "build/roll", nullptr, 0.0f, 0.0f }, { "build/time", "build/roll", 1.0f, 0.357f },
    { "build/drive", nullptr, 0.0f, 0.0f },
    { "build/gate", nullptr, 0.0f, 0.0f }, { "build/pump", nullptr, 0.0f, 0.0f }, { "build/tail", "build/reverb", 0.7f, 0.4f },
    { "build/rise", "build/roll", 1.0f, 0.0f }, { "build/gaterate", "build/gate", 1.0f, 0.5f }, { "build/noise", nullptr, 0.0f, 0.0f },
    { "build/tone", "build/drive", 0.6f, 0.5f }, { "build/gateshape", "build/gate", 1.0f, 0.5f }, { "build/pumpshape", "build/pump", 1.0f, 0.5f },
};
constexpr Swept kCloudSweeps[] = {
    { "cloud/blend", nullptr, 0.0f, 0.0f }, { "cloud/time", "cloud/blend", 1.0f, 0.65f }, { "cloud/scatter", "cloud/blend", 1.0f, 0.3f }, { "cloud/pitch", "cloud/blend", 1.0f, 0.5f },
    { "cloud/shimmer", "cloud/blend", 1.0f, 0.0f }, { "cloud/feed", "cloud/blend", 1.0f, 0.0f }, { "cloud/density", "cloud/blend", 1.0f, 0.5f },
    { "cloud/reverse", "cloud/blend", 1.0f, 0.0f }, { "cloud/spray", "cloud/blend", 1.0f, 0.1f }, { "cloud/scale", "cloud/shimmer", 1.0f, 0.0f },
};

constexpr double kLead = 2.0, kSteps = 11, kStep = 2.0;

void sweepDials(const char* station, const Swept* sweeps, int count, bool cloud) {
    const Beat beat{ 120.0 };
    const Sound dry = drumLoop(kLead + kSteps * kStep, beat);
    const double dryRms = rmsOf(dry, 0, dry.size());
    for (int s = 0; s < count; s++) {
        const Swept& w = sweeps[s];
        const Moves moves = [&](size_t at, const auto& set) {
            const double t = (double)at / kRate - kLead;
            if (cloud && t >= 0.0) set("cloud/blend", 1.0f);
            if (w.with && t >= 0.0) set(w.with, w.withValue);
            if (t >= 0.0) set(w.name, (float)(std::min(kSteps - 1.0, std::floor(t / kStep)) / (kSteps - 1.0)));
        };
        const Sound out = cloud ? throughCloud(dry, Sound(), moves) : throughBuild(dry, beat, moves);
        require(finite(out), std::string(w.name) + " not finite");
        std::printf("%s\t%-16s", station, w.name);
        double least = 1.0e9, most = -1.0e9;
        for (int k = 0; k < (int)kSteps; k++) {
            const size_t from = (size_t)((kLead + k * kStep) * kRate);
            const double level = decibels(rmsOf(out, from, from + (size_t)(kStep * kRate)) / dryRms);
            least = std::min(least, level);
            most = std::max(most, level);
            std::printf("\t%.1f", level);
        }
        const double peak = peakOf(out, 0, out.size());
        std::printf("\tpeak %.2f\n", peak);
        require(most <= kLoudestAboveDry, std::string(w.name) + " louder than dry by " + std::to_string(most) + " dB");
        require(peak <= kMostPeak, std::string(w.name) + " peak " + std::to_string(peak));
    }
}

void listenForClicks(const char* station, const Swept* sweeps, int count, bool cloud) {
    const Beat beat{ 126.0 };
    const Sound dry = tone(8.0, 100.0, 0.4f);
    for (int s = 0; s < count; s++) {
        const Swept& w = sweeps[s];
        if (!std::strcmp(w.name, "build/drive") || !std::strcmp(w.name, "build/tone") || !std::strcmp(w.name, "build/noise")) continue;
        const Moves moves = [&](size_t at, const auto& set) {
            const double t = (double)at / kRate - 2.5;
            if (cloud && t >= 0.0) set("cloud/blend", 1.0f);
            if (w.with && t >= 0.0) set(w.with, w.withValue);
            if (t < 1.0) return;
            const int step = (int)((t - 1.0) / 0.37);
            set(w.name, t > 4.5 ? w.base : (step & 1) ? 0.0f : 1.0f);
        };
        const Sound out = cloud ? throughCloud(dry, Sound(), moves) : throughBuild(dry, beat, moves);
        const double click = decibels(peakOf(highPassed(out, 5000.0), kRate / 2, out.size()) / 0.4);
        std::printf("%s\t%-16s\tclick %.1f dB\n", station, w.name, click);
        require(click <= kClickCeilingDb, std::string(w.name) + " clicks at " + std::to_string(click) + " dB");
    }
}

void restIsUntouched() {
    const Beat beat{ 124.0 };
    const Sound dry = drumLoop(6.0, beat);
    require(throughBuild(dry, beat, [](size_t, const auto&) {}) == dry, "BUILD at rest changes the sound");
    require(throughCloud(dry, Sound(), [](size_t, const auto&) {}) == dry, "CLOUD at rest changes the sound");
    const auto dropAfter = [](std::initializer_list<const char*> names) {
        const std::vector<const char*> dials(names);
        return [dials](size_t at, const auto& set) {
            const double t = (double)at / kRate;
            for (const char* d : dials) set(d, t >= 1.0 && t < 3.0 ? 0.8f : 0.0f);
        };
    };
    const Sound dropped = throughBuild(dry, beat, dropAfter({ "build/roll", "build/drive", "build/gate", "build/pump", "build/noise" }));
    double worst = 0.0;
    for (size_t i = (size_t)(3.06 * kRate); i < dry.size(); i++) worst = std::max(worst, (double)std::fabs(dropped[i] - dry[i]));
    std::printf("drop\tBUILD\tdiffers by %.1f dBFS from 60 ms after the drop\n", decibels(worst));
    require(worst < 1.0e-4, "BUILD is not clean 60 ms after the drop");
    const Sound cleared = throughCloud(dry, Sound(), dropAfter({ "cloud/blend" }));
    worst = 0.0;
    for (size_t i = (size_t)(3.12 * kRate); i < dry.size() - kBlock; i++) worst = std::max(worst, (double)std::fabs(cleared[i] - dry[i]));
    std::printf("drop\tCLOUD\tdiffers by %.1f dBFS from 120 ms after the drop\n", decibels(worst));
    require(worst < 1.0e-4, "CLOUD is not clean 120 ms after the drop");
}

void buildEntersAndLeavesWithoutAStep() {
    const Beat beat{ 120.0 };
    const Sound dry = tone(3.0, 100.0, 0.4f);
    for (const char* name : { "build/drive", "build/noise", "build/reverb" }) {
        const Sound out = throughBuild(dry, beat, [name](size_t at, const auto& set) {
            const double t = (double)at / kRate;
            set(name, t >= 1.0 && t < 2.0 ? 0.5f : 0.0f);
        });
        const size_t on = ((size_t)kRate + kBlock - 1) / kBlock * kBlock;
        const size_t off = ((size_t)(2 * kRate) + kBlock - 1) / kBlock * kBlock;
        double first = 0.0, steady = 0.0, leaving = 0.0;
        for (size_t i = on; i < on + 8; i++) first = std::max(first, (double)std::fabs(out[i] - dry[i]));
        const auto moved = [&](size_t i) { return (double)std::fabs((out[i] - dry[i]) - (out[i - 1] - dry[i - 1])); };
        for (size_t i = off - (size_t)(0.2 * kRate); i < off; i++) steady = std::max(steady, moved(i));
        for (size_t i = off; i < off + (size_t)(0.2 * kRate); i++) leaving = std::max(leaving, moved(i));
        std::printf("step\t%-16s\tfirst samples %.4f\tleaving %.4f\tsteady %.4f\n", name, first, leaving, steady);
        require(first < 0.005, std::string(name) + " enters with a step of " + std::to_string(first));
        if (std::strcmp(name, "build/noise"))
            require(leaving < 1.5 * steady + 0.002, std::string(name) + " leaves with a step of " + std::to_string(leaving));
    }
}

void repeatsStayOnTheBeat() {
    for (double bpm : { 88.0, 120.0, 145.0, 174.0 }) {
        const Beat beat{ bpm };
        Sound dry((size_t)(32.0 * beat.samplesPerBeat()));
        for (size_t i = 0; i < dry.size(); i++) {
            const double b = (double)i / beat.samplesPerBeat();
            const double age = (b - std::floor(b)) * beat.samplesPerBeat() / kRate;
            dry[i] = (float)(0.8 * std::exp(-age * 400.0) * std::sin(2.0 * kPi * 900.0 * age));
        }
        for (int choice = 0; choice < kBuildSlices; choice++) {
            const float dial = ((float)choice + 0.5f) / (float)kBuildSlices;
            const Sound out = throughBuild(dry, beat, [&](size_t, const auto& set) { set("build/time", dial); set("build/roll", 1.0f); });
            const double slice = (double)kBuildSliceBeats[choice] * beat.samplesPerBeat();
            double worst = 0.0;
            int found = 0;
            size_t quietSince = 0;
            for (size_t i = (size_t)(8.0 * beat.samplesPerBeat()); i < out.size(); i++) {
                if (std::fabs(out[i]) < 0.05f) continue;
                if (i - quietSince > 700) {
                    const double grid = std::min(slice, beat.samplesPerBeat());
                    const double off = std::remainder((double)i, grid);
                    worst = std::max(worst, std::fabs(off));
                    found++;
                }
                quietSince = i;
            }
            const int due = (int)(24.0 * beat.samplesPerBeat() / std::min(slice, beat.samplesPerBeat()));
            std::printf("roll\t%.0f bpm\tslice %.3f\t%d onsets of %d\tworst %.1f samples off\n", bpm, (double)kBuildSliceBeats[choice], found, due, worst);
            require(worst <= 72.0, "a repeat is off the beat");
            require(std::abs(found - due) <= 2, "repeats are missing or doubled");
        }
    }
}

void everythingAtOnce() {
    const Beat beat{ 138.0 };
    StationNoise dice;
    const Sound dry = drumLoop(60.0, beat);
    std::vector<std::pair<const char*, float>> build, cloud;
    for (const auto& c : kBuildControlTable) build.push_back({ c.name, c.base });
    for (const auto& c : kCloudControlTable) cloud.push_back({ c.name, c.base });
    const auto shaken = [&](auto& dials) {
        return [&](size_t at, const auto& set) {
            if (at / kBlock % 40 == 0) dials[(size_t)(dice.unipolar() * 0.999f * (float)dials.size())].second = dice.unipolar();
            for (const auto& d : dials) set(d.first, d.second);
        };
    };
    const Sound a = throughBuild(dry, beat, shaken(build));
    const Sound b = throughCloud(dry, dry, shaken(cloud));
    std::printf("shaken\tBUILD peak %.2f rms %.1f dB\tCLOUD peak %.2f rms %.1f dB\n", peakOf(a, 0, a.size()), decibels(rmsOf(a, 0, a.size()) / rmsOf(dry, 0, dry.size())),
                peakOf(b, 0, b.size()), decibels(rmsOf(b, 0, b.size()) / rmsOf(dry, 0, dry.size())));
    require(finite(a) && finite(b), "not finite when shaken");
    require(peakOf(a, 0, a.size()) < 3.0 && peakOf(b, 0, b.size()) < 3.0, "peak when shaken");
}

void tailsEnd() {
    const Beat beat{ 120.0 };
    Sound dry = drumLoop(2.0, beat);
    dry.resize((size_t)(40.0 * kRate), 0.0f);
    const Sound out = throughBuild(dry, beat, [](size_t at, const auto& set) {
        set("build/tail", 1.0f);
        set("build/reverb", at < 2 * kRate ? 1.0f : 0.0f);
    });
    const double early = decibels(rmsOf(out, 3 * kRate, 4 * kRate)), late = decibels(rmsOf(out, 38 * kRate, 39 * kRate));
    std::printf("tail\tlongest\t%.1f dBFS at 3 s, %.1f dBFS at 38 s\n", early, late);
    require(late < early - 60.0, "the longest tail does not die away");
}

}

int main() {
    restIsUntouched();
    buildEntersAndLeavesWithoutAStep();
    sweepDials("BUILD", kBuildSweeps, (int)(sizeof kBuildSweeps / sizeof kBuildSweeps[0]), false);
    sweepDials("CLOUD", kCloudSweeps, (int)(sizeof kCloudSweeps / sizeof kCloudSweeps[0]), true);
    listenForClicks("BUILD", kBuildSweeps, (int)(sizeof kBuildSweeps / sizeof kBuildSweeps[0]), false);
    listenForClicks("CLOUD", kCloudSweeps, (int)(sizeof kCloudSweeps / sizeof kCloudSweeps[0]), true);
    repeatsStayOnTheBeat();
    tailsEnd();
    everythingAtOnce();
    std::printf("stations: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

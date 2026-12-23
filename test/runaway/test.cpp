#include "cloud_station.h"
#include "mix_controls.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kTurn = 6.283185307179586;
constexpr int kFiveMinutes = 300;
constexpr int kHalfAnHour = 1800;
constexpr int kWindows = 10;
constexpr int kInputStopsSeconds = 10;
constexpr double kLoudestPeak = 4.0;
constexpr double kMostRiseDb = 3.0;
constexpr double kMostRiseOnceSettledDb = 1.0;
constexpr double kStillRingingDb = -30.0;
constexpr double kMostOffset = 0.02;

struct Case {
    std::string name;
    double bpm = 130.0;
    double bpmAtTheEnd = 130.0;
    double beats = 0.75;
    double seconds = -1.0;
    int heldSeconds = kFiveMinutes;
    bool shimmer = false;
    bool scatter = false;
    bool tapeStop = false;
    bool throwsToo = false;
    bool plays = true;
};

struct Result {
    double peak = 0.0;
    double rmsDb[kWindows] = {};
    double offset = 0.0;
    bool finite = true;

    double loudestDb(int from, int to) const { return *std::max_element(rmsDb + from, rmsDb + to); }
    double rise() const { return loudestDb(2, kWindows) - rmsDb[1]; }
    double riseOnceSettled() const { return loudestDb(6, kWindows) - loudestDb(4, 6); }
};

double decibels(double v) { return 20.0 * std::log10(std::max(v, 1.0e-10)); }

class Player {
public:
    float next(double samplesPerBeat) {
        m_beat += 1.0 / samplesPerBeat;
        const double sinceKick = std::fmod(m_beat, 1.0) * samplesPerBeat;
        const double sinceChord = std::fmod(m_beat + 0.5, 1.0) * samplesPerBeat;
        const double kick = 0.5 * std::exp(-sinceKick / 7000.0) * std::sin(kTurn * 52.0 * sinceKick / kRate);
        double chord = 0.0;
        for (int v = 0; v < 3; v++) {
            m_saw[v] = std::fmod(m_saw[v] + kNotes[v] / kRate, 1.0);
            chord += 2.0 * m_saw[v] - 1.0;
        }
        return (float)(kick + 0.12 * chord * std::exp(-sinceChord / 5000.0));
    }

private:
    static constexpr double kNotes[3] = { 220.0, 261.63, 329.63 };
    double m_beat = 0.0;
    double m_saw[3] = {};
};

Result held(const Case& c) {
    auto cloud = std::make_unique<aloop::CloudStation>();
    auto swirl = std::make_unique<aloop::Swirl>();
    auto space = std::make_unique<aloop::DubSpace>();
    auto punch = std::make_unique<aloop::MixPunch>();
    cloud->init(kRate, kBlock);
    swirl->init(kRate, kBlock);
    space->init(kRate, kBlock);
    punch->init(kRate, kBlock);
    if (c.shimmer || c.scatter) {
        *cloud->controlCell("cloud/blend") = 0.8f;
        *cloud->controlCell("cloud/feed") = 0.6f;
        *cloud->controlCell("cloud/shimmer") = c.shimmer ? 1.0f : 0.0f;
        *cloud->controlCell("cloud/scatter") = c.scatter ? 1.0f : 0.3f;
    }
    aloop::MixDials dials;
    dials.space.delay = 1.0f;
    dials.space.feedback = 1.0f;
    if (c.throwsToo) dials.space.throwDelay = dials.space.throwTail = 1.0f;

    Player player;
    Result r;
    const long blocks = (long)c.heldSeconds * kRate / kBlock, perWindow = blocks / kWindows;
    double sum = 0.0, mean = 0.0, beat = 0.0;
    for (long b = 0; b < blocks; b++) {
        const double bpm = c.bpm + (c.bpmAtTheEnd - c.bpm) * (double)b / (double)blocks;
        const double samplesPerBeat = kRate * 60.0 / bpm;
        dials.space.time = (float)(c.seconds >= 0.0 ? c.seconds : c.beats * 60.0 / bpm);
        beat += kBlock / samplesPerBeat;
        dials.punch.tapeStop = c.tapeStop && std::fmod(beat, 16.0) >= 14.0 ? 1.0f : 0.0f;
        float live[kBlock], loops[kBlock] = {}, out[kBlock];
        const bool plays = c.plays || b < (long)kInputStopsSeconds * kRate / kBlock;
        for (float& v : live) v = plays ? player.next(samplesPerBeat) : 0.0f;
        cloud->process(live, loops, kBlock);
        swirl->process(dials.swirl, dials.modRate, samplesPerBeat, live, kBlock);
        space->process(live, out, kBlock, dials.space);
        punch->process(out, kBlock, dials.punch, samplesPerBeat);
        for (const float v : out) {
            r.finite = r.finite && std::isfinite(v);
            r.peak = std::max(r.peak, (double)std::fabs(v));
            sum += (double)v * v;
            mean += v;
        }
        if ((b + 1) % perWindow == 0) {
            r.rmsDb[(b + 1) / perWindow - 1] = decibels(std::sqrt(sum / (double)(perWindow * kBlock)));
            r.offset = std::fabs(mean) / (double)(perWindow * kBlock);
            sum = mean = 0.0;
        }
    }
    return r;
}

std::vector<Case> everyCase() {
    std::vector<Case> all;
    const double notes[] = { 0.25, 0.5, 0.75, 1.0 };
    for (const bool plays : { true, false }) {
        const std::string who = plays ? "playing on" : "left alone after 10 s";
        const auto add = [&](Case c, const std::string& what) {
            c.plays = plays;
            c.name = what + ", " + who;
            all.push_back(c);
        };
        int turn = 0;
        for (int bpm = 60; bpm <= 200; bpm += 10) {
            const auto at = [&](const char* what, auto change) {
                Case c;
                c.bpm = c.bpmAtTheEnd = bpm;
                c.beats = notes[turn++ % 4];
                change(c);
                char name[96];
                std::snprintf(name, sizeof name, "%d bpm, %.2f beat, %s", bpm, c.beats, what);
                add(c, name);
            };
            at("the echo alone", [](Case&) {});
            at("SHIMMER", [](Case& c) { c.shimmer = true; });
            at("SCATTER", [](Case& c) { c.scatter = true; });
            at("tape stop", [](Case& c) { c.tapeStop = true; });
            at("all three and a held throw", [](Case& c) { c.shimmer = c.scatter = c.tapeStop = c.throwsToo = true; });
        }
        for (const double seconds : { 0.0, 0.002, 0.02, 0.1, 0.5, 1.0 }) {
            Case c;
            c.seconds = seconds;
            add(c, "TIME at " + std::to_string(seconds).substr(0, 5) + " s");
        }
        Case swept;
        swept.bpm = 60.0;
        swept.bpmAtTheEnd = 200.0;
        swept.shimmer = swept.scatter = swept.tapeStop = swept.throwsToo = true;
        add(swept, "60 to 200 bpm in one go, all three and a held throw");
        Case longEcho;
        longEcho.bpm = longEcho.bpmAtTheEnd = 70.0;
        longEcho.beats = 0.5;
        longEcho.heldSeconds = kHalfAnHour;
        add(longEcho, "half an hour, 70 bpm, 0.50 beat, the echo alone");
        Case longAll = longEcho;
        longAll.bpm = longAll.bpmAtTheEnd = 80.0;
        longAll.beats = 0.75;
        longAll.shimmer = longAll.scatter = longAll.tapeStop = longAll.throwsToo = true;
        add(longAll, "half an hour, 80 bpm, 0.75 beat, all three and a held throw");
    }
    return all;
}

}

int main() {
    const std::vector<Case> cases = everyCase();
    std::vector<Result> results(cases.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> workers;
    for (unsigned w = 0; w < std::max(1u, std::thread::hardware_concurrency()); w++)
        workers.emplace_back([&] { for (size_t k; (k = next.fetch_add(1)) < cases.size();) results[k] = held(cases[k]); });
    for (std::thread& t : workers) t.join();

    int failures = 0;
    double highestPeak = 0.0, mostRise = -200.0, mostLateRise = -200.0, quietestEnd = 200.0, mostOffset = 0.0;
    std::printf("result\tpeak\trise after the first fifth\trise in the last two fifths\tlast RMS\toffset\tFEEDBACK 110 %% held for five minutes or longer\n");
    for (size_t k = 0; k < cases.size(); k++) {
        const Result& r = results[k];
        const double rise = r.rise(), lateRise = r.riseOnceSettled(), end = r.rmsDb[kWindows - 1];
        const bool ok = r.finite && r.peak <= kLoudestPeak && rise <= kMostRiseDb && lateRise <= kMostRiseOnceSettledDb && end >= kStillRingingDb && r.offset <= kMostOffset;
        if (!ok) failures++;
        highestPeak = std::max(highestPeak, r.peak);
        mostRise = std::max(mostRise, rise);
        mostLateRise = std::max(mostLateRise, lateRise);
        quietestEnd = std::min(quietestEnd, end);
        mostOffset = std::max(mostOffset, r.offset);
        std::printf("%s\t%.3f\t%.2f\t%.2f\t%.2f\t%.4f\t%s\n", ok ? "ok" : "FAIL", r.peak, rise, lateRise, end, r.offset, cases[k].name.c_str());
    }
    std::printf("runaway: %s, %zu cases, highest peak %.3f, most rise after the first fifth %.2f dB, in the last two fifths %.2f dB, quietest end %.2f dBFS, largest offset %.4f\n",
                failures ? "FAIL" : "PASS", cases.size(), highestPeak, mostRise, mostLateRise, quietestEnd, mostOffset);
    return failures ? 1 : 0;
}

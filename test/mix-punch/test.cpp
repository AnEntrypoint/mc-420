#include "mix_punch.h"
#include "source_cut.h"
#include "swirl.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

using Sound = std::vector<float>;
constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kSharpest = 0.0081;
constexpr double kBeat = 24000.0;
int failures = 0;

void report(const std::string& what, double value, double limit, bool below) {
    const bool ok = below ? value <= limit : value >= limit;
    if (!ok) failures++;
    std::printf("%s\t%s\t%.6g\t%s %.6g\n", ok ? "ok" : "FAIL", what.c_str(), value, below ? "at most" : "at least", limit);
}

double decibels(double v) { return 20.0 * std::log10(std::max(v, 1.0e-12)); }
size_t frameAt(double seconds) { return (size_t)(seconds * kRate); }
size_t blockAt(double seconds) { return (size_t)(seconds * kRate / kBlock); }

Sound tone(double seconds, double hz, float level = 0.4f) {
    Sound x((size_t)(seconds * kRate / kBlock) * kBlock);
    for (size_t i = 0; i < x.size(); i++) x[i] = level * (float)std::sin(6.283185307179586 * hz * (double)i / kRate);
    return x;
}

double rms(const Sound& x, double from, double to) {
    double sum = 0.0;
    const size_t a = frameAt(from), b = std::min(x.size(), frameAt(to));
    for (size_t i = a; i < b; i++) sum += (double)x[i] * x[i];
    return std::sqrt(sum / (double)(b - a));
}

double sharpestEdge(const Sound& y) {
    double worst = 0.0;
    for (size_t i = 2; i < y.size(); i++) worst = std::max(worst, (double)std::fabs(y[i] - 2.0f * y[i - 1] + y[i - 2]));
    return worst;
}

using Punch = std::function<void(size_t, aloop::MixPunchDials&)>;
Sound punched(Sound x, const Punch& move) {
    aloop::MixPunch punch;
    punch.init(kRate, kBlock);
    aloop::MixPunchDials d;
    for (size_t b = 0; b * kBlock < x.size(); b++) {
        move(b, d);
        punch.process(x.data() + b * kBlock, kBlock, d, kBeat);
    }
    return x;
}

using Turn = std::function<float(size_t)>;
Sound swirled(Sound x, const Turn& dial) {
    aloop::Swirl swirl;
    swirl.init(kRate, kBlock);
    for (size_t b = 0; b * kBlock < x.size(); b++) swirl.process(dial(b), aloop::kSwirlRateBase, kBeat, x.data() + b * kBlock, kBlock);
    return x;
}

double levelAt(double hz, const Punch& move, double from, double to) {
    const Sound x = tone(6.0, hz);
    return decibels(rms(punched(x, move), from, to) / rms(x, from, to));
}

bool every(size_t b, size_t blocks) { return (b / blocks) % 2 == 1; }

}

int main() {
    const Sound bass = tone(8.0, 110.0);
    report("at rest every sample is the same, samples changed", (double)!(punched(bass, [](size_t, aloop::MixPunchDials&) {}) == bass), 0.0, true);
    report("the swirl at rest changes nothing, samples changed", (double)!(swirled(bass, [](size_t) { return 0.5f; }) == bass), 0.0, true);

    const auto filterAt = [](float v) { return [v](size_t, aloop::MixPunchDials& d) { d.filter = v; }; };
    report("ALL FILTER fully back: 100 Hz stays, dB", levelAt(80.0, filterAt(0.0f), 1.0, 4.0), -4.0, false);
    report("ALL FILTER fully back: 1 kHz goes, dB", levelAt(1000.0, filterAt(0.0f), 1.0, 4.0), -50.0, true);
    report("ALL FILTER fully forward: 6 kHz stays, dB", levelAt(6000.0, filterAt(1.0f), 1.0, 4.0), -4.0, false);
    report("ALL FILTER fully forward: 200 Hz goes, dB", levelAt(200.0, filterAt(1.0f), 1.0, 4.0), -60.0, true);

    const Punch lowCut = [](size_t, aloop::MixPunchDials& d) { d.lowCut = 1.0f; };
    report("low cut: 50 Hz goes, dB", levelAt(50.0, lowCut, 1.0, 4.0), -40.0, true);
    report("low cut: 1 kHz stays, dB", levelAt(1000.0, lowCut, 1.0, 4.0), -0.5, false);

    const Punch sweep = [](size_t b, aloop::MixPunchDials& d) { d.sweep = b >= blockAt(1.0) ? 1.0f : 0.0f; };
    report("sweep: 1 kHz still there after a quarter of the bar, dB", levelAt(1000.0, sweep, 1.4, 1.5), -1.0, false);
    report("sweep: 1 kHz gone when the bar is over, dB", levelAt(1000.0, sweep, 3.05, 4.0), -45.0, true);

    const Punch tape = [](size_t b, aloop::MixPunchDials& d) { d.tapeStop = b >= blockAt(1.0) && b < blockAt(3.0) ? 1.0f : 0.0f; };
    const Sound stopped = punched(bass, tape);
    report("tape stop: silent one beat after the press, dBFS", decibels(rms(stopped, 1.52, 2.9)), -90.0, true);
    report("tape stop: still heard in the middle of the beat, dBFS", decibels(rms(stopped, 1.2, 1.3)), -14.0, false);
    bool live = true;
    for (size_t i = frameAt(3.0) + 400; i < stopped.size(); i++) live = live && stopped[i] == bass[i];
    report("tape stop: let go, the music is there again bit for bit, faults", live ? 0.0 : 1.0, 0.0, true);

    struct Move { const char* what; Punch move; };
    for (const Move& m : { Move{ "ALL FILTER from end to end", [](size_t b, aloop::MixPunchDials& d) { d.filter = every(b, 500) ? 1.0f : 0.0f; } },
                           Move{ "ALL FILTER forward and open", [](size_t b, aloop::MixPunchDials& d) { d.filter = every(b, 500) ? 1.0f : 0.5f; } },
                           Move{ "ALL FILTER back and open", [](size_t b, aloop::MixPunchDials& d) { d.filter = every(b, 500) ? 0.0f : 0.5f; } },
                           Move{ "low cut", [](size_t b, aloop::MixPunchDials& d) { d.lowCut = every(b, 500) ? 1.0f : 0.0f; } },
                           Move{ "sweep", [](size_t b, aloop::MixPunchDials& d) { d.sweep = every(b, 900) ? 1.0f : 0.0f; } },
                           Move{ "tape stop", [](size_t b, aloop::MixPunchDials& d) { d.tapeStop = every(b, 230) ? 1.0f : 0.0f; } } })
        report(std::string("no click: ") + m.what + ", sharpest edge", sharpestEdge(punched(bass, m.move)), kSharpest, true);
    report("no click: phaser and flanger, sharpest edge", sharpestEdge(swirled(bass, [](size_t b) { return every(b, 500) ? 1.0f : 0.0f; })), kSharpest, true);
    report("no click: flanger on and off, sharpest edge", sharpestEdge(swirled(bass, [](size_t b) { return every(b, 500) ? 1.0f : 0.5f; })), kSharpest, true);

    aloop::StationNoise random;
    Sound noise((size_t)(400 * kBlock * 8));
    for (float& v : noise) v = 0.4f * random.bipolar();
    for (const float dial : { 0.0f, 1.0f }) {
        const Sound y = swirled(noise, [dial](size_t) { return dial; });
        double apart = 0.0, peak = 0.0;
        for (size_t i = 0; i < y.size(); i++) {
            apart += std::pow((double)y[i] - noise[i], 2.0);
            peak = std::max(peak, (double)std::fabs(y[i]));
        }
        report(dial > 0.5f ? "flanger is heard, dBFS apart" : "phaser is heard, dBFS apart", decibels(std::sqrt(apart / (double)y.size())), -26.0, false);
        report(dial > 0.5f ? "flanger stays in level, peak" : "phaser stays in level, peak", peak, 1.2, true);
    }
    aloop::SourceCut cut;
    cut.init(kRate, kBlock);
    const Sound looped = tone(4.0, 220.0), played = tone(4.0, 110.0);
    Sound heard, taken, resampled;
    for (size_t b = 0; b * kBlock < played.size(); b++) {
        const size_t at = b * kBlock;
        Sound l(played.begin() + (long)at, played.begin() + (long)(at + kBlock)), p(looped.begin() + (long)at, looped.begin() + (long)(at + kBlock)), h(kBlock);
        cut.cutBeforeTheSends(b >= blockAt(1.0) && b < blockAt(2.0), l.data(), p.data(), h.data(), kBlock);
        for (int i = 0; i < kBlock; i++) heard.push_back(l[(size_t)i] + p[(size_t)i]);
        cut.giveBackToTheTake(l.data(), kBlock);
        cut.giveBackToTheResample(p.data(), kBlock);
        taken.insert(taken.end(), l.begin(), l.end());
        resampled.insert(resampled.end(), p.begin(), p.end());
    }
    double takeOff = 0.0, besideTheCut = 0.0;
    for (size_t i = 0; i < taken.size(); i++) {
        takeOff = std::max(takeOff, (double)std::fabs(taken[i] - played[i]));
        if (i < frameAt(0.99) || i > frameAt(2.02)) besideTheCut = std::max(besideTheCut, (double)std::fabs(heard[i] - (played[i] + looped[i])));
    }
    report("cut: silent 10 ms after the press, dBFS", decibels(rms(heard, 1.01, 1.99)), -200.0, true);
    report("cut: before and after it every sample is the same, largest difference", besideTheCut, 0.0, true);
    report("cut: a take records what was played, largest difference dBFS", decibels(takeOff), -120.0, true);
    report("cut: a resample keeps the looped, samples changed", (double)!(resampled == looped), 0.0, true);
    report("no click: cut, sharpest edge", sharpestEdge(heard), kSharpest, true);

    std::printf("mix-punch: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

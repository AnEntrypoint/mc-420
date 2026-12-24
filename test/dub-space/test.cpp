#include "dub_space.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

using Sound = std::vector<float>;
constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kSharpest = 0.0081;
int failures = 0;

void report(const std::string& what, double value, double limit, bool below) {
    const bool ok = below ? value <= limit : value >= limit;
    if (!ok) failures++;
    std::printf("%s\t%s\t%.6g\t%s %.6g\n", ok ? "ok" : "FAIL", what.c_str(), value, below ? "at most" : "at least", limit);
}

double decibels(double v) { return 20.0 * std::log10(std::max(v, 1.0e-12)); }

double peakOf(const Sound& x, size_t from, size_t to) {
    double p = 0.0;
    for (size_t i = from; i < std::min(to, x.size()); i++) p = std::max(p, (double)std::fabs(x[i]));
    return p;
}

Sound tone(double seconds, double hz, float level) {
    Sound x((size_t)(seconds * kRate / kBlock) * kBlock);
    for (size_t i = 0; i < x.size(); i++) x[i] = level * (float)std::sin(6.283185307179586 * hz * (double)i / kRate);
    return x;
}

Sound hits(double seconds, double everySeconds) {
    Sound x((size_t)(seconds * kRate / kBlock) * kBlock);
    aloop::StationNoise noise;
    const size_t every = (size_t)(everySeconds * kRate);
    for (size_t i = 0; i < x.size(); i++) x[i] = 0.5f * noise.bipolar() * (float)std::exp(-(double)(i % every) / 900.0);
    return x;
}

using Player = std::function<void(size_t block, aloop::DubSpaceDials&)>;

Sound played(const Sound& x, const Player& move) {
    aloop::DubSpace space;
    space.init(kRate, kBlock);
    aloop::DubSpaceDials dials;
    Sound y(x.size());
    for (size_t b = 0; b * kBlock < x.size(); b++) {
        move(b, dials);
        space.process(x.data() + b * kBlock, y.data() + b * kBlock, kBlock, dials);
    }
    return y;
}

struct ShippedSpace {
    static constexpr int kSpan = 1 << 17;
    std::vector<double> loop = std::vector<double>(kSpan, 0.0);
    std::vector<double> comb[4] = { std::vector<double>(kSpan, 0.0), std::vector<double>(kSpan, 0.0), std::vector<double>(kSpan, 0.0), std::vector<double>(kSpan, 0.0) };
    double state[4] = {};
    int at = 0;

    double next(double x, double delay, double reverb, double time) {
        const double length = std::max(1.0f, std::min(51999.0f, (float)time * (kRate - 1.0f) + 1.0f));
        const int whole = (int)length;
        const double part = length - whole;
        const auto tap = [&](const std::vector<double>& line, int ago) { return line[(size_t)((at - ago) & (kSpan - 1))]; };
        const double returned = tap(loop, whole + 1) * (1.0 - part) + tap(loop, whole + 2) * part;
        loop[(size_t)at] = std::max(-8.0, std::min(8.0, x + delay * 1.05 * returned));
        const double echoed = x + delay * (tap(loop, whole) * (1.0 - part) + tap(loop, whole + 1) * part);
        const double decay = std::min(0.998, 0.70 + time * 0.25 + reverb * reverb * 0.05), damp = std::max(0.3, 0.7 - reverb * 0.4);
        const int lengths[4] = { 2473, 2767, 3217, 3571 };
        double sum = 0.0;
        for (int l = 0; l < 4; l++) {
            comb[l][(size_t)at] = std::max(-4.0, std::min(4.0, echoed * 0.15 + state[l] * decay));
            state[l] = tap(comb[l], lengths[l]) * (1.0 - damp) + state[l] * damp;
            sum += state[l];
        }
        at = (at + 1) & (kSpan - 1);
        return echoed + sum * reverb * 0.25;
    }
};

void soundsAsShipped(float delay, float reverb, float time) {
    const Sound x = hits(6.0, 0.37);
    const Sound y = played(x, [&](size_t, aloop::DubSpaceDials& d) { d.delay = delay; d.reverb = reverb; d.time = time; });
    ShippedSpace shipped;
    double worst = 0.0;
    for (size_t i = 0; i < x.size(); i++) worst = std::max(worst, std::fabs(shipped.next(x[i], delay, reverb, time) - y[i]));
    char what[96];
    std::snprintf(what, sizeof what, "same sound at delay %.2f reverb %.2f time %.2f, dB apart", delay, reverb, time);
    report(what, decibels(worst), -80.0, true);
}

double sharpestEdge(const Sound& y, size_t from, size_t to) {
    double worst = 0.0;
    for (size_t i = std::max<size_t>(2, from); i < std::min(to, y.size()); i++) worst = std::max(worst, (double)std::fabs(y[i] - 2.0f * y[i - 1] + y[i - 2]));
    return worst;
}

size_t blockAt(double seconds) { return (size_t)(seconds * kRate / kBlock); }
size_t frameAt(double seconds) { return (size_t)(seconds * kRate); }

void switchesWithoutAClick(const char* what, const Player& move) {
    const Sound y = played(tone(6.0, 110.0, 0.4f), move);
    report(std::string("no click: ") + what + ", sharpest edge", sharpestEdge(y, frameAt(1.2), y.size()), kSharpest, true);
}

}

int main() {
    for (float delay : { 0.0f, 0.5f, 0.9f })
        for (float reverb : { 0.0f, 0.6f, 2.0f })
            for (float time : { 0.0f, 0.31f, 1.0f }) if (delay > 0.0f || reverb > 0.0f) soundsAsShipped(delay, reverb, time);

    switchesWithoutAClick("DELAY to 0 and back", [](size_t b, aloop::DubSpaceDials& d) { d.delay = (b / 700) % 2 ? 0.0f : 0.8f; d.time = 0.3f; });
    switchesWithoutAClick("REVERB to 0 and back", [](size_t b, aloop::DubSpaceDials& d) { d.reverb = (b / 700) % 2 ? 0.0f : 1.6f; });
    switchesWithoutAClick("a delay throw", [](size_t b, aloop::DubSpaceDials& d) { d.throwDelay = (b / 700) % 2 ? 1.0f : 0.0f; d.time = 0.3f; });
    switchesWithoutAClick("a reverb throw", [](size_t b, aloop::DubSpaceDials& d) { d.throwReverb = (b / 700) % 2 ? 1.0f : 0.0f; });
    switchesWithoutAClick("freeze on and off", [](size_t b, aloop::DubSpaceDials& d) { d.freeze = (b / 1100) % 2 ? 1.0f : 0.0f; d.time = 0.3f; });
    switchesWithoutAClick("DELAY down to a third", [](size_t b, aloop::DubSpaceDials& d) { d.delay = (b / 700) % 2 ? 0.3f : 0.9f; d.time = 0.3f; });

    const Sound dry = hits(3.0, 0.5);
    const Sound rest = played(dry, [](size_t, aloop::DubSpaceDials&) {});
    report("at rest the sound passes bit for bit, samples changed", (double)!(rest == dry), 0.0, true);

    Sound burst = tone(12.0, 220.0, 0.5f);
    std::fill(burst.begin() + (long)frameAt(1.0), burst.end(), 0.0f);
    const Sound back = played(burst, [](size_t b, aloop::DubSpaceDials& d) {
        const bool on = b < blockAt(1.5) || b >= blockAt(9.0);
        d.delay = on ? 0.9f : 0.0f;
        d.reverb = on ? 1.5f : 0.0f;
        d.time = 0.4f;
    });
    report("no old echo comes back after 7 s at 0, dBFS", decibels(peakOf(back, frameAt(9.0), back.size())), -80.0, true);

    const Sound caught = played(burst, [](size_t b, aloop::DubSpaceDials& d) { d.time = 0.5f; d.delay = b >= blockAt(1.0) ? 0.8f : 0.0f; });
    report("DELAY turned up just after a sound still echoes it, dBFS", decibels(peakOf(caught, frameAt(1.05), frameAt(1.45))), -12.0, false);

    const Sound thrown = played(burst, [](size_t b, aloop::DubSpaceDials& d) { d.time = 0.5f; d.throwDelay = b >= blockAt(0.7) && b < blockAt(1.0) ? 1.0f : 0.0f; });
    report("a throw rings on after the release, dBFS", decibels(peakOf(thrown, frameAt(1.75), frameAt(2.0))), -14.0, false);
    report("a throw dies away, dBFS", decibels(peakOf(thrown, frameAt(11.0), thrown.size())), -45.0, true);

    const Sound frozen = played(burst, [](size_t b, aloop::DubSpaceDials& d) { d.time = 0.5f; d.freeze = b >= blockAt(1.0) && b < blockAt(9.0) ? 1.0f : 0.0f; });
    report("a frozen half second holds its level for 8 s, dB lost", decibels(peakOf(frozen, frameAt(1.1), frameAt(1.5))) - decibels(peakOf(frozen, frameAt(8.4), frameAt(8.9))), 1.0, true);
    report("released, it plays out once and is gone, dBFS", decibels(peakOf(frozen, frameAt(9.6), frameAt(11.5))), -60.0, true);

    const Sound ringing = played(burst, [](size_t b, aloop::DubSpaceDials& d) { d.time = 0.4f; d.delay = b < blockAt(1.0) ? 0.8f : 0.0f; d.reverb = b < blockAt(1.0) ? 1.0f : 0.0f; });
    report("DELAY and REVERB at 0 let the tail ring on, dBFS after 1.5 s", decibels(peakOf(ringing, frameAt(2.3), frameAt(2.7))), -30.0, false);
    report("and it ends, dBFS", decibels(peakOf(ringing, frameAt(11.0), ringing.size())), -60.0, true);

    const Sound chosen = hits(6.0, 0.37);
    const auto dub = [](aloop::DubSpaceDials& d) { d.delay = 0.7f; d.reverb = 0.8f; d.time = 0.3f; };
    const Sound plain = played(chosen, [&](size_t, aloop::DubSpaceDials& d) { dub(d); });
    struct Colour { const char* what; float aloop::DubSpaceDials::*dial; float value; };
    for (const Colour& c : { Colour{ "TONE dark", &aloop::DubSpaceDials::tone, 0.0f }, Colour{ "TONE bright", &aloop::DubSpaceDials::tone, 1.0f }, Colour{ "TAIL short", &aloop::DubSpaceDials::tail, 0.0f },
                             Colour{ "TAIL long", &aloop::DubSpaceDials::tail, 1.0f }, Colour{ "FEEDBACK none", &aloop::DubSpaceDials::feedback, 0.0f }, Colour{ "FEEDBACK 110 %", &aloop::DubSpaceDials::feedback, 1.0f },
                             Colour{ "WARBLE", &aloop::DubSpaceDials::warble, 1.0f } }) {
        const Sound coloured = played(chosen, [&](size_t, aloop::DubSpaceDials& d) { dub(d); d.*c.dial = c.value; });
        double sum = 0.0;
        for (size_t i = 0; i < coloured.size(); i++) sum += std::pow((double)coloured[i] - plain[i], 2.0);
        report(std::string(c.what) + " is heard, dBFS apart", decibels(std::sqrt(sum / (double)coloured.size())), -60.0, false);
        report(std::string(c.what) + " stays in level, peak", peakOf(coloured, 0, coloured.size()), 4.0, true);
        switchesWithoutAClick(c.what, [&](size_t b, aloop::DubSpaceDials& s) { dub(s); const float base = aloop::DubSpaceDials().*c.dial; s.*c.dial = (b / 700) % 2 ? c.value : base; });
    }

    const Sound loud = played(tone(20.0, 60.0, 0.9f), [](size_t, aloop::DubSpaceDials& d) { d.delay = 1.0f; d.reverb = 2.0f; d.time = 0.02f; d.throwDelay = d.throwReverb = d.throwTail = 1.0f; });
    bool finite = true;
    for (float v : loud) finite = finite && std::isfinite(v);
    report("everything full up stays finite, faults", finite ? 0.0 : 1.0, 0.0, true);
    std::printf("dub-space: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

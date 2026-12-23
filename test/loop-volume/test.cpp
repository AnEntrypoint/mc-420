#include "../../src/dsp/loop_engine.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using aloop::LoopEngine;

static constexpr long kTake = 48128;
static constexpr long kPlaysFrom = 1024 + kTake;
static constexpr long kSettled = kPlaysFrom + 8192;
static constexpr int kFade = 240;
static int failures = 0;

static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

struct ZoneUI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    void openVerticalBox(const char* l) { path.push_back(l); }
    void closeBox() { path.pop_back(); }
    void put(const char* l, float* z) { zones[path.back() + "/" + l] = z; }
    void addButton(const char* l, float* z) { put(l, z); }
    void addCheckButton(const char* l, float* z) { put(l, z); }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { put(l, z); }
    void addHorizontalBargraph(const char* l, float* z, float, float) { put(l, z); }
};

struct Run {
    int block = 64;
    float volumeFromStart = 1.0f;
    double speed = 1.0;
    double tone = 0.0;
    long total = kSettled + 48000;
    std::function<void(long, float&, float&)> move = [](long, float&, float&) {};
};

static std::vector<float> render(const Run& r) {
    auto engine = std::make_unique<LoopEngine>(&aloop::samplePool());
    ZoneUI ui;
    engine->buildUserInterface(&ui);
    float &rec = *ui.zones.at("looper 0/rec"), &play = *ui.zones.at("looper 0/play"), &volume = *ui.zones.at("looper 0/vol");
    std::vector<float> heard, in((size_t)r.block), sum((size_t)r.block);
    std::vector<double> phase((size_t)r.block);
    double masterLen = 0.0, at = 0.0;
    volume = r.volumeFromStart;
    for (long base = 0; base < r.total; base += r.block) {
        if (base == 1024) rec = 1.0f;
        if (base == kPlaysFrom) { rec = 0.0f; play = 1.0f; masterLen = (double)kTake; }
        const double speed = base >= kSettled - 4096 ? r.speed : 1.0;
        r.move(base, volume, play);
        for (int i = 0; i < r.block; i++) {
            in[(size_t)i] = r.tone > 0.0 ? 0.5f * (float)std::sin(2.0 * M_PI * r.tone * (double)(base + i) / 48000.0) : 0.5f;
            if (masterLen > 0.0) { at += speed; if (at >= masterLen) at -= masterLen; }
            phase[(size_t)i] = at;
        }
        const LoopEngine::Inputs inputs{ in.data(), phase.data(), 0.0f, (float)speed, (float)speed, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine->compute(r.block, inputs, sum.data(), nullptr);
        heard.insert(heard.end(), sum.begin(), sum.end());
    }
    return heard;
}

static double largestStep(const std::vector<float>& x, long from, long to) {
    double largest = 0.0;
    for (long t = from + 1; t < to; t++) largest = std::max(largest, std::fabs((double)x[(size_t)t] - (double)x[(size_t)t - 1]));
    return largest;
}

static bool same(const std::vector<float>& a, const std::vector<float>& b, long from, long to) {
    for (long t = from; t < to; t++) if (a[(size_t)t] != b[(size_t)t]) return false;
    return true;
}

int main() {
    aloop::samplePoolConfigure(256u * 1024u * 1024u);
    const long change = kSettled + 6656;
    for (double speed : { 1.0, 0.5 }) {
        Run cut;
        cut.speed = speed;
        cut.move = [&](long t, float& volume, float&) { if (t == change) volume = 0.0f; if (t == change + 6400) volume = 1.0f; };
        const std::vector<float> x = render(cut);
        const double step = largestStep(x, change - 64, change + 7000);
        std::printf("speed %.1f: a cut from full to nothing and back steps %.5f a sample at most\n", speed, step);
        check(step <= 0.5 / kFade * 1.01 && step > 0.0, "the largest jump a control can make is a fade of 240 samples");
        check(x[(size_t)(change + kFade)] == 0.0f && x[(size_t)(change + 6400 + kFade)] == 0.5f, "and arrives at exactly nothing and exactly full");
    }

    Run stepped;
    stepped.move = [&](long t, float& volume, float&) { if (t >= change && (t - change) % 128 == 0) volume = (float)std::max(0L, 127 - (t - change) / 128) / 127.0f; };
    check(largestStep(render(stepped), change - 64, change + 127 * 128 + 512) <= 0.5 / 127.0 / 128.0 * 1.5, "a fader's 127 steps become one slope, also when the next step comes before the fade ends");

    for (int block : { 32, 64, 128, 256, 512 }) {
        Run early, late;
        early.block = late.block = block;
        early.tone = late.tone = 331.21;
        early.volumeFromStart = 0.4f;
        late.move = [&](long t, float& volume, float&) { if (t == change) volume = 0.4f; };
        const std::vector<float> a = render(early), b = render(late);
        check(same(a, b, change + kFade, (long)a.size()) && !same(a, b, change, change + kFade), "after the fade every sample is that of a loop always at that volume");
        Run still;
        still.block = block;
        still.tone = 331.21;
        check(same(render(still), b, 0, change), "before it, that of a loop never touched");
    }

    Run stopsLoud;
    stopsLoud.volumeFromStart = 0.0f;
    stopsLoud.move = [&](long t, float& volume, float& play) { if (t == change) { volume = 1.0f; play = 0.0f; } };
    check(largestStep(render(stopsLoud), change - 64, change + 1024) == 0.0, "a silent loop that is stopped while its volume is reset stays silent");

    Run paused, pausedEarly;
    paused.tone = pausedEarly.tone = 331.21;
    auto pause = [&](long t, float& play) { if (t == change) play = 0.0f; if (t == change + 12800) play = 1.0f; };
    paused.move = [&](long t, float& volume, float& play) { pause(t, play); if (t == change + 12800) volume = 0.3f; };
    pausedEarly.move = [&](long t, float& volume, float& play) { pause(t, play); if (t == change + 6400) volume = 0.3f; };
    check(same(render(paused), render(pausedEarly), change + 6400, kSettled + 48000), "a muted loop takes a new volume at once and starts at it");

    std::printf("loop-volume: %s\n", failures ? "FAIL" : "ALL PASSED");
    return failures ? 1 : 0;
}

#include "../../src/dsp/from_the_top.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using aloop::FromTheTop;
using aloop::LoopEngine;

namespace {

constexpr int kBlock = 64;
constexpr double kBeat = 6000.0;
constexpr long kMaster = 24000;
int failures = 0;

void check(bool ok, const std::string& what, double value) {
    std::printf("%s %s (%.4f)\n", ok ? "PASS" : "FAIL", what.c_str(), value);
    if (!ok) failures++;
}

struct Zones {
    std::map<std::string, float*> at;
    std::vector<std::string> path;
    void openVerticalBox(const char* l) { path.push_back(l); }
    void closeBox() { path.pop_back(); }
    void put(const char* l, float* z) { at[path.back() + "/" + l] = z; }
    void addButton(const char* l, float* z) { put(l, z); }
    void addCheckButton(const char* l, float* z) { put(l, z); }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { put(l, z); }
    void addHorizontalBargraph(const char* l, float* z, float, float) { put(l, z); }
    float& of(int looper, const char* what) {
        char name[48];
        std::snprintf(name, sizeof name, "looper%2d/%s", looper, what);
        return *at.at(name);
    }
};

struct Session {
    std::unique_ptr<LoopEngine> engine = std::make_unique<LoopEngine>(&aloop::samplePool());
    Zones zones;
    FromTheTop top;
    float presses = 0.0f;
    bool shared = false;
    double masterLen = 0.0, phase = 0.0;
    long now = 0, beatAt = -1;
    std::vector<float> sum = std::vector<float>(kBlock);

    Session() { engine->buildUserInterface(&zones); }

    void block() {
        std::vector<float> in(kBlock);
        for (int i = 0; i < kBlock; i++) in[(size_t)i] = 0.4f * (float)std::sin(2.0 * M_PI * 200.0 * (double)(now + i) / 48000.0);
        top.hear(presses);
        std::vector<double> phases(kBlock, 0.0);
        if (masterLen > 0.0) {
            if (top.beatIsInThisBlock({ phase, 1.0, kBeat, masterLen, kBlock }, shared)) {
                engine->startEveryLoopAtTheTop(top.top());
                if (!shared) phase = top.top().phaseNow;
                beatAt = now + (long)std::lround(top.samplesToBeat());
            }
            for (int i = 0; i < kBlock; i++) phases[(size_t)i] = std::fmod(phase + i, masterLen);
        }
        const LoopEngine::Inputs inputs{ in.data(), phases.data(), 0.0f, 1.0f, 1.0f, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine->compute(kBlock, inputs, sum.data(), nullptr);
        if (masterLen > 0.0) phase = std::fmod(phase + kBlock, masterLen);
        now += kBlock;
    }
    void run(long samples) {
        for (const long until = now + samples; now < until;) block();
    }
    void take(int looper, long samples) {
        zones.of(looper, "rec") = 1.0f;
        run(kBlock);
        zones.of(looper, "finishtarget") = (float)samples;
        run(samples - kBlock);
        zones.of(looper, "rec") = 0.0f;
        zones.of(looper, "finishreq") = 1.0f;
        run(kBlock);
        zones.of(looper, "finishreq") = 0.0f;
        zones.of(looper, "play") = 1.0f;
    }
    double read(int looper) const { return engine->readPosition(looper); }
};

double apart(double a, double b, double length) {
    const double d = std::fmod(std::fabs(a - b), length);
    return std::min(d, length - d);
}

void loopsStartTogether(bool shared) {
    const std::string who = shared ? "shared bar: " : "alone: ";
    Session s;
    s.shared = shared;
    s.run(1024);
    s.take(0, kMaster);
    s.masterLen = (double)kMaster;
    s.run(7 * kBlock);
    s.take(1, 2 * kMaster);
    s.run(100 * kBlock);
    s.zones.of(1, "play") = 0.0f;
    s.run(31 * kBlock);
    const double phaseBefore = s.phase;
    const long pressed = s.now;
    s.presses = 1.0f;
    s.run(kBlock);
    s.presses = 2.0f;
    while (s.beatAt < 0 && s.now < pressed + 2 * kMaster) s.block();
    const long jumped = s.beatAt;
    check(jumped >= pressed && jumped < pressed + (long)kBeat + kBlock, who + "it happens on the next beat, samples after the press", (double)(jumped - pressed));
    const double since = (double)(s.now - 1 - jumped);
    check(apart(s.read(0), since, kMaster) < 0.01, who + "the first loop is at its beginning, samples off", apart(s.read(0), since, kMaster));
    check(apart(s.read(1), since, 2.0 * kMaster) < 0.01, who + "a muted loop too, samples off", apart(s.read(1), since, 2.0 * kMaster));
    const double phaseWanted = shared ? std::fmod(phaseBefore + (double)(s.now - pressed), (double)kMaster) : since + 1.0;
    check(apart(s.phase, phaseWanted, kMaster) < 0.01, who + (shared ? "the bar stays where it was, samples off" : "the bar starts there, samples off"), apart(s.phase, phaseWanted, kMaster));
    s.beatAt = -1;
    s.run(3 * kMaster);
    const double later = (double)(s.now - 1 - jumped);
    check(s.beatAt < 0, who + "a press while one waits is the same one", (double)s.beatAt);
    check(apart(s.read(0), later, kMaster) < 0.01 && apart(s.read(1), later, 2.0 * kMaster) < 0.01, who + "three laps on they are still together, samples off", apart(s.read(1), later, 2.0 * kMaster));
}

void aRunningTakeGoesOn(bool shared) {
    const std::string who = shared ? "shared bar: " : "alone: ";
    Session s;
    s.shared = shared;
    s.run(1024);
    s.take(0, kMaster);
    s.masterLen = (double)kMaster;
    s.run(9 * kBlock);
    const long armed = s.now;
    s.zones.of(2, "rec") = 1.0f;
    s.run(kBlock);
    s.zones.of(2, "finishtarget") = (float)kMaster;
    s.presses = 1.0f;
    s.run(kMaster - kBlock);
    s.zones.of(2, "rec") = 0.0f;
    s.zones.of(2, "finishreq") = 1.0f;
    s.zones.of(2, "play") = 1.0f;
    s.run(kBlock);
    check(s.beatAt > armed, who + "the jump came during the take", (double)(s.beatAt - armed));
    check(std::fabs((double)s.zones.of(2, "wraplen") - (double)kMaster) < 0.5, who + "the take keeps its length", (double)s.zones.of(2, "wraplen"));
    s.run(20 * kBlock);
    const double since = (double)(s.now - 1 - armed);
    check(apart(s.read(2), since, kMaster) < 1.5, who + "the take plays on from its own beginning, samples off", apart(s.read(2), since, kMaster));
}

void onlyAPressIsAPress() {
    const auto waitsAfter = [](std::initializer_list<float> numbers) {
        FromTheTop top;
        for (const float n : numbers) top.hear(n);
        return top.waiting();
    };
    check(!waitsAfter({ 7.0f }), "the first number heard is no press", 7.0);
    check(waitsAfter({ 0.0f, 1.0f }), "one more is a press", 1.0);
    check(waitsAfter({ 7.0f, 8.0f }), "one more on a high number too", 8.0);
    check(!waitsAfter({ 7.0f, 0.0f }), "a number reset by CLEAR ALL is no press", 0.0);
    check(!waitsAfter({ 7.0f, 0.0f, 7.0f }), "a number brought back by its undo is no press", 7.0);
    check(!waitsAfter({ 1.0f, 0.0f, 1.0f }), "not even when it was the first press", 1.0);
    check(waitsAfter({ 7.0f, 0.0f, 1.0f }), "a press after a reset is one", 1.0);
    check(waitsAfter({ 7.0f, 0.0f, 7.0f, 8.0f }), "a press after the undo is one", 8.0);
}

}

int main() {
    onlyAPressIsAPress();
    for (const bool shared : { false, true }) {
        loopsStartTogether(shared);
        aRunningTakeGoesOn(shared);
    }
    std::printf("from-the-top: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

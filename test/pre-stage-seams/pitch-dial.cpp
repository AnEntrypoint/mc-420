#include "pitch_dial.h"
#include "pre_stage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr double kToneHz = 220.0;
constexpr float kToneLevel = 0.5f;
constexpr float kSoftestAudibleEdge = 0.02f;
constexpr int kBlocksOfFiftyMilliseconds = 38;

struct Zones {
    std::map<std::string, float*> at;
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addNumEntry(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addHorizontalSlider(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addCheckButton(const char* name, float* zone) { at[name] = zone; }
};

struct Hands { float dial = 0.0f; bool bending = false; float bend = 0.0f; };

struct Take {
    std::vector<float> heard;
    std::vector<aloop::PitchDial::Shift> shifts;
};

Take take(int blocks, const std::function<Hands(int block)>& handsAt, bool withDial = true) {
    auto stage = std::make_unique<aloop::PreStage>();
    stage->init((int)kRate, kBlock);
    Zones zones;
    stage->buildUserInterface(&zones);
    aloop::PitchDial dial;
    dial.init(kRate, kBlock);
    float inputs[aloop::PreStage::kInputs][kBlock] = {};
    float outputs[aloop::PreStage::kOutputs][kBlock] = {};
    float* in[aloop::PreStage::kInputs];
    float* out[aloop::PreStage::kOutputs];
    for (int k = 0; k < aloop::PreStage::kInputs; k++) in[k] = inputs[k];
    for (int k = 0; k < aloop::PreStage::kOutputs; k++) out[k] = outputs[k];
    Take t;
    double turn = 0.0;
    for (int b = 0; b < blocks; b++) {
        const Hands hands = handsAt(b);
        const aloop::PitchDial::Shift shift = dial.turn(hands.dial, hands.bending, hands.bend);
        if (withDial) {
            *zones.at["SEMIS"] = shift.semitones;
            *zones.at["ENGAGED"] = shift.runs ? 1.0f : 0.0f;
        }
        t.shifts.push_back(shift);
        for (float& x : inputs[0]) {
            x = kToneLevel * (float)std::sin(6.283185307179586 * turn);
            turn += kToneHz / kRate;
        }
        stage->compute(kBlock, in, out);
        t.heard.insert(t.heard.end(), outputs[0], outputs[0] + kBlock);
    }
    return t;
}

int failures = 0;
void expect(const std::string& what, bool holds) {
    failures += !holds;
    std::printf("pitch-dial: %s: %s\n", what.c_str(), holds ? "ok" : "FAIL");
}

bool sameFrom(const Take& t, const Take& without, int block) {
    return std::equal(t.heard.begin() + (long)block * kBlock, t.heard.end(), without.heard.begin() + (long)block * kBlock);
}

float sharpestEdge(const std::vector<float>& x) {
    float sharpest = 0.0f;
    for (size_t i = 2; i < x.size(); i++) sharpest = std::max(sharpest, std::fabs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return sharpest;
}

double shareAt(const std::vector<float>& x, size_t from, double hz) {
    double a = 0.0, b = 0.0;
    const size_t n = x.size() - from;
    for (size_t i = 0; i < n; i++) {
        const double window = 0.5 - 0.5 * std::cos(6.283185307179586 * (double)i / (double)n), at = 6.283185307179586 * hz * (double)i / kRate;
        a += window * x[from + i] * std::cos(at);
        b += window * x[from + i] * std::sin(at);
    }
    return std::sqrt(a * a + b * b) / ((double)n / 4.0) / kToneLevel;
}

double shareWithinTenCents(const std::vector<float>& x, size_t from, double hz) {
    double best = 0.0;
    for (int cents = -10; cents <= 10; cents++) best = std::max(best, shareAt(x, from, hz * std::pow(2.0, cents / 1200.0)));
    return best;
}

}

int main() {
    const auto untouched = [](int) { return Hands{}; };
    const Take rest = take(2000, untouched), without = take(2000, untouched, false);
    expect("at rest the stage does not run and the sound is that without the dial to the last bit",
           sameFrom(rest, without, 0) && std::none_of(rest.shifts.begin(), rest.shifts.end(), [](const auto& s) { return s.runs || s.semitones != 0.0f; }));

    for (const float semitones : { -12.0f, -7.0f, -1.0f, 1.0f, 7.0f, 12.0f }) {
        const Take held = take(3000, [&](int b) { return Hands{ b < 100 ? 0.0f : semitones, false, 0.0f }; });
        const double share = shareWithinTenCents(held.heard, 1000 * kBlock, kToneHz * std::pow(2.0, semitones / 12.0));
        char what[96];
        std::snprintf(what, sizeof what, "%+.0f sounds %+.0f semitones without the wheel (%.0f%% of the tone there)", semitones, semitones, 100.0 * share);
        expect(what, share > 0.85);
    }

    const auto upAndDown = [](int step) { const int at = step % 48; return (float)(at < 24 ? at - 12 : 36 - at); };
    for (const int blocksPerStep : { 1, 4, 30 }) {
        const Take turned = take(6000, [&](int b) { return Hands{ b < 100 ? 0.0f : upAndDown((b - 100) / blocksPerStep + 12), false, 0.0f }; });
        char what[96];
        std::snprintf(what, sizeof what, "no click while it turns, a semitone every %.1f ms (%.4f)", blocksPerStep * kBlock * 1000.0 / kRate, (double)sharpestEdge(turned.heard));
        expect(what, sharpestEdge(turned.heard) < kSoftestAudibleEdge);
    }

    const Take thrown = take(400, [](int b) { return Hands{ b >= 100 && b < 200 ? 12.0f : 0.0f, false, 0.0f }; });
    float widest = 0.0f;
    for (size_t b = 1; b < thrown.shifts.size(); b++) widest = std::max(widest, std::fabs(thrown.shifts[b].semitones - thrown.shifts[b - 1].semitones));
    expect("a jump over the whole octave glides, a quarter of the way at most in one block", widest > 0.0f && widest < 3.0f);
    expect("and has arrived within 50 ms", thrown.shifts[100 + kBlocksOfFiftyMilliseconds].semitones == 12.0f);
    expect("back in the middle the stage stops within 50 ms and the sound is that without the dial to the last bit again",
           !thrown.shifts[200 + kBlocksOfFiftyMilliseconds].runs && std::equal(thrown.heard.begin() + (200 + kBlocksOfFiftyMilliseconds + 5) * kBlock, thrown.heard.end(), without.heard.begin() + (200 + kBlocksOfFiftyMilliseconds + 5) * kBlock));
    expect("no click on the way in or out", sharpestEdge(thrown.heard) < kSoftestAudibleEdge);

    const auto wheel = [](int b) { return Hands{ 0.0f, b % 300 > 100, 2.0f * (float)std::sin(0.05 * b) }; };
    const Take bent = take(1500, wheel);
    bool alone = true;
    for (int b = 0; b < 1500; b++) alone = alone && bent.shifts[(size_t)b].runs == wheel(b).bending && bent.shifts[(size_t)b].semitones == (wheel(b).bending ? wheel(b).bend : 0.0f);
    expect("the wheel on its own does what it did", alone);

    const Take both = take(3000, [](int b) { return Hands{ b < 100 ? 0.0f : 12.0f, b >= 100, 12.0f }; });
    expect("dial and wheel add up to two octaves", both.shifts.back().semitones == 24.0f && shareWithinTenCents(both.heard, 1000 * kBlock, kToneHz * 4.0) > 0.6);

    std::printf("pitch-dial: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

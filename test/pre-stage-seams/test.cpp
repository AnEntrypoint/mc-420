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
constexpr float kRate = 48000.0f;
constexpr int kBlocks = 6000;
constexpr float kToneHz = 110.0f;
constexpr float kToneLevel = 0.5f;
constexpr float kSoftestAudibleEdge = 0.02f;

struct Zones {
    std::map<std::string, float*> at;
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addNumEntry(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addHorizontalSlider(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addCheckButton(const char* name, float* zone) { at[name] = zone; }
};

using Hands = std::function<void(int block, Zones& zones)>;

std::vector<float> played(const Hands& hands) {
    auto stage = std::make_unique<aloop::PreStage>();
    stage->init((int)kRate, kBlock);
    Zones zones;
    stage->buildUserInterface(&zones);
    std::vector<float> heard;
    float inputs[aloop::PreStage::kInputs][kBlock] = {};
    float outputs[aloop::PreStage::kOutputs][kBlock] = {};
    float* in[aloop::PreStage::kInputs];
    float* out[aloop::PreStage::kOutputs];
    for (int k = 0; k < aloop::PreStage::kInputs; k++) in[k] = inputs[k];
    for (int k = 0; k < aloop::PreStage::kOutputs; k++) out[k] = outputs[k];
    double turn = 0.0;
    for (int b = 0; b < kBlocks; b++) {
        hands(b, zones);
        for (float& x : inputs[0]) {
            x = kToneLevel * (float)std::sin(6.283185307179586 * turn);
            turn += kToneHz / kRate;
        }
        stage->compute(kBlock, in, out);
        heard.insert(heard.end(), outputs[0], outputs[0] + kBlock);
    }
    return heard;
}

float sharpestEdge(const std::vector<float>& x) {
    float sharpest = 0.0f;
    for (size_t i = (size_t)kBlock * 200; i < x.size(); i++) sharpest = std::max(sharpest, std::fabs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return sharpest;
}

int failures = 0;

void expectNoEdge(const char* what, const Hands& hands) {
    const float edge = sharpestEdge(played(hands));
    const bool holds = std::isfinite(edge) && edge < kSoftestAudibleEdge;
    failures += !holds;
    printf("pre-stage-seams: %-52s sharpest edge %.4f %s\n", what, (double)edge, holds ? "ok" : "FAIL");
}

float rmsOf(const std::vector<float>& x) {
    double sum = 0.0;
    for (size_t i = x.size() / 2; i < x.size(); i++) sum += (double)x[i] * x[i];
    return (float)std::sqrt(sum / (double)(x.size() - x.size() / 2));
}

void expectSameLoudness(const char* what, const Hands& hands) {
    const float decibels = 20.0f * std::log10(rmsOf(played(hands)) / rmsOf(played([](int, Zones&) {})));
    const bool holds = std::fabs(decibels) < 3.5f;
    failures += !holds;
    printf("pre-stage-seams: %-52s %+.2f dB against the dry tone %s\n", what, (double)decibels, holds ? "ok" : "FAIL");
}

void fourBeatLoop(Zones& zones) {
    *zones.at["RECORDEDBEATS"] = 4.0f;
    *zones.at["MLB"] = 1500.0f;
}

}

int main() {
    expectNoEdge("untouched", [](int, Zones&) {});
    expectNoEdge("microrepeat pressed, repeating and let go", [](int b, Zones& z) {
        fourBeatLoop(z);
        *z.at["DIV"] = b % 700 > 300 ? 4.0f : 0.0f;
    });
    expectNoEdge("microrepeat from one length to another while held", [](int b, Zones& z) {
        fourBeatLoop(z);
        static constexpr float kLengths[] = {8.0f, 2.0f, 16.0f, 4.0f, 1.0f};
        *z.at["DIV"] = b < 300 ? 0.0f : kLengths[(b / 170) % 5];
    });
    expectNoEdge("pitch bend begins and returns to its middle", [](int b, Zones& z) {
        const bool bent = b % 500 > 250;
        *z.at["ENGAGED"] = bent ? 1.0f : 0.0f;
        *z.at["SEMIS"] = bent ? 0.02f * (float)(b % 500 - 250) / 5.0f : 0.0f;
    });
    expectNoEdge("high-pass turned in coarse steps", [](int b, Zones& z) { *z.at["HPCUT"] = 0.6f * (float)((b / 8) % 20) / 20.0f; });
    expectNoEdge("high-pass dropped to clean and brought back", [](int b, Zones& z) { *z.at["HPCUT"] = b % 400 > 200 ? 0.55f : 0.0f; });
    expectNoEdge("microrepeat of a sixteenth of a beat at 240 bpm", [](int b, Zones& z) {
        *z.at["RECORDEDBEATS"] = 4.0f;
        *z.at["MLB"] = 768.0f;
        *z.at["DIV"] = b % 700 > 300 ? 16.0f : 0.0f;
    });
    for (const float slices : {1.0f, 2.0f, 4.0f}) {
        char name[64];
        snprintf(name, sizeof name, "a repeat of %d samples stays as loud", (int)(slices * kBlock));
        expectSameLoudness(name, [slices](int b, Zones& z) {
            *z.at["RECORDEDBEATS"] = 4.0f;
            *z.at["MLB"] = 64.0f;
            *z.at["DIV"] = b < 300 ? 0.0f : 16.0f / slices;
        });
    }
    printf("pre-stage-seams: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

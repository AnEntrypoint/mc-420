#include "dub_space.h"
#include "input_level.h"
#include "pitch_dial.h"
#include "post_stage.h"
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
constexpr double kRate = 48000.0, kToneHz = 220.0;
constexpr float kToneLevel = 0.5f, kSoftestAudibleEdge = 0.02f;
constexpr int kHeldFrom = 750, kLetGoAt = 1500, kBlocks = 3000;
constexpr double kReleaseMs = 120.0, kStepMs = 5.0;
using Sound = std::vector<float>;

struct Zones {
    std::map<std::string, float*> at;
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addNumEntry(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addHorizontalSlider(const char* name, float* zone, float, float, float, float) { at[name] = zone; }
    void addCheckButton(const char* name, float* zone) { at[name] = zone; }
};

float letGo(int block, float rest, float held) {
    if (block < kHeldFrom) return rest;
    if (block < kLetGoAt) return held;
    const double ms = std::floor((block - kLetGoAt) * kBlock * 1000.0 / kRate / kStepMs) * kStepMs;
    return held + (rest - held) * (float)std::min(1.0, ms / kReleaseMs);
}

float toneAt(int block, int i) { return kToneLevel * (float)std::sin(6.283185307179586 * kToneHz * (block * kBlock + i) / kRate); }

using Stage = std::function<void(int block, float value, const float* in, float* out)>;
Sound run(const Stage& stage, float rest, float held, int inputEndsAt = kBlocks) {
    Sound heard((size_t)kBlocks * kBlock);
    for (int b = 0; b < kBlocks; b++) {
        float in[kBlock];
        for (int i = 0; i < kBlock; i++) in[i] = b < inputEndsAt ? toneAt(b, i) : 0.0f;
        stage(b, letGo(b, rest, held), in, &heard[(size_t)b * kBlock]);
    }
    return heard;
}

float sharpestEdge(const Sound& x, int fromBlock, int toBlock) {
    float sharpest = 0.0f;
    for (size_t i = std::max<size_t>(2, (size_t)fromBlock * kBlock); i < (size_t)toBlock * kBlock; i++) sharpest = std::max(sharpest, std::fabs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return sharpest;
}

int failures = 0;
void expect(const std::string& what, bool holds) {
    failures += !holds;
    std::printf("held-values: %s: %s\n", what.c_str(), holds ? "ok" : "FAIL");
}

void releases(const std::string& name, const Stage& stage, float rest, float held) {
    const Sound heard = run(stage, rest, held);
    const float before = sharpestEdge(heard, kHeldFrom + 400, kLetGoAt - 1), during = sharpestEdge(heard, kLetGoAt - 1, kLetGoAt + 400);
    char what[200];
    std::snprintf(what, sizeof what, "%s let go over 120 ms in steps of 5 ms does not click, sharpest edge %.4f, while held %.4f", name.c_str(), (double)during, (double)before);
    expect(what, during < std::max(kSoftestAudibleEdge, 1.1f * before));
}

Stage preStage(const std::string& zone) {
    struct Pre { aloop::PreStage stage; Zones zones; aloop::PitchDial dial; };
    auto pre = std::make_shared<Pre>();
    pre->stage.init((int)kRate, kBlock);
    pre->stage.buildUserInterface(&pre->zones);
    pre->dial.init(kRate, kBlock);
    return [pre, zone](int, float v, const float* in, float* out) {
        static float inputs[aloop::PreStage::kInputs][kBlock], outputs[aloop::PreStage::kOutputs][kBlock];
        float *ins[aloop::PreStage::kInputs], *outs[aloop::PreStage::kOutputs];
        for (int k = 0; k < aloop::PreStage::kInputs; k++) ins[k] = inputs[k];
        for (int k = 0; k < aloop::PreStage::kOutputs; k++) outs[k] = outputs[k];
        std::copy(in, in + kBlock, inputs[0]);
        if (zone == "SEMIS") {
            const aloop::PitchDial::Shift shift = pre->dial.turn(v, false, 0.0f);
            *pre->zones.at["SEMIS"] = shift.semitones;
            *pre->zones.at["ENGAGED"] = shift.runs ? 1.0f : 0.0f;
        } else *pre->zones.at[zone] = v;
        pre->stage.compute(kBlock, ins, outs);
        std::copy(outputs[0], outputs[0] + kBlock, out);
    };
}

Stage dubGate() {
    struct Post { aloop::PostStage stage; Zones zones; };
    auto post = std::make_shared<Post>();
    post->stage.init((int)kRate, kBlock);
    post->stage.buildUserInterface(&post->zones);
    return [post](int b, float v, const float* in, float* out) {
        static float zeros[kBlock], spare[3][kBlock];
        float input[kBlock];
        std::copy(in, in + kBlock, input);
        float* ins[aloop::PostStage::kInputs];
        for (float*& p : ins) p = zeros;
        ins[0] = ins[1] = input;
        float* outs[4] = { spare[0], spare[1], out, spare[2] };
        *post->zones.at["fx/dubgate/amt"] = v;
        const double perBlock = kBlock / kRate * 130.0 / 60.0;
        post->stage.setGatePhases(std::fmod(b * perBlock, 1.0), std::fmod((b + 1) * perBlock, 1.0));
        post->stage.compute(kBlock, ins, outs);
    };
}

Stage thrown(float aloop::DubSpaceDials::*dial) {
    auto space = std::make_shared<aloop::DubSpace>();
    space->init((int)kRate, kBlock);
    return [space, dial](int, float v, const float* in, float* out) {
        aloop::DubSpaceDials d;
        d.time = 0.35f;
        d.throwTail = 0.6f;
        d.*dial = v;
        space->process(in, out, kBlock, d);
    };
}

double loudness(const Sound& x, int from, int to) {
    double sum = 0.0;
    for (size_t i = (size_t)from * kBlock; i < (size_t)to * kBlock; i++) sum += (double)x[i] * x[i];
    return std::sqrt(sum / (double)((to - from) * kBlock));
}

void tailStays(const std::string& name, float aloop::DubSpaceDials::*dial) {
    const Stage handStays = thrown(dial);
    const Sound letGone = run(thrown(dial), 0.0f, 1.0f, kLetGoAt);
    const Sound stays = run([&](int b, float v, const float* in, float* out) { handStays(b, b < kHeldFrom ? v : 1.0f, in, out); }, 0.0f, 1.0f, kLetGoAt);
    const double after = loudness(letGone, kLetGoAt + 100, kLetGoAt + 900), whole = loudness(stays, kLetGoAt + 100, kLetGoAt + 900);
    char what[200];
    std::snprintf(what, sizeof what, "the tail of %s rings on as if the hand were still there, %.1f dB beside it", name.c_str(), 20.0 * std::log10(after / whole));
    expect(what, whole > 0.001 && after > 0.7 * whole);
}

void theGateChops() {
    const Sound heard = run(dubGate(), 0.0f, 1.0f);
    double loudest = 0.0, quietest = 1.0;
    for (int b = kHeldFrom + 400; b + 4 < kLetGoAt; b += 4) {
        const double now = loudness(heard, b, b + 4);
        loudest = std::max(loudest, now);
        quietest = std::min(quietest, now);
    }
    expect("the DUB gate opens and shuts while it is held", quietest < 0.3 * loudest);
}
}

int main() {
    const auto level = [](float rest, float held) {
        auto levels = std::make_shared<aloop::InputLevels>();
        releases("an input level from " + std::to_string(held).substr(0, 3), [levels](int, float v, const float* in, float* out) {
            float frames[2 * kBlock];
            for (int i = 0; i < kBlock; i++) frames[2 * i] = frames[2 * i + 1] = in[i];
            levels->aimAt(0, v);
            levels->apply(frames, kBlock, 2);
            for (int i = 0; i < kBlock; i++) out[i] = frames[2 * i];
        }, rest, held);
    };
    level(aloop::kInputLevelAtUnity, 0.0f);
    level(aloop::kInputLevelAtUnity, 1.0f);
    releases("the low-pass", preStage("LPCUT"), 1.0f, 0.15f);
    releases("the high-pass", preStage("HPCUT"), 0.0f, 0.8f);
    releases("PITCH from an octave down", preStage("SEMIS"), 0.0f, -12.0f);
    releases("PITCH from an octave up", preStage("SEMIS"), 0.0f, 12.0f);
    releases("the DUB gate", dubGate(), 0.0f, 1.0f);
    theGateChops();
    releases("a throw into the delay", thrown(&aloop::DubSpaceDials::throwDelay), 0.0f, 1.0f);
    releases("a throw into the reverb", thrown(&aloop::DubSpaceDials::throwReverb), 0.0f, 1.0f);
    tailStays("a throw into the delay", &aloop::DubSpaceDials::throwDelay);
    tailStays("a throw into the reverb", &aloop::DubSpaceDials::throwReverb);
    std::printf("held-values: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

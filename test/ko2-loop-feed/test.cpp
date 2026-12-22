#include "../../src/dsp/capture_route.h"
#include "../../src/dsp/loop_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kN = 64;
constexpr long kMaster = 48000;
constexpr long kTakeBlocks = 750;
constexpr long kPlayBlocks = 750;
constexpr float kRate = 48000.0f;

struct UI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    std::string full(const char* label) const {
        std::string p;
        for (const auto& g : path) { p += g; p += "/"; }
        return p + label;
    }
    void openVerticalBox(const char* label) { path.push_back(label); }
    void closeBox() { path.pop_back(); }
    void addButton(const char* label, float* z) { zones[full(label)] = z; }
    void addCheckButton(const char* label, float* z) { zones[full(label)] = z; }
    void addHorizontalSlider(const char* label, float* z, float, float, float, float) { zones[full(label)] = z; }
    void addHorizontalBargraph(const char* label, float* z, float, float) { zones[full(label)] = z; }
    float* find(const std::string& suffix) {
        for (const auto& kv : zones) {
            const std::string& k = kv.first;
            if (k.size() >= suffix.size() && k.compare(k.size() - suffix.size(), suffix.size(), suffix) == 0) return kv.second;
        }
        return nullptr;
    }
};

std::vector<float> playTake(float chainLevel, float ko2Level, float shiftGain) {
    auto engine = std::make_unique<aloop::LoopEngine>(&aloop::samplePool());
    UI ui;
    engine->buildUserInterface(&ui);
    std::vector<float> chain(kN), ko2(kN), loopKo2(kN), record(kN, 0.0f), clearAll(kN, 0.0f);
    std::vector<double> masterPhase(kN, 0.0);
    std::vector<float> loopSum(kN, 0.0f);
    std::vector<std::vector<float>> soloBuf(aloop::LoopEngine::kLoopers, std::vector<float>(kN, 0.0f));
    std::vector<float*> solos;
    for (auto& s : soloBuf) solos.push_back(s.data());
    const float foldNow = shiftGain > 0.5f ? 1.0f : 0.0f;
    aloop::LoopEngine::Inputs in{ record.data(), masterPhase.data(), 0.0f, 1.0f, 1.0f, (float)kMaster, 0.0f, 8.0f, foldNow };
    long sample = 0;
    auto advanceMaster = [&]() {
        for (int i = 0; i < kN; i++) masterPhase[i] = (double)((sample + i) % kMaster);
        sample += kN;
    };
    *ui.find("looper 0/rec") = 1.0f;
    for (long b = 0; b < kTakeBlocks; b++) {
        advanceMaster();
        for (int i = 0; i < kN; i++) {
            const double t = (double)(b * kN + i) / kRate;
            chain[i] = chainLevel * (float)std::sin(2.0 * M_PI * 220.0 * t);
            ko2[i] = ko2Level * (float)std::sin(2.0 * M_PI * 440.0 * t);
            loopKo2[i] = aloop::ko2LoopFeed(ko2[i], shiftGain);
        }
        aloop::sumRecordTap(chain.data(), loopKo2.data(), kN, record.data());
        engine->compute(kN, in, loopSum.data(), solos.data());
    }
    *ui.find("looper 0/rec") = 0.0f;
    *ui.find("looper 0/play") = 1.0f;
    std::vector<float> out;
    for (long b = 0; b < kPlayBlocks; b++) {
        advanceMaster();
        std::fill(record.begin(), record.end(), 0.0f);
        engine->compute(kN, in, loopSum.data(), solos.data());
        out.insert(out.end(), loopSum.begin(), loopSum.end());
    }
    return out;
}

double rms(const std::vector<float>& v) {
    double acc = 0.0;
    for (float x : v) acc += (double)x * x;
    return std::sqrt(acc / (double)v.size());
}

bool identical(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}

}

int main() {
    aloop::samplePoolConfigure(64u * 1024u * 1024u);
    const auto ko2NoShift = playTake(0.0f, 0.5f, 0.0f);
    const auto ko2Shift = playTake(0.0f, 0.5f, 1.0f);
    const auto chainOnly = playTake(0.3f, 0.0f, 0.0f);
    const auto chainKoNoShift = playTake(0.3f, 0.5f, 0.0f);
    const auto chainOnlyShift = playTake(0.3f, 0.0f, 1.0f);
    const auto chainKoShift = playTake(0.3f, 0.5f, 1.0f);

    const double rmsNo = rms(ko2NoShift);
    const double rmsYes = rms(ko2Shift);
    const double expectYes = 0.5 / std::sqrt(2.0);
    const bool silentNoShift = rmsNo == 0.0;
    const bool loudShift = std::fabs(rmsYes - expectYes) < 0.01;
    const bool nonKoUnchanged = identical(chainKoNoShift, chainOnly);
    const bool nonKoShiftIndependent = identical(chainOnlyShift, chainOnly);
    const bool koShiftChanges = !identical(chainKoShift, chainOnly);

    printf("ko2-loop-feed: KO2 only, no SHIFT: take playback rms %.6f\n", rmsNo);
    printf("ko2-loop-feed: KO2 only, SHIFT held: take playback rms %.6f (sine 0.5 gives %.6f)\n", rmsYes, expectYes);
    printf("ko2-loop-feed: chain 0.3 + KO2 0.5, no SHIFT: playback identical to chain only: %s\n", nonKoUnchanged ? "yes" : "no");
    printf("ko2-loop-feed: chain 0.3, SHIFT held, no KO2: playback identical to no SHIFT: %s\n", nonKoShiftIndependent ? "yes" : "no");
    printf("ko2-loop-feed: chain 0.3 + KO2 0.5, SHIFT held: playback differs from chain only: %s\n", koShiftChanges ? "yes" : "no");

    const bool ok = silentNoShift && loudShift && nonKoUnchanged && nonKoShiftIndependent && koShiftChanges;
    printf("ko2-loop-feed: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

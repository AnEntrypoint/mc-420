#include "../../src/dsp/loop_engine.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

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

int main() {
    aloop::samplePoolConfigure(64u * 1024u * 1024u);
    aloop::LoopEngine engine(&aloop::samplePool());
    ZoneUI ui;
    engine.buildUserInterface(&ui);
    auto zone = [&](int lp, const char* f) { char k[32]; snprintf(k, sizeof k, "looper%2d/%s", lp, f); return ui.zones.at(k); };
    const int kN = 64;
    const long take = 48000, eraseAt = 160000, clearAt = 220000, total = 260000;
    std::vector<float> in(kN), sum(kN);
    std::vector<double> phase(kN);
    double masterLen = 0.0, ph = 0.0, eraseStep = 0.0, clearStep = 0.0, toneStep = 0.0;
    float prevSum = 0.0f, prevIn = 0.0f, clearAll = 0.0f;
    int turnsWhileItFades = 0;
    for (long base = 0; base < total; base += kN) {
        if (base == 1024) { *zone(0, "rec") = 1; *zone(1, "rec") = 1; }
        if (base == 1024 + take) { *zone(0, "rec") = 0; *zone(1, "rec") = 0; *zone(0, "play") = 1; *zone(1, "play") = 1; masterLen = take; }
        if (base == eraseAt) { *zone(0, "erase") = 1; *zone(0, "play") = 0; }
        if (base == eraseAt + 3200) *zone(0, "erase") = 0;
        clearAll = (base >= clearAt && base < clearAt + 3200) ? 1.0f : 0.0f;
        const bool theGridGoesWithTheLoops = base >= clearAt;
        if (theGridGoesWithTheLoops) masterLen = ph = 0.0;
        for (int i = 0; i < kN; i++) {
            const long t = base + i;
            in[i] = 0.3f * (float)std::sin(2.0 * M_PI * 220.37 * t / 48000.0) + 0.2f * (float)std::sin(2.0 * M_PI * 331.21 * t / 48000.0);
            if (std::fabs(in[i] - prevIn) > toneStep) toneStep = std::fabs(in[i] - prevIn);
            prevIn = in[i];
            if (masterLen > 0.0) { ph += 1.0; if (ph >= masterLen) ph -= masterLen; }
            phase[i] = ph;
        }
        aloop::LoopEngine::Inputs li{ in.data(), phase.data(), clearAll, 1.0f, 1.0f, (float)masterLen, 0.0f, 4.0f, 0.0f };
        engine.compute(kN, li, sum.data(), nullptr);
        for (int i = 0; i < kN; i++) {
            const long t = base + i;
            const double step = std::fabs(sum[i] - prevSum);
            if (t >= eraseAt - 64 && t < eraseAt + 1024 && step > eraseStep) eraseStep = step;
            if (t >= clearAt - 64 && t < clearAt + 1024 && step > clearStep) clearStep = step;
            if (t > clearAt && t < clearAt + 200 && sum[i] * prevSum < 0.0f) turnsWhileItFades++;
            prevSum = sum[i];
        }
    }
    const bool fades = eraseStep < 0.05 && clearStep < 0.05, readsOn = turnsWhileItFades > 0;
    printf("tone's own largest step %.5f; loop sum step at erase %.5f, at CLEAR_ALL %.5f (limit 0.05): %s\n", toneStep, eraseStep, clearStep, fades ? "PASS" : "FAIL");
    printf("zero crossings while it fades %d (at least 1): %s\n", turnsWhileItFades, readsOn ? "PASS" : "FAIL");
    return fades && readsOn ? 0 : 1;
}

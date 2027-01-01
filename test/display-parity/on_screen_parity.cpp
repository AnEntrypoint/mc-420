#include "display/gui.h"
#include "display/status.h"
#include "display/text_layout.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace aloop;

static float pick(std::mt19937& rng, std::initializer_list<float> edges, float lo, float hi) {
    if (rng() % 3 == 0) { auto it = edges.begin(); std::advance(it, rng() % edges.size()); return *it; }
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

static DisplayStatus randomStatus(std::mt19937& rng) {
    DisplayStatus s;
    s.transport = (Transport)(rng() % 4);
    s.phraseBeats = (int)(rng() % 3 == 0 ? 0 : rng() % 70);
    s.beat = s.phraseBeats ? (int)(rng() % (unsigned)s.phraseBeats) + 1 : 0;
    s.phrase01 = s.phraseBeats ? std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) : 0.0f;
    s.recLooper = (int)(rng() % 21) - 1;
    s.recSeconds = pick(rng, {0.0f, 0.05f, 0.15f, 9.95f, 12.25f}, 0.0f, 60.0f);
    s.bpm = rng() % 4 == 0 ? 0.0 : (double)pick(rng, {120.05f, 119.95f, 99.95f, 1.05f, 300.0f}, 1.01f, 300.0f) + (double)(rng() % 1000) * 1e-9;
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        LooperCell& l = s.loopers[i];
        l.state = (LooperState)(rng() % 4);
        l.level = pick(rng, {0.0f, 0.0039f, 0.00399f, 0.004f, 1500.0f / 32768.0f, 8000.0f / 32768.0f, 1.0f}, 0.0f, 1.0f);
        l.progress = pick(rng, {0.0f, 1.0f, 0.5f, 1.0f / 38.0f}, 0.0f, 1.0f);
        if (l.state != LooperState::Empty) s.loopsWithContent++;
    }
    s.fxBank = (int)(rng() % 3);
    s.granulator = rng() & 1; s.synth = rng() & 1; s.shift = rng() & 1; s.muted = rng() & 1;
    s.usbRec = rng() & 1; s.quantAll = rng() & 1; s.inputRec[0] = rng() & 1; s.inputRec[1] = rng() & 1;
    s.linkPeers = (int)(rng() % 4);
    s.keyHarmony = rng() % 2 ? 0 : (int)(rng() % 13 | (rng() % 2) << 4 | (rng() % 8) << 5 | (rng() % 12) << 8);
    s.barsToTheDrop = rng() % 2 ? 0 : (int)(rng() % 18);
    s.inLevel = pick(rng, {0.0f, 0.0039f, 0.00398f, 0.00399f, 0.004f, 0.01f, 1.0f}, 0.0f, 1.0f);
    s.outLevel = pick(rng, {0.0f, 0.0039f, 0.00398f, 0.00399f, 0.004f, 0.01f, 1.0f}, 0.0f, 1.0f);
    s.cpuPct = pick(rng, {0.0f, 89.99f, 90.0f, 90.01f, 99.9f, 100.0f}, 0.0f, 100.0f);
    s.xruns = rng() % 5;
    s.poolFreePct = pick(rng, {0.0f, 4.99f, 5.0f, 5.01f, 100.0f}, 0.0f, 100.0f);
    s.alertLevel = (AlertLevel)(rng() % 3);
    if (s.alertLevel != AlertLevel::None) {
        snprintf(s.alert, sizeof s.alert, "%s", rng() & 1 ? "NO AUDIO" : "XRUN 12345678901");
        if (rng() & 1) snprintf(s.alert, sizeof s.alert, "%s", "CPU 95%");
    }
    s.blink = rng() & 1;
    return s;
}

static bool sameCanvas(const Canvas& a, const Canvas& b) { return std::memcmp(a.pixels(), b.pixels(), (size_t)a.width() * (size_t)a.height()) == 0; }

int main() {
    std::mt19937 rng(2026);
    int mismatches = 0;
    const int trials = 200000;
    const int textSizes[][2] = {{8, 1}, {16, 1}, {16, 2}, {20, 2}, {20, 3}, {20, 4}, {40, 2}, {16, 4}};
    Canvas g1(kGuiWidth, kGuiHeight), g2(kGuiWidth, kGuiHeight), o1(128, 64), o2(128, 64), p1(128, 32), p2(128, 32);
    for (int n = 0; n < trials; n++) {
        const DisplayStatus s = randomStatus(rng);
        const DisplayStatus v = onScreen(s);
        drawGui(s, g1); drawGui(v, g2);
        drawCompact(s, o1); drawCompact(v, o2);
        drawCompact(s, p1); drawCompact(v, p2);
        bool same = sameCanvas(g1, g2) && sameCanvas(o1, o2) && sameCanvas(p1, p2);
        for (auto& sz : textSizes) same = same && layoutText(s, sz[0], sz[1]) == layoutText(v, sz[0], sz[1]);
        if (!same && mismatches++ < 5) printf("mismatch at trial %d\n", n);
        if (!(onScreen(v) == v)) { printf("onScreen not idempotent at %d\n", n); mismatches++; }
    }
    printf("render parity: %d trials, %d mismatches (GUI 320x180, OLED 128x64 and 128x32, text 8 sizes)\n", trials, mismatches);

    DisplayStatus idleBase;
    idleBase.transport = Transport::Stopped;
    for (int i = 0; i < 3; i++) { idleBase.loopers[i].state = LooperState::Stopped; idleBase.loopers[i].progress = 0.3f * (float)i; }
    idleBase.loopsWithContent = 3;
    idleBase.bpm = 120.00000123;
    idleBase.phraseBeats = 8; idleBase.beat = 3; idleBase.phrase01 = 0.3f;
    int rawDraws = 0, newDraws = 0;
    DisplayStatus prevRaw, prevNew;
    for (int f = 0; f < 1000; f++) {
        DisplayStatus s = idleBase;
        s.cpuPct = 10.0f + std::uniform_real_distribution<float>(0.0f, 0.95f)(rng);
        s.inLevel = std::uniform_real_distribution<float>(0.0f, 0.0035f)(rng);
        s.outLevel = std::uniform_real_distribution<float>(0.0f, 0.0035f)(rng);
        s.blink = f & 1;
        s.bpm = 120.0 + std::uniform_real_distribution<double>(-1e-6, 1e-6)(rng);
        const DisplayStatus v = onScreen(s);
        if (f == 0 || !(s == prevRaw)) rawDraws++;
        if (f == 0 || !(v == prevNew)) newDraws++;
        prevRaw = s; prevNew = v;
    }
    printf("idle frames drawn out of 1000: every frame %d, changed only %d\n", rawDraws, newDraws);
    return mismatches ? 1 : 0;
}

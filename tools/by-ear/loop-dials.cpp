#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/loop_space.h"
#include "../../src/dsp/sample_pool.h"
#include "material.h"

#include <cstring>
#include <map>
#include <memory>

using namespace aloop;
using namespace by_ear;

namespace {
constexpr float kRoomForEchoes = 0.7f;

struct Controls {
    std::map<std::string, float*> zones[LoopEngine::kLoopers];
    int at = -1;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) at = std::atoi(n + 6); }
    void closeBox() {}
    void add(const char* n, float* z) { if (at >= 0) zones[at][n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

struct Loop {
    SamplePool pool;
    std::unique_ptr<LoopEngine> engine;
    Controls ui;
    LoopStrip strip;
    LoopSends sends{ kN };
    LoopSpace space;
    DubSpaceDials dials;
    double at = 0.0;

    explicit Loop(const Sound& material) {
        pool.init(32u << 20);
        engine = std::make_unique<LoopEngine>(&pool);
        engine->buildUserInterface(&ui);
        space.init((int)kRate, kN);
        dials.time = (float)(0.75 * kBeat / kRate);
        *ui.zones[0].at("play") = *ui.zones[0].at("rec") = 1.0f;
        run(material, kBar);
        *ui.zones[0].at("finishtarget") = (float)kBar;
        *ui.zones[0].at("finishreq") = 1.0f;
        *ui.zones[0].at("rec") = 0.0f;
        run(material, kBar);
    }

    Sound run(const Sound& in, int frames, const std::function<void(double)>& hand = [](double) {}) {
        Sound heard;
        for (int from = 0; from < frames; from += kN) {
            hand((double)from / kBar);
            double phase[kN];
            float x[kN], out[kN];
            for (int i = 0; i < kN; i++, at += 1.0) {
                phase[i] = std::fmod(at, (double)kBar);
                x[i] = in[(size_t)std::fmod(at, (double)kBar)];
            }
            engine->compute(kN, { x, phase, 0.0f, 1.0f, 1.0f, (float)kBar, 0.0f, 4.0f, 0.0f, nullptr, &strip, &sends }, out, nullptr);
            space.addTo(out, sends, kN, dials);
            heard.insert(heard.end(), out, out + kN);
        }
        return heard;
    }
};
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const std::string into = std::string(argv[1]) + "/loop-";
    const Sound none((size_t)kBar, 0.0f);
    const std::vector<Sound> sounds = { pad(), bass(), drumBreak(), fullLoop() };
    const struct { LoopValue value; float places[3]; } dials[] = {
        { LoopValue::Filter, { 0.3f, 0.15f, 0.8f } }, { LoopValue::Decay, { 0.6f, 0.3f, 0.05f } }, { LoopValue::Start, { 0.2f, 0.4f, 0.8f } },
        { LoopValue::Pitch, { 0.5f - 5.0f / 24.0f, 0.5f + 7.0f / 24.0f, 1.0f } }, { LoopValue::Drive, { 0.3f, 0.6f, 1.0f } }, { LoopValue::Delay, { 0.3f, 0.5f, 0.75f } }, { LoopValue::Reverb, { 0.3f, 0.6f, 1.0f } },
    };
    const auto keep = [&](Sound x, const char* name) {
        for (float& each : x) each *= kRoomForEchoes;
        save(x, into + name + ".wav");
    };
    for (const auto& dial : dials) {
        Sound all;
        for (const Sound& sound : sounds) {
            Loop loop(sound);
            const auto add = [&](const Sound& x) { all.insert(all.end(), x.begin(), x.end()); };
            add(loop.run(none, kBar));
            for (const float place : dial.places) {
                loop.strip.set(0, dial.value, place);
                add(loop.run(none, kBar));
            }
        }
        keep(all, kLoopValueNames[(int)dial.value]);
    }
    Sound together;
    for (const Sound& sound : { sounds[2], sounds[0] }) {
        Loop loop(sound);
        const Sound x = loop.run(none, 6 * kBar, [&](double bar) {
            const double within = bar - std::floor(bar);
            loop.strip.set(0, LoopValue::Filter, (float)(0.5 - 0.35 * std::sin(3.14159265 * within)));
            loop.strip.set(0, LoopValue::Start, bar >= 2.0 && within > 0.75 ? 0.4f : 0.0f);
            loop.strip.set(0, LoopValue::Pitch, bar >= 4.0 && within > 0.5 ? 0.5f + 3.0f / 24.0f : 0.5f);
            loop.strip.set(0, LoopValue::Delay, within > 0.85 ? 0.6f : 0.0f);
        });
        together.insert(together.end(), x.begin(), x.end());
    }
    keep(together, "moving");
    return 0;
}

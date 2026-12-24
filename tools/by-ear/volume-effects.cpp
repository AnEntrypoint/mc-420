#include "../../src/dsp/live_volume.h"
#include "material.h"

using namespace aloop;
using namespace by_ear;

namespace {
struct Player {
    VolumeEffects effects;
    LiveVolume live{ kN };
    Sound out;
    double at = 0.0;
    void amounts(const std::vector<float>& a) { for (int s = 0; s < kVolumeEffects; s++) effects.set(kLiveEffectsHost, s, a[(size_t)s]); }
    void play(const Sound& loop, int bars) {
        effects.switchLive(true);
        const double end = at + (double)bars * kBar;
        while (at < end) {
            at += kN;
            live.beat({ 4.0 * kBar, kBeat }, std::fmod(at - 1.0, 4.0 * kBar), kN);
            Sound take(kN), audience(kN), beside(kN, 0.0f);
            for (int i = 0; i < kN; i++) take[(size_t)i] = loop[(size_t)((int64_t)(at - kN + i) % kBar)];
            Sound cue = take;
            audience = take;
            live.shapeWhatIsHeard(effects, take.data(), cue.data(), audience.data(), beside.data(), kN);
            out.insert(out.end(), cue.begin(), cue.end());
        }
    }
};
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const std::string into = std::string(argv[1]) + "/volume-";
    const std::vector<Sound> sounds = { pad(), bass(), drumBreak(), fullLoop() };
    for (int s = 0; s < kVolumeEffects; s++) {
        Player p;
        for (const Sound& sound : sounds)
            for (const float amount : { 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f }) {
                std::vector<float> a(kVolumeEffects, 0.0f);
                a[(size_t)s] = amount;
                p.amounts(a);
                p.play(sound, 1);
            }
        save(p.out, into + kVolumeEffectNames[s] + ".wav");
    }
    const struct { const char* name; int sound; std::vector<float> amounts; } mixtures[] = {
        { "mix-pad", 0, { 0.45f, 0.0f, 0.0f, 0.0f, 0.0f, 0.4f, 0.0f, 0.6f } },
        { "mix-bass", 1, { 0.0f, 0.0f, 0.0f, 0.75f, 0.0f, 0.45f, 0.0f, 0.0f } },
        { "mix-full", 3, { 0.55f, 0.35f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.35f } },
    };
    for (const auto& m : mixtures) {
        Player p;
        p.amounts(std::vector<float>(kVolumeEffects, 0.0f));
        p.play(sounds[(size_t)m.sound], 2);
        p.amounts(m.amounts);
        p.play(sounds[(size_t)m.sound], 4);
        save(p.out, into + m.name + ".wav");
    }
    return 0;
}

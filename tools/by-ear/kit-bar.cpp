#include "coded_kits.h"
#include "storage/performance_store.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <vector>

using aloop::Sampler;

int main(int count, char** given) {
    if (count != 4) {
        std::fprintf(stderr, "kit-bar KIT-FOLDER HITS OUT.wav, a line of HITS is: frame key strength\n");
        return 2;
    }
    constexpr int kBlock = 64, kTail = 2 * Sampler::SR;
    auto bank = std::make_unique<Sampler::Bank>();
    bank->reserve(&aloop::samplePool());
    aloop::CodedKitRenderer renderer;
    aloop::CodedKitPlayer player;
    aloop::SamplerSound sound;
    if (!aloop::readKit(given[1], Sampler::SR, *bank, sound, nullptr, &renderer)) return 1;
    auto sampler = std::make_unique<Sampler>();
    sampler->setCodedPlayer(&player);
    sampler->playBank(*bank);
    struct Hit { long at; int key, strength; };
    std::vector<Hit> hits;
    std::ifstream in(given[2]);
    for (Hit h; in >> h.at >> h.key >> h.strength;) hits.push_back(h);
    if (hits.empty()) return 1;
    std::vector<float> out((size_t)((hits.back().at + kTail) / kBlock * kBlock), 0.0f);
    size_t next = 0;
    for (long at = 0; at < (long)out.size(); at += kBlock) {
        std::vector<Sampler::TimedNote> notes;
        for (; next < hits.size() && hits[next].at < at + kBlock; next++)
            notes.push_back(Sampler::TimedNote{ (int)(hits[next].at - at), true, (uint8_t)(Sampler::BASE_NOTE + hits[next].key), (uint8_t)hits[next].strength });
        sampler->renderInto(out.data() + at, kBlock, notes.data(), (int)notes.size());
    }
    aloop::SaveProgress progress;
    aloop::WavWriter wav(given[3], Sampler::SR, false, (uint32_t)out.size(), &progress);
    for (const float v : out) wav.put(v * 32768.0f);
    return wav.finish() ? 0 : 1;
}

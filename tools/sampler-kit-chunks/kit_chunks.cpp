#include "storage/performance_store.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace aloop;

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "assets/factory-kits";
    const int sampleRate = 48000;
    const double chunkMegabytes = (double)(sizeof(float) * SamplePool::kChunkSamples) / 1e6;
    samplePoolConfigure((size_t)256 << 20);
    SamplePool& pool = samplePool();
    std::vector<std::unique_ptr<Sampler::Bank>> kept;
    uint32_t total = 0;
    int unread = 0;
    for (const char* kit : kFactoryKitNames) {
        auto bank = std::make_unique<Sampler::Bank>();
        bank->reserve(&pool);
        SamplerSound sound;
        const uint32_t freeBefore = pool.freeChunks();
        const bool read = readKit(root + "/" + kit, sampleRate, *bank, sound);
        const uint32_t used = freeBefore - pool.freeChunks();
        int clips = bank->chrom.loaded ? 1 : 0;
        for (const Sampler::Clip& d : bank->drum) clips += d.loaded ? 1 : 0;
        std::printf("%-11s %2d clips %6u chunks %6.1f MB%s\n", kit, clips, used, used * chunkMegabytes, read ? "" : "  NOT READ");
        unread += read ? 0 : 1;
        total += used;
        kept.push_back(std::move(bank));
    }
    std::printf("TOTAL %u chunks %.1f MB\n", total, total * chunkMegabytes);
    return unread == 0 && total > 0 ? 0 : 1;
}

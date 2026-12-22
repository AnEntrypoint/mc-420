#include "storage/performance_store.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

using namespace aloop;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: kit-wait <kit folder pattern> <seconds> [present]\n");
        return 2;
    }
    const std::string kits = argv[1];
    const double limitSeconds = std::atof(argv[2]);
    const bool kitsAlreadyThere = argc > 3 && std::string(argv[3]) == "present";
    constexpr int kBlockFrames = 480;
    constexpr int kSampleRate = 48000;
    constexpr int kCallsForOneSecond = kSampleRate / kBlockFrames;
    constexpr int kCallsIfCountedAs64 = kSampleRate / (LoopEngine::kSteadyBlock / 2);
    samplePoolConfigure(128u << 20);
    auto loops = std::make_unique<LoopEngine>(&samplePool());
    PerformanceStore store("/nonexistent-drive", kSampleRate, { kits });
    const auto began = std::chrono::steady_clock::now();
    auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    const uint32_t all = (1u << kFactoryKits) - 1u;
    int calls = 0;
    while (store.kitsReady() != all && seconds() < limitSeconds) {
        store.captureBlock(*loops, nullptr, 0.0, kBlockFrames);
        calls++;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::printf("kits ready %#x after %.1f s and %d blocks of %d frames\n", store.kitsReady(), seconds(), calls, kBlockFrames);
    if (store.kitsReady() != all) return 1;
    if (kitsAlreadyThere && (calls < kCallsForOneSecond || calls >= kCallsIfCountedAs64)) {
        std::printf("the kit delay should end after %d blocks of %d frames, well before %d\n", kCallsForOneSecond, kBlockFrames, kCallsIfCountedAs64);
        return 1;
    }
    return 0;
}

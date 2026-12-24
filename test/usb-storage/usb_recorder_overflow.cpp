#include "storage/usb_recorder.h"

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

static std::atomic<bool> g_driveStalled{false};
static std::atomic<bool> g_drainInsideStalledWrite{false};

extern "C" ssize_t __real_write(int fd, const void* data, size_t bytes);

extern "C" ssize_t __wrap_write(int fd, const void* data, size_t bytes) {
    while (fd > 2 && g_driveStalled.load()) {
        g_drainInsideStalledWrite.store(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    g_drainInsideStalledWrite.store(false);
    return __real_write(fd, data, bytes);
}

namespace {

constexpr int kBlock = 128;
constexpr int kBlockStride = 7;
constexpr int kValueSpan = 32000;
constexpr float kFullScale = 32767.0f;

int16_t sampleValue(int block, int frame) { return (int16_t)((block * kBlockStride + frame) % kValueSpan); }

std::vector<float> blockSamples(int block) {
    std::vector<float> out(kBlock);
    for (int j = 0; j < kBlock; j++) out[(size_t)j] = ((float)sampleValue(block, j) + 0.5f) / kFullScale;
    return out;
}

template <typename Done>
bool waitUntil(Done done) {
    for (int tries = 0; tries < 2000; tries++) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

int failures = 0;

void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

}

int main(int argc, char** argv) {
    const std::string mount = argc > 1 ? argv[1] : "/dev/shm";
    constexpr int kBefore = 100;
    constexpr int kSurplus = 40;
    constexpr int kAfter = 200;
    constexpr int kControlTicks = 2000;
    std::vector<int> pushed;
    std::vector<int> accepted;
    int nextBlock = 0;
    uint64_t droppedBlocks = 0;
    uint64_t droppedSamples = 0;
    int ticksWhileStalled = 0;
    bool stalledThroughTicks = true;
    {
        aloop::UsbRecorder rec(mount, 48000, 60, 2);
        rec.start();
        if (!waitUntil([&] { return rec.recording(); })) { printf("FAIL the recorder never started\n"); return 1; }
        const int ringBlocks = (int)(rec.ringCapacity() / kBlock);
        auto push = [&](bool expectRoom) {
            const std::vector<float> s = blockSamples(nextBlock);
            const uint64_t before = rec.overruns();
            rec.pushBlock(s.data(), kBlock);
            if (rec.overruns() == before) accepted.push_back(nextBlock);
            else if (expectRoom) failures++;
            pushed.push_back(nextBlock++);
        };
        for (int b = 0; b < kBefore; b++) push(true);
        rec.requestDrain();
        check(waitUntil([&] { return rec.bufferedSamples() == 0; }), "the drain thread empties the ring on request");

        g_driveStalled.store(true);
        push(true);
        rec.requestDrain();
        check(waitUntil([&] { return g_drainInsideStalledWrite.load(); }), "the drain thread is held inside a stalled write");
        for (int b = 0; b < ringBlocks - 1 + kSurplus; b++) push(false);
        for (int t = 0; t < kControlTicks; t++) {
            rec.poll();
            (void)rec.recording();
            (void)rec.overruns();
            if (!g_drainInsideStalledWrite.load()) stalledThroughTicks = false;
            ticksWhileStalled++;
        }
        droppedBlocks = rec.overruns();
        droppedSamples = rec.droppedSamples();
        g_driveStalled.store(false);
        rec.requestDrain();
        check(waitUntil([&] { return rec.bufferedSamples() == 0; }), "the drain catches up once the drive answers");

        for (int b = 0; b < kAfter; b++) push(true);
        rec.requestDrain();
        check(waitUntil([&] { return rec.bufferedSamples() == 0; }), "the blocks after the overflow drain");
        check(rec.recording(), "recording continues through the overflow");
    }
    check(ticksWhileStalled == kControlTicks && stalledThroughTicks, "every control tick completes while the drive write is stalled");
    check(droppedBlocks == (uint64_t)kSurplus, "each incoming block past a full ring is dropped and counted");
    check(droppedSamples == (uint64_t)kSurplus * kBlock, "dropped samples are counted");

    FILE* f = fopen((mount + "/aloop-rec/aloop_chunk_00.wav").c_str(), "rb");
    if (!f) { printf("FAIL no chunk file\n"); return 1; }
    std::vector<int16_t> got;
    fseek(f, 44, SEEK_SET);
    int16_t s;
    while (fread(&s, sizeof s, 1, f) == 1) got.push_back(s);
    fclose(f);

    std::vector<int16_t> want;
    for (int b : accepted) for (int j = 0; j < kBlock; j++) want.push_back(sampleValue(b, j));
    check(got == want, "the file holds exactly the accepted blocks, in order");

    std::vector<int> blocksInFile;
    bool everyBlockWhole = got.size() % kBlock == 0;
    for (size_t at = 0; at + kBlock <= got.size(); at += kBlock) {
        const int first = got[at];
        const int b = first / kBlockStride;
        for (int j = 0; j < kBlock; j++) if (got[at + (size_t)j] != sampleValue(b, j)) everyBlockWhole = false;
        blocksInFile.push_back(b);
    }
    int gaps = 0;
    int repeats = 0;
    int gapLength = 0;
    for (size_t i = 1; i < blocksInFile.size(); i++) {
        const int step = blocksInFile[i] - blocksInFile[i - 1];
        if (step <= 0) repeats++;
        if (step > 1) { gaps++; gapLength = step - 1; }
    }
    printf("blocks pushed %zu in file %zu gaps %d gap length %d repeats %d\n", pushed.size(), blocksInFile.size(), gaps, gapLength, repeats);
    check(everyBlockWhole, "every block in the file is whole");
    check(repeats == 0, "no sample is written twice");
    check(gaps == 1 && gapLength == kSurplus, "the overflow leaves exactly one gap, as long as the dropped blocks");
    if (system(("rm -rf '" + mount + "/aloop-rec'").c_str()) != 0) return 2;
    return failures == 0 ? 0 : 1;
}

#include "dsp/rt_arena.h"
#include "dsp/surge_synth.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

namespace {

constexpr int kBlock = 64;
constexpr int kCalls = 480;
constexpr float kRate = 48000.0f;
constexpr long kPeriodNs = 1333333;
constexpr long kStallNs = 1800000;
constexpr uint32_t kStallJob = 10;
constexpr uint32_t kSeed = 7570;
constexpr float kSilentSends = 0.0f;

void scriptEvents(aloop::SurgeSynth& s, int call) {
    if (call == 0) { s.noteOn(60, 100); s.noteOn(67, 100); }
    if (call == 120) { s.noteOff(60); s.noteOn(72, 90); }
    if (call == 240) { s.noteOff(67); s.noteOff(72); }
    if (call == 300) s.noteOn(55, 110);
}

struct Run {
    std::vector<float> out;
    uint32_t late = 0;
    bool ready = false;
};

Run run(int depth, bool waitForWorker, long stallNs, float space) {
    Run r;
    aloop::SurgeSynth s;
    s.setDepth(depth);
    s.setRandomSeed(kSeed);
    if (!s.init(kRate, 4)) return r;
    s.setEngaged(true);
    if (space >= 0.0f) s.setDial(0, 7, space);
    s.setWaitForWorker(waitForWorker);
    if (stallNs > 0) s.setWorkerStall(kStallJob, stallNs);
    if (!s.startWorker(-1, 0, kBlock)) return r;
    r.out.assign((size_t)kBlock * kCalls, 0.0f);
    timespec next{};
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (int c = 0; c < kCalls; c++) {
        scriptEvents(s, c);
        s.render(&r.out[(size_t)c * kBlock], kBlock);
        next.tv_nsec += kPeriodNs;
        if (next.tv_nsec >= 1000000000L) {
            next.tv_sec += 1;
            next.tv_nsec -= 1000000000L;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
    }
    r.late = s.lateBlocks();
    r.ready = true;
    return r;
}

double rmsOf(const std::vector<float>& v) {
    double acc = 0.0;
    for (float x : v) acc += (double)x * x;
    return std::sqrt(acc / (double)v.size());
}

int dump(int depth, const char* path, float space) {
    Run r = run(depth, true, 0, space);
    if (!r.ready) return 1;
    FILE* f = std::fopen(path, "wb");
    if (!f) return 1;
    const size_t written = std::fwrite(r.out.data(), sizeof(float), r.out.size(), f);
    std::fclose(f);
    printf("synth-lookahead: dump depth %d rms %.5f late %u -> %s\n", depth, rmsOf(r.out), r.late, path);
    return written == r.out.size() ? 0 : 1;
}

int stallCheck() {
    Run s1 = run(1, false, kStallNs, -1.0f);
    Run s2 = run(2, false, kStallNs, -1.0f);
    Run base2 = run(2, false, 0, -1.0f);
    if (!s1.ready || !s2.ready || !base2.ready) {
        printf("synth-lookahead: FAIL could not start the paced runs\n");
        return 1;
    }
    printf("synth-lookahead: paced baseline late: depth-2 %u\n", base2.late);
    const bool ok = s1.late >= 1 && s2.late == 0;
    printf("synth-lookahead: (b) worker stall %.1f ms on job %u: depth-1 late %u, depth-2 late %u: %s\n", kStallNs / 1e6, kStallJob, s1.late, s2.late, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

}

int main(int argc, char** argv) {
    aloop::rtarena::init((size_t)16 << 20);
    if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "dump") == 0) {
        const float space = argc == 5 ? (float)std::atof(argv[4]) : kSilentSends;
        return dump(std::atoi(argv[2]), argv[3], space);
    }
    if (argc != 1) {
        printf("usage: surge_lookahead | surge_lookahead dump <depth> <file> [space]\n");
        return 2;
    }
    const int rc = stallCheck();
    printf("synth-lookahead: %s\n", rc ? "FAIL" : "PASS");
    return rc;
}

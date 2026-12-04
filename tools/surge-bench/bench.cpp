#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "dsp/rt_arena.h"
#include "dsp/surge_synth.h"

struct Run {
    double nsPerBlock = 0.0;
    double worstBlockUs = 0.0;
    double rms = 0.0;
    double peak = 0.0;
    bool finite = true;
};

static std::vector<float> g_buf;

static Run render(aloop::SurgeSynth& s, int block, int blocks) {
    std::vector<float>& buf = g_buf;
    Run r;
    double sum = 0.0;
    long n = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; b++) {
        auto a = std::chrono::steady_clock::now();
        s.render(buf.data(), block);
        auto e = std::chrono::steady_clock::now();
        double us = std::chrono::duration<double, std::micro>(e - a).count();
        if (us > r.worstBlockUs) r.worstBlockUs = us;
        for (float x : buf) {
            if (!std::isfinite(x)) r.finite = false;
            sum += (double)x * x;
            n++;
            if (std::fabs(x) > r.peak) r.peak = std::fabs(x);
        }
    }
    auto t1 = std::chrono::steady_clock::now();
    r.nsPerBlock = std::chrono::duration<double, std::nano>(t1 - t0).count() / blocks;
    r.rms = std::sqrt(sum / (double)(n ? n : 1));
    return r;
}

int main(int argc, char** argv) {
    int voices = argc > 1 ? atoi(argv[1]) : 8;
    int block = argc > 2 ? atoi(argv[2]) : 32;
    float sr = argc > 3 ? (float)atof(argv[3]) : 48000.0f;
    aloop::rtarena::init((size_t)(argc > 4 ? atoi(argv[4]) : 16) << 20);
    aloop::SurgeSynth s;
    if (!s.init(sr, voices)) {
        fprintf(stderr, "init failed\n");
        return 1;
    }
    g_buf.assign((size_t)block, 0.0f);
    if (argc > 5 && atoi(argv[5]) > 0) s.startWorker(-1, 0, block);
    s.setWaitForWorker(true);
    s.setEngaged(true);
    int blocksPerSec = (int)(sr / (float)block);
    double budgetNs = 1e9 * block / sr;
    static const int chord[8] = {48, 55, 60, 64, 67, 71, 74, 79};
    int failures = 0;
    double worstNs = 0.0;
    printf("engine  ns/block  %%budget  worst_us  rms     peak   voices\n");
    for (int e = 0; e < aloop::SurgeSynth::kEngines; e++) {
        s.setDial(0, 0, (e + 0.5f) / aloop::SurgeSynth::kEngines);
        render(s, block, blocksPerSec / 4);
        for (int v = 0; v < voices && v < 8; v++) s.noteOn(chord[v], 100);
        render(s, block, blocksPerSec / 10);
        uint64_t f0 = aloop::rtarena::fallbacks();
        Run r = render(s, block, blocksPerSec);
        long allocs = (long)(aloop::rtarena::fallbacks() - f0);
        int heldVoices = s.activeVoices();
        int cap = s.voiceCap();
        float load = s.load();
        for (int v = 0; v < voices && v < 8; v++) s.noteOff(chord[v]);
        render(s, block, blocksPerSec);
        printf("%6d  %8.0f  %6.1f  %8.1f  %.4f  %.3f  %d  cap=%d load=%.2f allocs=%ld\n", e, r.nsPerBlock,
               100.0 * r.nsPerBlock / budgetNs, r.worstBlockUs, r.rms, r.peak, heldVoices, cap, load, allocs);
        if (!r.finite || r.rms < 1e-4 || allocs != 0) failures++;
        if (r.nsPerBlock > worstNs) worstNs = r.nsPerBlock;
    }
    s.setDial(0, 0, 0.03f);
    for (int l = 0; l < aloop::SurgeSynth::kLayers; l++) {
        for (int d = 0; d < aloop::SurgeSynth::kDials; d++) {
            for (int v = 0; v < voices && v < 4; v++) s.noteOn(chord[v], 100);
            uint64_t f0 = aloop::rtarena::fallbacks();
            bool finite = true;
            double peak = 0.0;
            for (int step = 0; step <= 16; step++) {
                s.setDial(l, d, step / 16.0f);
                Run r = render(s, block, blocksPerSec / 16);
                finite = finite && r.finite;
                if (r.peak > peak) peak = r.peak;
            }
            long allocs = (long)(aloop::rtarena::fallbacks() - f0);
            s.setDial(l, d, aloop::SurgeSynth::defaultDial(l, d));
            for (int v = 0; v < voices && v < 4; v++) s.noteOff(chord[v]);
            render(s, block, blocksPerSec);
            printf("dial %s%d %-13s sweep peak %.3f finite %d allocs %ld\n", l ? "B" : "A", d + 1,
                   aloop::SurgeSynth::dialName(l, d), peak, finite ? 1 : 0, allocs);
            if (!finite || allocs != 0) failures++;
        }
    }
    printf("worst engine %.0f ns per %d-sample block = %.1f %% of one core at %.0f Hz with %d voices\n", worstNs, block,
           100.0 * worstNs / budgetNs, sr, voices);
    printf("arena %zu of %zu bytes in use, %llu arena allocations, %llu fallbacks\n", aloop::rtarena::used(),
           aloop::rtarena::capacity(), (unsigned long long)aloop::rtarena::allocations(),
           (unsigned long long)aloop::rtarena::fallbacks());
    printf("governor shed %u voices\n", s.shedVoices());
    printf("surge-bench: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

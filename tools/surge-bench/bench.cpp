#include <atomic>
#include <chrono>
#include <thread>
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
static FILE* g_dump = nullptr;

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
        if (g_dump) fwrite(buf.data(), sizeof(float), buf.size(), g_dump);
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

constexpr int kDearestEngine = 12;

static void turnEveryPartUp(aloop::SurgeSynth& s) {
    using namespace aloop::synthpatch;
    s.setPatchDial(Width, 1.0f);
    s.setPatchDial(Motion, 0.7f);
    s.setPatchDial(Bite, 0.6f);
    s.setPatchDial(SubNoise, 0.1f);
    s.setPatchDial(Interval, atSemitones(7));
    s.setPatchDial(Reverb, 0.6f);
    s.setPatchDial(Delay, 0.5f);
    s.setPatchDial(Velocity, 0.5f);
    s.setPatchDial(PitchEnvelope, 0.55f);
    for (int target : {(int)ToPitch, (int)ToLevel, (int)ToBite, (int)ToWidth}) s.setPatchDial(target, 1.0f);
}

static int pacedRun(aloop::SurgeSynth& s, int voices, int block, float sr, int seconds) {
    s.setWaitForWorker(false);
    s.noteOn(60, 100);
    if (voices > 1) s.noteOn(67, 100);
    const auto period = std::chrono::nanoseconds((long long)(1e9 * block / sr));
    const long perSecond = (long)(sr / block);
    const long warm = perSecond;
    const long total = warm + (long)seconds * perSecond;
    auto next = std::chrono::steady_clock::now();
    uint32_t lateAtWarm = 0;
    int heldMax = 0;
    for (long b = 0; b < total; b++) {
        next += period;
        std::this_thread::sleep_until(next);
        s.render(g_buf.data(), block);
        if (b == warm) lateAtWarm = s.lateBlocks();
        if (b >= warm && s.activeVoices() > heldMax) heldMax = s.activeVoices();
    }
    uint32_t late = s.lateBlocks() - lateAtWarm;
    double blocks = (double)(total - warm);
    printf("paced voices=%d block=%d sr=%.0f seconds=%d blocks=%.0f late=%u late_per_s=%.2f late_pct=%.2f voices_held=%d cap=%d load=%.3f shed=%u\n",
           voices, block, sr, seconds, blocks, late, late / (double)seconds, 100.0 * late / blocks, heldMax, s.voiceCap(), s.load(), s.shedVoices());
    return 0;
}

int main(int argc, char** argv) {
    int voices = argc > 1 ? atoi(argv[1]) : 8;
    int block = argc > 2 ? atoi(argv[2]) : 32;
    float sr = argc > 3 ? (float)atof(argv[3]) : 48000.0f;
    aloop::rtarena::init((size_t)(argc > 4 ? atoi(argv[4]) : 16) << 20);
    aloop::SurgeSynth s;
    s.setRandomSeed(argc > 8 ? (uint32_t)atoi(argv[8]) : 1);
    if (!s.init(sr, voices)) {
        fprintf(stderr, "init failed\n");
        return 1;
    }
    g_buf.assign((size_t)block, 0.0f);
    s.setInlineProbe(false);
    if (argc > 5 && atoi(argv[5]) > 0) s.startWorker(-1, 0, block);
    s.setWaitForWorker(true);
    s.setEngaged(true);
    if (argc > 6 && atoi(argv[6]) > 0) return pacedRun(s, voices, block, sr, atoi(argv[6]));
    if (argc > 7) g_dump = fopen(argv[7], "wb");
    int blocksPerSec = (int)(sr / (float)block);
    double budgetNs = 1e9 * block / sr;
    static const int chord[8] = {48, 55, 60, 64, 67, 71, 74, 79};
    int failures = 0;
    double worstNs = 0.0;
    printf("engine  ns/block  %%budget  worst_us  rms     peak   voices\n");
    for (int e = 0; e <= aloop::SurgeSynth::kEngines; e++) {
        const bool everyPartSounds = e == aloop::SurgeSynth::kEngines;
        if (everyPartSounds) turnEveryPartUp(s);
        s.setDial(0, 0, ((everyPartSounds ? kDearestEngine : e) + 0.5f) / aloop::SurgeSynth::kEngines);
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
    s.soundAsItCame();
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
    if (g_dump) fclose(g_dump);
    printf("surge-bench: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

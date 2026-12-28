#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <pthread.h>
#include <sched.h>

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

static void costsUpToHereAreASegment() {
#if defined(__aarch64__)
    volatile unsigned long request[6] = {('C' & 0xffUL) << 24 | ('T' & 0xffUL) << 16, 0, 0, 0, 0, 0};
    __asm__ volatile("mov x3, xzr\n\tmov x4, %0\n\t"
                     "ror x12, x12, #3\n\tror x12, x12, #13\n\tror x12, x12, #51\n\tror x12, x12, #61\n\t"
                     "orr x10, x10, x10"
                     : : "r"(&request[0]) : "cc", "memory", "x3", "x4");
#endif
}

static void chooseEngine(aloop::SurgeSynth& s, int engine) {
    costsUpToHereAreASegment();
    s.setPatchDial(aloop::synthpatch::Engine, ((float)engine + 0.5f) / (float)aloop::SurgeSynth::kEngines);
}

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

static double slowestBlockUs(aloop::SurgeSynth& s, int block, int blocks) { return render(s, block, blocks).worstBlockUs; }

static int onsetRun(aloop::SurgeSynth& s, int voices, int block, float sr) {
    constexpr int kOnsets = 12;
    constexpr int kChord[8] = {48, 55, 60, 64, 67, 71, 74, 79};
    const int onsetBlocks = (int)(0.05f * sr / (float)block), secondBlocks = (int)(sr / (float)block);
    printf("slowest block in the 50 ms from a press, us; held: the slowest of a second of the held chord\n");
    printf("engine  note:first  later   chord:first  later   held\n");
    double worstNote = 0.0, worstChord = 0.0, worstHeld = 0.0;
    for (int e = 0; e < aloop::SurgeSynth::kEngines; e++) {
        chooseEngine(s, e);
        render(s, block, secondBlocks / 4);
        double first[2] = {0.0, 0.0}, later[2] = {0.0, 0.0}, held = 0.0;
        for (int chord = 0; chord < 2; chord++) {
            const int notes = chord ? std::min(voices, 8) : 1;
            for (int k = 0; k < kOnsets; k++) {
                for (int v = 0; v < notes; v++) s.noteOn(kChord[(v + (chord ? 0 : k)) % 8], 100);
                const double us = slowestBlockUs(s, block, onsetBlocks);
                if (k == 0) first[chord] = us;
                else later[chord] = std::max(later[chord], us);
                if (chord && k == 0) held = slowestBlockUs(s, block, secondBlocks);
                for (int v = 0; v < notes; v++) s.noteOff(kChord[(v + (chord ? 0 : k)) % 8]);
                render(s, block, secondBlocks / 4);
            }
        }
        printf("%6d  %10.1f %6.1f  %11.1f %6.1f  %5.1f\n", e, first[0], later[0], first[1], later[1], held);
        worstNote = std::max(worstNote, later[0]);
        worstChord = std::max(worstChord, later[1]);
        worstHeld = std::max(worstHeld, held);
    }
    printf("worst: note %.1f, chord %.1f, held %.1f us of a %.1f us block; arena fallbacks %llu\n", worstNote, worstChord, worstHeld, 1e6 * block / sr, (unsigned long long)aloop::rtarena::fallbacks());
    return 0;
}

struct Backlog {
    double worstUs = 0.0;
    double now = 0.0;
    std::vector<double> behind;
    void add(double costUs, double periodUs) {
        now = std::max(0.0, now - periodUs) + costUs;
        worstUs = std::max(worstUs, now);
        behind.push_back(now);
    }
    double p999() {
        if (behind.empty()) return 0.0;
        std::sort(behind.begin(), behind.end());
        return behind[std::min(behind.size() - 1, (size_t)(0.999 * (double)behind.size()))];
    }
};

static int backlogRun(aloop::SurgeSynth& s, int voices, int block, float sr) {
    constexpr int kPresses = 40, kBlocksAPress = 45, kBlocksToRelease = 12;
    constexpr int kChord[8] = {48, 55, 60, 64, 67, 71, 74, 79};
    constexpr int kStarts[] = {1, 2, 4, 8};
    const double periodUs = 1e6 * block / sr;
    s.keepEveryVoice();
    printf("a block's end after its start, us, with the blocks before it still to finish; %d chords of %d notes, struck again %.0f ms after the release\n", kPresses, std::min(voices, 8), kBlocksToRelease * periodUs / 1000.0);
    printf("engine  notes started a block: worst / p99.9\n");
    double worst[4] = {};
    for (int e = 0; e <= aloop::SurgeSynth::kEngines; e++) {
        const bool everyPartSounds = e == aloop::SurgeSynth::kEngines;
        if (everyPartSounds) turnEveryPartUp(s);
        chooseEngine(s, everyPartSounds ? kDearestEngine : e);
        render(s, block, 200);
        printf("%6d", e);
        for (int way = 0; way < 4; way++) {
            Backlog backlog;
            for (int k = 0; k < kPresses; k++) {
                int started = 0;
                for (int b = 0; b < kBlocksAPress; b++) {
                    for (int n = 0; n < kStarts[way] && started < std::min(voices, 8); n++, started++) s.noteOn(kChord[started] + k % 5, 100);
                    if (b == kBlocksAPress - kBlocksToRelease) for (int v = 0; v < 8; v++) s.noteOff(kChord[v] + k % 5);
                    backlog.add(slowestBlockUs(s, block, 1), periodUs);
                }
            }
            printf("   %d: %7.1f / %7.1f", kStarts[way], backlog.worstUs, backlog.p999());
            worst[way] = std::max(worst[way], backlog.worstUs);
            render(s, block, 400);
        }
        printf("\n");
    }
    printf("worst: 1: %.1f, 2: %.1f, 4: %.1f, 8: %.1f us; a block lasts %.1f us; arena fallbacks %llu\n", worst[0], worst[1], worst[2], worst[3], periodUs, (unsigned long long)aloop::rtarena::fallbacks());
    return 0;
}

static void onCore(int core, int priority) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    sched_param sp{};
    sp.sched_priority = priority;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) printf("no realtime priority here\n");
}

static int worstPlayingRun(aloop::SurgeSynth& s, int block, float sr, int depth, int seconds, int audioCore, int synthCore, int notesAChord, bool everyPartUp) {
    constexpr int kChord[8] = {48, 55, 60, 64, 67, 71, 74, 79};
    constexpr int kHeldBlocks = 60, kReleasedBlocks = 12;
    s.keepEveryVoice();
    s.setDepth(depth);
    if (!s.startWorker(synthCore, 70, block)) return 1;
    onCore(audioCore, 60);
    s.setWaitForWorker(false);
    if (everyPartUp) turnEveryPartUp(s);
    const auto period = std::chrono::nanoseconds((long long)(1e9 * block / sr));
    const long blocks = (long)(seconds * sr / block);
    auto next = std::chrono::steady_clock::now();
    int chords = 0;
    for (long b = 0; b < blocks; b++) {
        next += period;
        std::this_thread::sleep_until(next);
        const int at = (int)(b % (kHeldBlocks + kReleasedBlocks));
        const bool bySequencer = chords % 2 == 1;
        const int up = chords % 5, offset = (chords * 7) % block, notes = notesAChord ? notesAChord : 8;
        if (at == 0) {
            if (chords % 8 == 0) chooseEngine(s, chords % 16 == 0 ? kDearestEngine : chords / 8 % aloop::SurgeSynth::kEngines);
            for (int k = 0; k < notes; k++) bySequencer ? s.scheduleNoteOn(offset, kChord[k] + up, 100) : s.noteOn(kChord[k] + up, 100);
        }
        if (at == kHeldBlocks) {
            for (int k = 0; k < notes; k++) bySequencer ? s.scheduleNoteOff(offset, kChord[k] + up) : s.noteOff(kChord[k] + up);
            chords++;
        }
        s.render(g_buf.data(), block);
    }
    printf("depth %d, now %d: %d chords of %d, %s, by hand and by the sequencer in turn: late %u, least time to spare %.1f us, notes held back %u, load %.2f\n",
           depth, s.depth(), chords, notesAChord ? notesAChord : 8, everyPartUp ? "all parts up" : "plain engines", s.lateBlocks(), s.leastSpareUs(), s.notesHeldBack(), s.load());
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
    s.recallPatch(aloop::synthpatch::Patch::stateOf({ "", "", {}, 0 }));
    if (argc > 9 && atoi(argv[6]) == -3) {
        s.setEngaged(true);
        return worstPlayingRun(s, block, sr, atoi(argv[5]), atoi(argv[7]), atoi(argv[8]), atoi(argv[9]), argc > 10 ? atoi(argv[10]) : 8, argc <= 11 || atoi(argv[11]) != 0);
    }
    if (argc > 5 && atoi(argv[5]) > 0) s.startWorker(-1, 0, block);
    s.setWaitForWorker(true);
    s.setEngaged(true);
    if (argc > 6 && atoi(argv[6]) == -2) return backlogRun(s, voices, block, sr);
    if (argc > 6 && atoi(argv[6]) < 0) return onsetRun(s, voices, block, sr);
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
        chooseEngine(s, everyPartSounds ? kDearestEngine : e);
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
    costsUpToHereAreASegment();
    s.recallPatch(aloop::synthpatch::Patch::stateOf({ "", "", {}, 0 }));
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
            s.setDial(l, d, s.knobBase(l, d));
            for (int v = 0; v < voices && v < 4; v++) s.noteOff(chord[v]);
            render(s, block, blocksPerSec);
            printf("dial %s%d %-13s sweep peak %.3f finite %d allocs %ld\n", l ? "B" : "A", d + 1,
                   s.knobName(l, d), peak, finite ? 1 : 0, allocs);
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

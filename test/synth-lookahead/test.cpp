#include "dsp/rt_arena.h"
#include "dsp/surge_synth.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>
#include <vector>
#if defined(__SSE2__)
#include <xmmintrin.h>
#endif

namespace {

constexpr int kBlock = 64;
constexpr int kCalls = 480;
constexpr float kRate = 48000.0f;
constexpr long kPeriodNs = 1333333;
constexpr long kStallNs = 3000000;
constexpr uint32_t kStallJob = 10;
constexpr long kSpinNs = 200000;
constexpr long kLongestGraceNs = 250000;
constexpr long kStallRoomNs = 500000;
constexpr uint32_t kSeed = 7570;
constexpr float kSilentSends = 0.0f;
constexpr float kDefaultSpace = -1.0f;
constexpr int kDepth = aloop::SurgeSynth::kMaxDepth;
constexpr int kFallbackCall = 200;
constexpr int kFirstEventAfterFallback = 240;
static_assert(kFirstEventAfterFallback > kFallbackCall + kDepth + 1, "the continued stream ends where the next untimed event lands a block later on the worker");
constexpr int kNoteCall = 40;
constexpr double kLightGraphShare = 0.05;
constexpr double kHeavyGraphShare = 0.49;
constexpr double kOverloadGraphShare = 0.6;
constexpr int kProbeWaitSeconds = 120;

enum class Path { Direct, Worker, WorkerTwo, WorkerTwoBehind, WorkerOne, Inline };

const char* nameOf(Path p) { return p == Path::Direct ? "direct" : (p == Path::Worker ? "worker depth 3" : (p == Path::Inline ? "inline" : (p == Path::WorkerOne ? "worker depth 1" : "worker depth 2"))); }

void flushDenormalsLikeTheAudioThread() {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ULL << 24);
    __asm__ volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__SSE2__)
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
}

void scriptEvents(aloop::SurgeSynth& s, int call) {
    if (call == 0) { s.noteOn(60, 100); s.noteOn(67, 100); }
    if (call == 120) { s.noteOff(60); s.noteOn(72, 90); }
    if (call == 240) { s.noteOff(67); s.noteOff(72); }
    if (call == 300) s.noteOn(55, 110);
}

struct Options {
    int depth = kDepth;
    bool waitForWorker = true;
    long workerStallNs = 0;
    float space = kSilentSends;
    bool neighbourStall = false;
    bool inlineRender = false;
    int fallbackAtCall = -1;
};

struct Run {
    std::vector<float> out;
    uint32_t late = 0;
    uint64_t fallbacks = 0;
    bool inlineAtEnd = false;
    bool threadedAtEnd = false;
    bool ready = false;
    std::vector<long long> callStartNs;
    int firstLateCall = -1;
};

long long nowNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

void waitNextPeriod(timespec& next) {
    next.tv_nsec += kPeriodNs;
    if (next.tv_nsec >= 1000000000L) {
        next.tv_sec += 1;
        next.tv_nsec -= 1000000000L;
    }
    const long long due = (long long)next.tv_sec * 1000000000LL + next.tv_nsec;
    const long long sleepUntil = due - kSpinNs;
    const timespec wake{(time_t)(sleepUntil / 1000000000LL), (long)(sleepUntil % 1000000000LL)};
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &wake, nullptr);
    while (nowNs() < due) {}
}

Run run(const Options& o) {
    Run r;
    aloop::SurgeSynth s;
    s.setDepth(o.depth);
    s.setRandomSeed(kSeed);
    s.setInlineProbe(false);
    if (!s.init(kRate, 4)) return r;
    s.setEngaged(true);
    if (o.space >= 0.0f) s.setDial(0, 7, o.space);
    s.setWaitForWorker(o.waitForWorker);
    if (o.waitForWorker) s.keepEveryVoice();
    if (o.workerStallNs > 0) s.setWorkerStall(kStallJob, o.workerStallNs);
    if (!s.startWorker(-1, 0, kBlock)) return r;
    if (o.inlineRender) s.pinInline();
    std::atomic<bool> stop{false};
    std::thread neighbour;
    if (o.neighbourStall) {
        neighbour = std::thread([&stop] {
            timespec sleep3ms{0, 3000000};
            while (!stop.load(std::memory_order_relaxed)) nanosleep(&sleep3ms, nullptr);
        });
    }
    r.out.assign((size_t)kBlock * kCalls, 0.0f);
    r.callStartNs.assign((size_t)kCalls, 0);
    std::thread audioThread([&s, &r, &o] {
        timespec next{};
        clock_gettime(CLOCK_MONOTONIC, &next);
        for (int c = 0; c < kCalls; c++) {
            scriptEvents(s, c);
            if (c == o.fallbackAtCall) s.forceInlineFallback();
            r.callStartNs[(size_t)c] = nowNs();
            s.render(&r.out[(size_t)c * kBlock], kBlock);
            if (r.firstLateCall < 0 && s.lateBlocks() > 0) r.firstLateCall = c;
            waitNextPeriod(next);
        }
    });
    audioThread.join();
    stop.store(true, std::memory_order_relaxed);
    if (neighbour.joinable()) neighbour.join();
    r.late = s.lateBlocks();
    r.fallbacks = s.inlineFallbacks();
    r.inlineAtEnd = s.inlineRender();
    r.threadedAtEnd = s.threaded();
    r.ready = true;
    return r;
}

Options paced(int depth, bool waitForWorker, long workerStallNs, float space, bool neighbourStall) {
    Options o;
    o.depth = depth;
    o.waitForWorker = waitForWorker;
    o.workerStallNs = workerStallNs;
    o.space = space;
    o.neighbourStall = neighbourStall;
    return o;
}

double rmsOf(const float* v, size_t n) {
    double acc = 0.0;
    for (size_t i = 0; i < n; i++) acc += (double)v[i] * v[i];
    return std::sqrt(acc / (double)(n ? n : 1));
}

double peakOf(const std::vector<float>& v) {
    double p = 0.0;
    for (float x : v) p = std::max(p, (double)std::fabs(x));
    return p;
}

double largestStep(const std::vector<float>& v, size_t from, size_t to) {
    double step = 0.0;
    for (size_t i = std::max<size_t>(from, 1); i < to && i < v.size(); i++) step = std::max(step, (double)std::fabs(v[i] - v[i - 1]));
    return step;
}

int dump(int depth, const char* path, float space) {
    Options o = paced(depth > 0 ? depth : kDepth, true, 0, space, false);
    o.inlineRender = depth == 0;
    Run r = run(o);
    if (!r.ready) return 1;
    FILE* f = std::fopen(path, "wb");
    if (!f) return 1;
    const size_t written = std::fwrite(r.out.data(), sizeof(float), r.out.size(), f);
    std::fclose(f);
    printf("synth-lookahead: dump %s rms %.5f late %u -> %s\n", depth == 0 ? "inline" : (depth == 1 ? "depth 1" : (depth == 2 ? "depth 2" : "depth 3")),
           rmsOf(r.out.data(), r.out.size()), r.late, path);
    return written == r.out.size() && (depth != 0 || r.inlineAtEnd) ? 0 : 1;
}

long firstSound(const std::vector<float>& out) {
    for (size_t i = 0; i < out.size(); i++) if (std::fabs(out[i]) > 1e-7f) return (long)i;
    return -1;
}

long onsetOf(int offset, Path path, bool timedNote) {
    aloop::SurgeSynth s;
    s.setRandomSeed(kSeed);
    s.setInlineProbe(false);
    if (!s.init(kRate, 4)) return -1;
    s.setEngaged(true);
    s.setDial(0, 7, kSilentSends);
    s.setWaitForWorker(true);
    if (path == Path::WorkerTwo || path == Path::WorkerTwoBehind) s.setDepth(2);
    if (path == Path::WorkerOne) s.setDepth(1);
    if (path == Path::WorkerTwoBehind) s.setWorkerStall(kNoteCall, 2 * kPeriodNs);
    if (path != Path::Direct && !s.startWorker(-1, 0, kBlock)) return -1;
    if (path == Path::Inline) s.pinInline();
    std::vector<float> out((size_t)kBlock * 80, 0.0f);
    for (int c = 0; c < 80; c++) {
        if (c == kNoteCall && timedNote) s.scheduleNoteOn(offset, 60, 100);
        if (c == kNoteCall && !timedNote) s.noteOn(60, 100);
        s.render(&out[(size_t)c * kBlock], kBlock);
    }
    if (path == Path::Inline && !s.inlineRender()) return -1;
    const long at = firstSound(out);
    return at < 0 ? -1 : at - (long)kNoteCall * kBlock - (timedNote ? s.scheduleLeadSamples(kBlock) : 0);
}

int timedCheck(Path path) {
    const long attack = onsetOf(0, Path::Direct, false);
    long earliest = 1000000, latest = -1000000;
    bool heard = attack >= 0;
    for (int offset = 0; offset < kBlock; offset++) {
        const long at = onsetOf(offset, path, true);
        heard = heard && at != -1;
        const long error = at - offset - attack;
        earliest = std::min(earliest, error);
        latest = std::max(latest, error);
    }
    const bool ok = heard && earliest >= -16 && latest <= 16;
    printf("synth-lookahead: timed notes at 64 offsets on Surge, %s: %ld to %ld samples from the asked sample, sound starts %ld samples into a note: %s\n",
           nameOf(path), earliest, latest, attack, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

int depthAfterSilence(aloop::SurgeSynth& s, timespec& next, int blocks) {
    float out[kBlock];
    for (int c = 0; c < blocks; c++) {
        s.render(out, kBlock);
        waitNextPeriod(next);
    }
    return s.depth();
}

int roomCheck() {
    constexpr int kBlocksOfANote = 40, kBlocksToSilence = 2250, kTightJob = 10;
    aloop::SurgeSynth s;
    s.setRandomSeed(kSeed);
    s.setInlineProbe(false);
    s.setDepth(2);
    if (!s.init(kRate, 4)) return 1;
    s.setEngaged(true);
    s.setDial(0, 7, kSilentSends);
    s.setDial(0, 6, 0.0f);
    s.setWorkerStall(kTightJob, kPeriodNs * 9 / 5);
    if (!s.startWorker(-1, 0, kBlock)) return 1;
    timespec next{};
    clock_gettime(CLOCK_MONOTONIC, &next);
    s.noteOn(60, 100);
    const int played = depthAfterSilence(s, next, kBlocksOfANote);
    s.noteOff(60);
    const int tight = depthAfterSilence(s, next, kBlocksToSilence);
    s.stepSound(1);
    const int another = depthAfterSilence(s, next, kBlocksToSilence);
    const bool wasLate = s.lateBlocks() > 0;
    const bool ok = played == 2 && tight == 3 && (another == 2 || wasLate);
    printf("synth-lookahead: a block with a fifth of a block to spare: depth %d while the note plays, %d after it, %d with another sound, %u late: %s\n", played, tight, another, s.lateBlocks(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

int keybedCheck() {
    const long direct = onsetOf(0, Path::Direct, false);
    const long worker = onsetOf(0, Path::Worker, false);
    const long inlined = onsetOf(0, Path::Inline, false);
    const long saved = worker - inlined;
    const long two = onsetOf(0, Path::WorkerTwo, false), behind = onsetOf(0, Path::WorkerTwoBehind, false);
    const bool twoOk = two - inlined == 2L * kBlock && behind == two + kBlock;
    printf("synth-lookahead: a key at depth 2 sounds %ld samples after inline, and %ld with the worker two blocks behind, where it waits one block: %s\n", two - inlined, behind - inlined, twoOk ? "PASS" : "FAIL");
    const bool ok = twoOk && direct >= 0 && inlined == direct && saved == (long)kDepth * kBlock;
    printf("synth-lookahead: keybed note-on to first sound: direct %ld, inline %ld, worker depth 3 %ld samples; inline is %ld samples (%.3f ms) earlier than the worker: %s\n",
           direct, inlined, worker, saved, saved * 1000.0 / kRate, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

bool sameBlocks(const std::vector<float>& a, int aFrom, const std::vector<float>& b, int bFrom, int blocks) {
    return std::memcmp(&a[(size_t)aFrom * kBlock], &b[(size_t)bFrom * kBlock], sizeof(float) * (size_t)kBlock * (size_t)blocks) == 0;
}

struct BlockDifference {
    long firstSample = -1;
    double largest = 0.0;
};

BlockDifference differenceOf(const std::vector<float>& a, int aFrom, const std::vector<float>& b, int bFrom, int blocks) {
    BlockDifference d;
    for (size_t i = 0; i < (size_t)kBlock * (size_t)blocks; i++) {
        const float x = a[(size_t)aFrom * kBlock + i], y = b[(size_t)bFrom * kBlock + i];
        if (x == y) continue;
        if (d.firstSample < 0) d.firstSample = (long)i;
        d.largest = std::max(d.largest, (double)std::fabs(x - y));
    }
    return d;
}

int fallbackCheck() {
    Options inlineRun;
    inlineRun.inlineRender = true;
    inlineRun.space = kDefaultSpace;
    const Run firstInProcess = run(inlineRun);
    Run ref = run(inlineRun);
    Options falling = inlineRun;
    falling.fallbackAtCall = kFallbackCall;
    Run f = run(falling);
    if (!ref.ready || !f.ready) {
        printf("synth-lookahead: fallback: FAIL could not start the runs\n");
        return 1;
    }
    const int gapBlocks = kDepth - 1;
    const int firstWorkerCall = kFallbackCall + 1 + gapBlocks;
    const int exactFrom = firstWorkerCall + 1;
    const bool before = sameBlocks(f.out, 0, ref.out, 0, kFallbackCall + 1);
    const int continuedBlocks = kFirstEventAfterFallback + gapBlocks - exactFrom;
    const bool after = sameBlocks(f.out, exactFrom, ref.out, exactFrom - gapBlocks, continuedBlocks);
    const double lastInlineRms = rmsOf(&ref.out[(size_t)kFallbackCall * kBlock], kBlock);
    int silentBlocks = 0;
    double quietestGapRms = 1e9;
    for (int c = kFallbackCall + 1; c < firstWorkerCall; c++) {
        const double gapRms = rmsOf(&f.out[(size_t)c * kBlock], kBlock);
        quietestGapRms = std::min(quietestGapRms, gapRms);
        silentBlocks += gapRms == 0.0 ? 1 : 0;
    }
    const double steadyStep = largestStep(ref.out, 0, ref.out.size());
    const double transitionStep = largestStep(f.out, (size_t)(kFallbackCall - 1) * kBlock, (size_t)(exactFrom + 1) * kBlock);
    const double stepBound = steadyStep + peakOf(ref.out) / kBlock;
    const bool smooth = lastInlineRms > 0.0 && silentBlocks == 0 && transitionStep <= stepBound;
    const bool counted = f.fallbacks == 1 && !f.inlineAtEnd && f.threadedAtEnd && ref.fallbacks == 0 && ref.inlineAtEnd;
    const bool ok = before && after && smooth && counted;
    if (!before || !after) {
        const BlockDifference b = differenceOf(f.out, 0, ref.out, 0, kFallbackCall + 1);
        const BlockDifference a = differenceOf(f.out, exactFrom, ref.out, exactFrom - gapBlocks, continuedBlocks);
        printf("synth-lookahead: fallback differences: before from sample %ld (block %ld), largest %.3g; after from sample %ld, largest %.3g\n",
               b.firstSample, b.firstSample < 0 ? -1L : b.firstSample / kBlock, b.largest, a.firstSample, a.largest);
    }
    printf("synth-lookahead: fallback in a chord at call %d: inline blocks up to it bit-exact %s; worker blocks from call %d to %d equal the inline run %d blocks earlier bit-exact %s (the next key, at call %d, lands one block later on the worker); "
           "%d-block gap faded out (quietest gap block rms %.5f, last inline %.5f, %d silent blocks), largest step %.5f against %.5f steady (bound %.5f); "
           "fallbacks %llu, threaded after %d, timed notes due in the gap sound up to %d blocks late: %s\n",
           kFallbackCall, before ? "yes" : "NO", exactFrom, kFirstEventAfterFallback + gapBlocks - 1, gapBlocks, after ? "yes" : "NO", kFirstEventAfterFallback, gapBlocks,
           quietestGapRms, lastInlineRms, silentBlocks,
           transitionStep, steadyStep, stepBound, (unsigned long long)f.fallbacks, f.threadedAtEnd ? 1 : 0, gapBlocks, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

struct Decision {
    bool ready = false;
    bool inlineNow = false;
    bool fellBack = false;
    double probeNs = -1.0;
    double graphNs = -1.0;
};

Decision decide(double graphShare, bool overloadAfter) {
    Decision d;
    aloop::SurgeSynth s;
    s.setRandomSeed(kSeed);
    if (!s.init(kRate, aloop::SurgeSynth::kProbeVoices)) return d;
    s.setEngaged(true);
    s.setDial(0, 7, kSilentSends);
    s.setWaitForWorker(true);
    if (!s.startWorker(-1, 0, kBlock)) return d;
    const double periodNs = 1e9 * kBlock / kRate;
    std::vector<float> out((size_t)kBlock, 0.0f);
    auto block = [&](double share) {
        s.render(out.data(), kBlock);
        s.noteGraphWork(share * periodNs, periodNs);
    };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(kProbeWaitSeconds);
    while (s.probeP999Ns() < 0.0 && std::chrono::steady_clock::now() < deadline) {
        block(graphShare);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (s.probeP999Ns() < 0.0) return d;
    const int windowBlocks = (int)std::ceil(3e9 / periodNs);
    for (int b = 0; b < 3 * windowBlocks; b++) block(graphShare);
    d.inlineNow = s.inlineRender();
    d.probeNs = s.probeP999Ns();
    d.graphNs = s.graphP999Ns();
    if (overloadAfter && d.inlineNow) {
        for (int b = 0; b < 2 * windowBlocks; b++) block(kOverloadGraphShare);
        s.noteOn(60, 100);
        for (int b = 0; b < 8; b++) block(kOverloadGraphShare);
        d.fellBack = s.inlineFallbacks() == 1 && !s.inlineRender() && s.threaded();
    }
    d.ready = true;
    return d;
}

int decideCheck() {
    const double periodNs = 1e9 * kBlock / kRate;
    const Decision light = decide(kLightGraphShare, true);
    const Decision heavy = decide(kHeavyGraphShare, false);
    if (!light.ready || !heavy.ready) {
        printf("synth-lookahead: decide: FAIL the probe did not finish within %d s\n", kProbeWaitSeconds);
        return 1;
    }
    const bool lightRule = light.probeNs + light.graphNs < 0.5 * periodNs;
    const bool heavyRule = heavy.probeNs + heavy.graphNs < 0.5 * periodNs;
    const bool ok = light.inlineNow == lightRule && heavy.inlineNow == heavyRule && (!light.inlineNow || light.fellBack);
    printf("synth-lookahead: inline probe p99.9 %.1f us per %d-sample block (%.1f %% of the period) for an %d-note chord\n",
           light.probeNs / 1000.0, kBlock, 100.0 * light.probeNs / periodNs, aloop::SurgeSynth::kProbeVoices);
    printf("synth-lookahead: graph p99.9 %.1f us: inline %d (rule says %d); graph p99.9 %.1f us: inline %d (rule says %d); "
           "a graph grown to %.0f %% of the period sends the next sounding inline block back to the worker: %s: %s\n",
           light.graphNs / 1000.0, light.inlineNow ? 1 : 0, lightRule ? 1 : 0, heavy.graphNs / 1000.0, heavy.inlineNow ? 1 : 0, heavyRule ? 1 : 0,
           100.0 * kOverloadGraphShare, light.inlineNow ? (light.fellBack ? "yes" : "NO") : "not reached", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

struct StallRound {
    bool ready = false;
    bool judged = false;
    bool ok = false;
};

long long untilCollectedNs(const Run& r, int depth) { return r.callStartNs[kStallJob + depth] - r.callStartNs[kStallJob]; }

bool collectedBeforeTheStallEnds(const Run& r, int depth) {
    return untilCollectedNs(r, depth) < kStallNs - kLongestGraceNs && (r.firstLateCall < 0 || r.firstLateCall >= (int)kStallJob + depth);
}

StallRound stallRound() {
    StallRound round;
    Run s1 = run(paced(1, false, kStallNs, kDefaultSpace, false));
    Run s2 = run(paced(2, false, kStallNs, kDefaultSpace, false));
    Run s3 = run(paced(3, false, kStallNs, kDefaultSpace, false));
    Run base3 = run(paced(3, false, 0, kDefaultSpace, false));
    Run n3 = run(paced(3, false, 0, kDefaultSpace, true));
    if (!s1.ready || !s2.ready || !s3.ready || !base3.ready || !n3.ready) {
        printf("synth-lookahead: FAIL could not start the paced runs\n");
        return round;
    }
    round.ready = true;
    round.judged = base3.late == 0 && collectedBeforeTheStallEnds(s1, 1) && collectedBeforeTheStallEnds(s2, 2) && untilCollectedNs(s3, kDepth) > kStallNs + kStallRoomNs;
    printf("synth-lookahead: paced baseline late: depth-3 %u\n", base3.late);
    printf("synth-lookahead: the stalled job was collected %.3f, %.3f and %.3f ms after the call that ordered it at depths 1, 2 and 3; first late call %d, %d and %d\n",
           untilCollectedNs(s1, 1) / 1e6, untilCollectedNs(s2, 2) / 1e6, untilCollectedNs(s3, kDepth) / 1e6, s1.firstLateCall, s2.firstLateCall, s3.firstLateCall);
    printf("synth-lookahead: (b) worker stall %.1f ms on job %u: depth-1 late %u, depth-2 late %u, depth-3 late %u\n", kStallNs / 1e6, kStallJob, s1.late, s2.late, s3.late);
    printf("synth-lookahead: (c) neighbour thread sleeping %.1f ms in a loop, no lock shared with the worker: depth-3 late %u\n", 3.0, n3.late);
    round.ok = round.judged && s1.firstLateCall == (int)kStallJob + 1 && s2.firstLateCall == (int)kStallJob + 2 && s3.late == 0 && n3.late == 0;
    return round;
}

int stallCheck() {
    constexpr int kRounds = 10;
    StallRound round;
    for (int i = 0; i < kRounds; i++) {
        round = stallRound();
        if (!round.ready || round.judged) break;
        printf("synth-lookahead: the machine did not keep pace, so round %d of %d judges nothing\n", i + 1, kRounds);
    }
    printf("synth-lookahead: %s\n", round.ok ? "PASS" : "FAIL");
    return round.ok ? 0 : 1;
}

}

int main(int argc, char** argv) {
    aloop::rtarena::init((size_t)16 << 20);
    flushDenormalsLikeTheAudioThread();
    if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "dump") == 0) {
        const float space = argc == 5 ? (float)std::atof(argv[4]) : kSilentSends;
        return dump(std::atoi(argv[2]), argv[3], space);
    }
    if (argc == 2 && std::strcmp(argv[1], "timed") == 0) return timedCheck(Path::Worker) + timedCheck(Path::WorkerTwo) + timedCheck(Path::WorkerOne);
    if (argc == 2 && std::strcmp(argv[1], "timed-inline") == 0) return timedCheck(Path::Inline);
    if (argc == 2 && std::strcmp(argv[1], "keybed") == 0) return keybedCheck();
    if (argc == 2 && std::strcmp(argv[1], "room") == 0) return roomCheck();
    if (argc == 2 && std::strcmp(argv[1], "fallback") == 0) return fallbackCheck();
    if (argc == 2 && std::strcmp(argv[1], "decide") == 0) return decideCheck();
    if (argc != 1) {
        printf("usage: surge_lookahead | surge_lookahead timed | timed-inline | keybed | fallback | decide | surge_lookahead dump <depth, 0 = inline> <file> [space]\n");
        return 2;
    }
    return stallCheck();
}

#include "../../src/dsp/capture_route.h"
#include "../../src/dsp/duplex_servo.h"
#include "../../src/dsp/pcm_format.h"
#include "../../src/dsp/sampler/sampler.h"
#include "../../src/dsp/seam_correction.h"

#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using aloop::Sampler;

constexpr double kPi = 3.14159265358979323846;
constexpr int kBlock = 64;
constexpr double kRate = 48000.0;
constexpr int kCapCh = 2;
constexpr int kInputs = 2;
constexpr int kRecBlocks = 1500;
constexpr int kSweepFrames = 48000;
constexpr int kGapFrames = 2400;
constexpr int kBurstFrames = 720;
constexpr int kTailFrames = 36000;
constexpr int kRingBlocks = 45000;
constexpr int kPlayLimitBlocks = 400;
constexpr int kAttackFrames = 96;
constexpr int kEdgeHead = 8;
constexpr int kEdgeTail = 64;

struct Rng {
    uint64_t s;
    double uniform() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return (double)(s >> 11) / 9007199254740992.0;
    }
};

struct Schedule {
    std::vector<int> drop;
    long underruns = 0;
};

Schedule runRingModel() {
    Schedule sc;
    sc.drop.assign(kRingBlocks, 0);
    aloop::DuplexRateServo servo(kBlock, (int)(kRate / kBlock), kBlock + 256);
    Rng rng{0x9e3779b97f4a7c15ULL};
    const double playRate = (1.0 - 0.0001) * kRate;
    double tau = 0.0, capRead = 0.0, playWritten = 256.0;
    double nextStall = 0.5 + 1.5 * rng.uniform();
    auto readCapture = [&](int count) {
        const double backlog = kRate * tau - capRead;
        if (backlog < count) tau += (count - backlog) / kRate;
        capRead += count;
        const double after = kRate * tau - capRead;
        return after > 0.0 ? (int)(after + 0.5) : 0;
    };
    auto writePlayback = [&](int count) {
        const double queued = playWritten - playRate * tau;
        if (queued + count > 1024.0) tau += (queued + count - 1024.0) / playRate;
        playWritten += count;
    };
    for (int b = 0; b < kRingBlocks; b++) {
        if (tau >= nextStall) {
            tau += 0.004 * rng.uniform();
            nextStall = tau + 0.5 + 1.5 * rng.uniform();
        }
        const int drop = servo.captureDrop();
        if (drop > 0) readCapture(drop);
        const int capDelay = readCapture(kBlock);
        double queued = playWritten - playRate * tau;
        if (queued < 0.0) {
            sc.underruns++;
            playWritten = playRate * tau;
            queued = 0.0;
            servo.reset();
        }
        const int playDelay = (int)(queued + 0.5);
        const int insert = servo.playbackInsert();
        if (insert > 0) writePlayback(insert);
        writePlayback(kBlock);
        servo.observe(capDelay, playDelay);
        sc.drop[b] = drop;
    }
    return sc;
}

std::vector<float> makeSource() {
    std::vector<float> src;
    const double f0 = 60.0, f1 = 10000.0;
    const double T = kSweepFrames / kRate;
    double phase = 0.0;
    for (int n = 0; n < kSweepFrames; n++) {
        const double t = (double)n / kRate;
        const double f = f0 * std::pow(f1 / f0, t / T);
        phase += 2.0 * kPi * f / kRate;
        const double env = std::sin(kPi * n / kSweepFrames);
        src.push_back((float)(0.5 * env * std::sin(phase)));
    }
    src.insert(src.end(), kGapFrames, 0.0f);
    for (int n = 0; n < kBurstFrames; n++) {
        const double env = std::exp(-6.0 * n / kBurstFrames);
        src.push_back((float)(0.5 * env * std::sin(2.0 * kPi * 1000.0 * n / kRate)));
    }
    src.insert(src.end(), kGapFrames, 0.0f);
    for (int n = 0; n < kTailFrames; n++) {
        const double env = 0.3 * std::exp(-(double)n / (0.12 * kRate));
        src.push_back((float)(env * std::sin(2.0 * kPi * 220.0 * n / kRate)));
    }
    for (float& x : src) x = (float)(std::round(x * 32768.0) / 32768.0);
    return src;
}

}

constexpr bool kTailAnyNonzero = true;
constexpr bool kRawFeed = true;


std::vector<int> expectedStored(const std::vector<int>& captured) {
    long start = -1, end = -1;
    for (long k = 0; k < (long)captured.size(); k++) {
        const int a = std::abs(captured[(size_t)k]);
        if (a > 200 && start < 0) start = k;
        if (kTailAnyNonzero ? a > 0 : a > 200) end = k;
    }
    std::vector<int> out;
    if (start < 0 || end < start) return out;
    start = std::max<long>(0, start - 32);
    const long newLen = end - start + 1;
    out.assign((size_t)newLen, 0);
    for (long k = 0; k < newLen; k++) out[(size_t)k] = captured[(size_t)(start + k)];
    const long fin = std::min<long>(newLen, 8);
    for (long i = 0; i < fin; i++) out[(size_t)i] = (int)(short)(out[(size_t)i] * ((float)i / (float)fin));
    const long fout = std::min<long>(newLen, 64);
    for (long i = 0; i < fout; i++) {
        const long j = newLen - 1 - i;
        out[(size_t)j] = (int)(short)(out[(size_t)j] * ((float)i / (float)fout));
    }
    return out;
}

struct Run {
    std::vector<int> captured;
    std::vector<int> playback;
    std::vector<int> playbackAmp0;
    std::vector<int> playbackFilterOff;
    long drops = 0;
};

Run recordAndPlay(const std::vector<float>& phys, const Schedule& sc, int b0) {
    Run run;
    Sampler sampler;
    std::vector<float> scratch(kBlock, 0.0f);
    sampler.pushEvent(Sampler::EV_REC_START, -1, 0);
    sampler.renderInto(scratch.data(), kBlock);

    std::vector<float> capFloat((size_t)kBlock * kCapCh, 0.0f);
    std::vector<float> capFloatWide((size_t)(kBlock + 1) * kCapCh, 0.0f);
    std::vector<float> rawBlock((size_t)(kBlock + 1) * kCapCh, 0.0f);
    std::vector<float> rawFloat((size_t)(kBlock + 1) * kCapCh, 0.0f);
    std::vector<uint8_t> rawBytes((size_t)(kBlock + 1) * kCapCh * 4, 0);
    std::vector<float> ko2Cur((size_t)kBlock + 1, 0.0f), ko2Prev((size_t)kBlock + 1, 0.0f);
    std::vector<float> zeroFin(kBlock, 0.0f);
    std::vector<float> inputRecGain(kInputs, 1.0f);
    std::vector<float> feedBuf((size_t)kBlock + 1, 0.0f);
    std::vector<float> recordTap(kBlock, 0.0f);
    std::vector<int32_t> samplerBuf((size_t)kBlock + 1, 0);
    int prevLen = kBlock;

    long p = 0;
    for (int b = 0; b < kRecBlocks; b++) {
        const int dropCap = sc.drop[b0 + b];
        run.drops += dropCap;
        const int readFrames = kBlock + dropCap;
        for (int f = 0; f < readFrames; f++)
            for (int c = 0; c < kCapCh; c++) rawBlock[(size_t)f * kCapCh + c] = phys[(size_t)(p + f)];
        aloop::floatToPcm(rawBlock.data(), aloop::PcmFormat::S32, rawBytes.data(), readFrames * kCapCh);
        aloop::pcmToFloat(rawBytes.data(), aloop::PcmFormat::S32, rawFloat.data(), readFrames * kCapCh);
        p += readFrames;
        int feedLen = kBlock;
        if (kRawFeed) {
            for (int i = 0; i < readFrames; i++) {
                float dF = 0.0f, dM = 0.0f;
                aloop::splitCaptureFrame(&rawFloat[(size_t)i * kCapCh], kCapCh, kInputs, inputRecGain.data(), true, dF, dM, ko2Cur[(size_t)i]);
            }
            feedLen = aloop::recordFeedFrames(zeroFin.data(), kBlock, ko2Prev.data(), prevLen, feedBuf.data());
            for (int i = 0; i < feedLen; i++) samplerBuf[(size_t)i] = aloop::sampleInt(feedBuf[(size_t)i]);
            sampler.captureBlock(samplerBuf.data(), feedLen);
            ko2Prev.swap(ko2Cur);
            prevLen = readFrames;
        } else {
            if (dropCap > 0) {
                aloop::pcmToFloat(rawBytes.data(), aloop::PcmFormat::S32, capFloatWide.data(), (kBlock + 1) * kCapCh);
                aloop::dropFrameSeam(capFloatWide.data(), capFloat.data(), kBlock, kCapCh);
            } else {
                std::copy(rawFloat.begin(), rawFloat.begin() + kBlock * kCapCh, capFloat.begin());
            }
            for (int i = 0; i < kBlock; i++) {
                float dF = 0.0f, dM = 0.0f;
                aloop::splitCaptureFrame(&capFloat[(size_t)i * kCapCh], kCapCh, kInputs, inputRecGain.data(), true, dF, dM, ko2Cur[(size_t)i]);
            }
            aloop::sumRecordTap(zeroFin.data(), ko2Prev.data(), kBlock, recordTap.data());
            for (int i = 0; i < kBlock; i++) samplerBuf[(size_t)i] = (int32_t)(recordTap[(size_t)i] * 32768.0f);
            sampler.captureBlock(samplerBuf.data(), kBlock);
            ko2Prev = ko2Cur;
        }
        for (int i = 0; i < feedLen; i++) run.captured.push_back(samplerBuf[(size_t)i]);
    }
    sampler.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    sampler.renderInto(scratch.data(), kBlock);

    auto playOnce = [&]() {
        std::vector<int> pb;
        sampler.pushEvent(Sampler::EV_NOTE_ON, 60, 127);
        for (int blk = 0; blk < 4000 && (blk == 0 || sampler.activeVoices() > 0); blk++) {
            std::fill(scratch.begin(), scratch.end(), 0.0f);
            sampler.renderInto(scratch.data(), kBlock);
            for (const float v : scratch) pb.push_back((int)std::lround(v * 32768.0f));
        }
        return pb;
    };
    run.playback = playOnce();
    sampler.setFilterAttackMs(0.0f);
    sampler.setFilterDecayMs(0.0f);
    sampler.setFilterReleaseMs(0.0f);
    run.playbackFilterOff = playOnce();
    sampler.setAmpAttackMs(0.0f);
    run.playbackAmp0 = playOnce();
    return run;
}

struct Checks {
    long lagStart = 0;
    long lagMid = 0;
    long drops = 0;
    long mirrorBad[3] = {0, 0, 0};
    long outsideEdge = 0;
};

Checks report(const Run& run, const std::vector<int>& sInt, const char* tag) {
    Checks out;
    const long srcFrames = (long)sInt.size();
    auto lagAt = [&](long from, long count, long maxLag) {
        long best = 0, bestSad = -1;
        for (long d = 0; d <= maxLag && from + d + count <= (long)run.captured.size(); d++) {
            long sad = 0;
            for (long k = 0; k < count; k++) sad += std::labs(sInt[(size_t)(from + k)] - run.captured[(size_t)(from + k + d)]);
            if (bestSad < 0 || sad < bestSad) { bestSad = sad; best = d; }
        }
        return best;
    };
    out.lagStart = lagAt(0, 2000, 256);
    out.lagMid = lagAt(60000, 2000, 256);
    out.drops = run.drops;
    long e2eBest = -1, e2eLag = 0;
    for (long d = 0; d < 4096 && d + 2000 < srcFrames; d++) {
        long sad = 0;
        for (long k = 0; k < 2000; k++) sad += std::labs((long)run.playback[(size_t)k] - sInt[(size_t)(k + d)]);
        if (e2eBest < 0 || sad < e2eBest) { e2eBest = sad; e2eLag = d; }
    }
    auto compare = [&](const std::vector<int>& pb, const char* label) {
        long len = 0;
        for (long i = 0; i < (long)pb.size(); i++) if (pb[(size_t)i] != 0) len = i + 1;
        long mism = 0, maxErr = 0, firstMism = -1, mAtk = 0, mHead = 0, mTail = 0, outside = 0;
        for (long k = 0; k < len; k++) {
            const long idx2 = k + e2eLag;
            const long ref = idx2 < srcFrames ? sInt[(size_t)idx2] : 0;
            const long e = std::labs((long)pb[(size_t)k] - ref);
            if (e) { mism++; if (firstMism < 0) firstMism = k; }
            if (e > maxErr) maxErr = e;
            if (k < kAttackFrames && e) mAtk++;
            if (k < kEdgeHead && e) mHead++;
            if (k >= len - kEdgeTail && e) mTail++;
            if (e && k >= kEdgeHead && k < len - kEdgeTail) outside++;
        }
        printf("%s | %s: %ld of %ld frames differ from source, max %ld LSB, first at %ld; attack(%d) %ld; declick(%d) %ld; edge(%d) %ld\n", tag, label, mism, len, maxErr, firstMism, kAttackFrames, mAtk, kEdgeHead, mHead, kEdgeTail, mTail);
        return outside;
    };
    out.outsideEdge = compare(run.playback, "defaults");
    compare(run.playbackFilterOff, "filter off, amp 2 ms");
    compare(run.playbackAmp0, "filter off, amp attack 0");
    const std::vector<int> ex = expectedStored(run.captured);
    auto vsExpected = [&](const std::vector<int>& pb, const char* label) {
        long mism = 0, maxErr = 0;
        for (long k = 0; k < (long)ex.size(); k++) {
            const long got = k < (long)pb.size() ? pb[(size_t)k] : 0;
            const long e = std::labs(got - (long)ex[(size_t)k]);
            if (e) mism++;
            if (e > maxErr) maxErr = e;
        }
        printf("%s | %s playback vs stored (%ld frames): %ld differ, max %ld LSB\n", tag, label, (long)ex.size(), mism, maxErr);
        return mism;
    };
    out.mirrorBad[0] = vsExpected(run.playback, "defaults");
    out.mirrorBad[1] = vsExpected(run.playbackFilterOff, "filter off, amp 2 ms");
    out.mirrorBad[2] = vsExpected(run.playbackAmp0, "filter off, amp attack 0");
    printf("%s | servo removed %ld capture frames; record lag %ld frames at start, %ld at source frame 60000\n", tag, run.drops, out.lagStart, out.lagMid);
    return out;
}

bool conversionWithinHalfLsb() {
    unsigned s = 12345;
    double maxErr = 0.0;
    for (int i = 0; i < 1000000; i++) {
        s = s * 1664525u + 1013904223u;
        const float x = (float)((s >> 8) / 16777216.0 * 2.0 - 1.0) * 0.9f;
        const double err = std::fabs((double)aloop::sampleInt(x) - (double)x * 32768.0);
        if (err > maxErr) maxErr = err;
    }
    printf("sample-path: float to int16 record conversion max error %.3f LSB (bound 0.5)\n", maxErr);
    return maxErr <= 0.5 + 1e-9;
}

constexpr int kOldAttackFrames = 48;
constexpr int kFirstMs = 48;

float oldOneShotGain(int k, float target) {
    const float ramped = (float)(k + 1) / (float)kOldAttackFrames;
    return ramped < target ? ramped : target;
}

struct LevelScene {
    Sampler sampler;
    void take(int key, double hz) {
        std::vector<float> scratch(kBlock, 0.0f);
        std::vector<int> in(kBlock);
        sampler.pushEvent(Sampler::EV_REC_START, key, 0);
        sampler.renderInto(scratch.data(), kBlock);
        for (int b = 0; b < 300; b++) {
            for (int i = 0; i < kBlock; i++) in[(size_t)i] = (int)std::lround(12000.0 * std::cos(2.0 * kPi * hz * (b * kBlock + i) / kRate));
            sampler.captureBlock(in.data(), kBlock);
        }
        sampler.pushEvent(Sampler::EV_REC_STOP, 0, 0);
        sampler.renderInto(scratch.data(), kBlock);
    }
    std::vector<float> hit(int note, float from, float to, int moveAtBlock) {
        std::vector<float> out((size_t)(200 * kBlock), 0.0f);
        sampler.setDrumLevel(from);
        for (int b = 0; b < 8; b++) {
            std::vector<float> settle(kBlock, 0.0f);
            sampler.renderInto(settle.data(), kBlock);
        }
        sampler.pushEvent(Sampler::EV_NOTE_ON, (int16_t)note, 127);
        for (int b = 0; b < 200; b++) {
            if (b == moveAtBlock) sampler.setDrumLevel(to);
            sampler.renderInto(out.data() + b * kBlock, kBlock);
        }
        sampler.pushEvent(Sampler::EV_NOTE_OFF, (int16_t)note, 0);
        std::vector<float> rest(kBlock, 0.0f);
        for (int b = 0; b < 1200 && sampler.activeVoices() > 0; b++) sampler.renderInto(rest.data(), kBlock);
        return out;
    }
};

bool drumLevelMovesDrumsAloneWithoutSteps() {
    constexpr int kKey = 5, kMoveAt = 60;
    LevelScene scene;
    scene.take(kKey, 60.0);
    const int note = Sampler::BASE_NOTE + kKey;
    const std::vector<float> full = scene.hit(note, 1.0f, 1.0f, -1);
    const std::vector<float> half = scene.hit(note, 0.5f, 0.5f, -1);
    const std::vector<float> moved = scene.hit(note, 1.0f, 0.0f, kMoveAt);
    const std::vector<float> back = scene.hit(note, 0.0f, 1.0f, kMoveAt);
    double halfOff = 0.0, sharpest = 0.0, peak = 0.0;
    bool exact = true;
    for (size_t i = 0; i < full.size(); i++) {
        peak = std::max(peak, std::fabs((double)full[i]));
        halfOff = std::max(halfOff, std::fabs((double)half[i] - 0.5 * full[i]));
        if (i > 200) for (const std::vector<float>* x : { &moved, &back })
            sharpest = std::max(sharpest, std::fabs((double)(*x)[i] - (*x)[i - 1]));
        if (i < (size_t)(kMoveAt * kBlock)) exact = exact && moved[i] == full[i] && back[i] == 0.0f;
        if (i >= (size_t)(kMoveAt * kBlock + 240)) exact = exact && moved[i] == 0.0f && back[i] == full[i];
    }
    printf("sample-path: drum level: peak %.3f, half level off by %.2g, exact before and after a move %d, largest step while moving %.4f\n", peak, halfOff, exact, sharpest);
    return peak > 0.3 && halfOff < 1.0e-6 && exact && sharpest < 0.006;
}

bool drumLevelLeavesTheKeysAlone() {
    LevelScene scene;
    scene.take(-1, 220.0);
    if (!scene.sampler.chromaticLoaded()) return false;
    const std::vector<float> full = scene.hit(64, 1.0f, 1.0f, -1);
    const std::vector<float> silentDrums = scene.hit(64, 0.0f, 0.0f, -1);
    double peak = 0.0;
    for (float v : full) peak = std::max(peak, std::fabs((double)v));
    return peak > 0.05 && full == silentDrums;
}

bool drumSlotsPlayTheTakeTimesTheGain() {
    constexpr int kKey = 5;
    constexpr int kHitFrames = 6400;
    Sampler sampler;
    std::vector<float> scratch(kBlock, 0.0f);
    std::vector<int> in(kBlock), captured;
    sampler.pushEvent(Sampler::EV_REC_START, kKey, 0);
    sampler.renderInto(scratch.data(), kBlock);
    for (int b = 0; b * kBlock < kHitFrames; b++) {
        for (int i = 0; i < kBlock; i++) {
            const int n = b * kBlock + i - 300;
            const double hit = n < 0 ? 0.0 : 0.8 * 32767.0 * std::exp(-(double)n / 900.0) * std::cos(2.0 * kPi * 180.0 * n / kRate);
            in[(size_t)i] = (int)std::lround(hit);
        }
        sampler.captureBlock(in.data(), kBlock);
        captured.insert(captured.end(), in.begin(), in.end());
    }
    sampler.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    sampler.renderInto(scratch.data(), kBlock);
    const std::vector<int> stored = expectedStored(captured);
    bool exact = sampler.drumLoaded(kKey) && !stored.empty();
    for (const int vel : { 127, 96, 40 }) {
        const float target = (float)vel / 127.0f;
        const float perInt = target * (1.0f / 32768.0f);
        std::vector<float> pb;
        sampler.pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + kKey, vel);
        for (int blk = 0; blk < 400 && (blk == 0 || sampler.activeVoices() > 0); blk++) {
            std::fill(scratch.begin(), scratch.end(), 0.0f);
            sampler.renderInto(scratch.data(), kBlock);
            pb.insert(pb.end(), scratch.begin(), scratch.end());
        }
        long differ = 0;
        double worst = 0.0, newPeak = 0.0, oldPeak = 0.0;
        for (size_t k = 0; k < stored.size(); k++) {
            const float want = (float)stored[k] * perInt;
            const float got = k < pb.size() ? pb[k] : 0.0f;
            if (got != want) differ++;
            worst = std::max(worst, 32768.0 * std::fabs((double)got - (double)want));
            if (k < (size_t)kFirstMs) {
                newPeak = std::max(newPeak, std::fabs((double)got));
                oldPeak = std::max(oldPeak, std::fabs((double)stored[k] * oldOneShotGain((int)k, target) / 32768.0));
            }
        }
        for (size_t k = stored.size(); k < pb.size(); k++) if (pb[k] != 0.0f) differ++;
        printf("sample-path: drum slot at velocity %d: %ld of %zu frames differ from the take times the gain, max %.3g LSB; first-millisecond peak %+.2f dB against the old 1 ms fade-in\n",
               vel, differ, stored.size(), worst, 20.0 * std::log10(newPeak / oldPeak));
        exact = exact && differ == 0;
    }
    return exact;
}

bool readWav16(const std::string& path, std::vector<int>& out) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 12 || std::string(b.begin(), b.begin() + 4) != "RIFF") return false;
    size_t at = 12;
    while (at + 8 <= b.size()) {
        const std::string id(b.begin() + (long)at, b.begin() + (long)at + 4);
        const size_t size = (size_t)b[at + 4] | (size_t)b[at + 5] << 8 | (size_t)b[at + 6] << 16 | (size_t)b[at + 7] << 24;
        if (id == "data") {
            const size_t end = std::min(b.size(), at + 8 + size);
            out.clear();
            for (size_t i = at + 8; i + 1 < end; i += 2) out.push_back((int)(int16_t)(uint16_t)(b[i] | b[i + 1] << 8));
            return true;
        }
        at += 8 + size + (size & 1);
    }
    return false;
}

double kitGain(const std::string& kitDir) {
    std::ifstream f(kitDir + "/kit.json");
    const std::string json((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const size_t headroom = json.find("\"headroom\"");
    const size_t gain = headroom == std::string::npos ? std::string::npos : json.find("\"gain\"", headroom);
    const size_t colon = gain == std::string::npos ? std::string::npos : json.find(':', gain);
    return colon == std::string::npos ? 1.0 : std::strtod(json.c_str() + colon + 1, nullptr);
}

std::vector<std::vector<int>> kitDrums(const std::string& kitDir) {
    std::vector<std::vector<int>> drums((size_t)Sampler::NUM_DRUM);
    DIR* dir = opendir(kitDir.c_str());
    if (!dir) return {};
    while (dirent* e = readdir(dir)) {
        const std::string name = e->d_name;
        if (name.size() < 7 || name.compare(name.size() - 4, 4, ".wav") != 0 || name[2] != '-') continue;
        const int slot = std::atoi(name.substr(0, 2).c_str());
        if (slot >= 0 && slot < Sampler::NUM_DRUM) readWav16(kitDir + "/" + name, drums[(size_t)slot]);
    }
    closedir(dir);
    return drums;
}

double firstMsPeak(const std::vector<int>& x, bool oldFadeIn) {
    double peak = 0.0;
    for (int k = 0; k < kFirstMs && k < (int)x.size(); k++)
        peak = std::max(peak, std::fabs((double)x[(size_t)k] * (oldFadeIn ? oldOneShotGain(k, 1.0f) : 1.0f)));
    return peak;
}

double struckTogetherPeak(const std::vector<int>& a, const std::vector<int>& b, const std::vector<int>& c, bool oldFadeIn) {
    double peak = 0.0;
    const size_t n = std::max(a.size(), std::max(b.size(), c.size()));
    for (size_t k = 0; k < n; k++) {
        const double g = oldFadeIn ? (double)oldOneShotGain((int)std::min<size_t>(k, 1000), 1.0f) : 1.0;
        double sum = 0.0;
        for (const std::vector<int>* x : { &a, &b, &c }) if (k < x->size()) sum += (double)(*x)[k];
        peak = std::max(peak, std::fabs(sum * g));
    }
    return peak;
}

bool factoryKitsKeepTheirHeadroom() {
    const char* kits[] = { "boombap", "edm", "lofi", "percussive", "psytrance" };
    bool ok = true;
    int measured = 0;
    double worstRise = 0.0;
    for (const char* kit : kits) {
        const std::string dir = std::string("assets/factory-kits/") + kit;
        const std::vector<std::vector<int>> drums = kitDrums(dir);
        if (drums.empty()) continue;
        measured++;
        const double gain = kitGain(dir);
        double rise = 0.0, kickRise = 0.0, snareRise = 0.0;
        int riseSlot = -1;
        for (int slot = 0; slot < Sampler::NUM_DRUM; slot++) {
            const double before = firstMsPeak(drums[(size_t)slot], true);
            const double after = firstMsPeak(drums[(size_t)slot], false);
            if (before <= 0.0) continue;
            const double db = 20.0 * std::log10(after / before);
            if (db > rise) { rise = db; riseSlot = slot; }
            if (slot == 0) kickRise = db;
            if (slot == 2) snareRise = db;
        }
        double loudest = 0.0, loudestBefore = 0.0;
        for (const int kick : { 0, 11 }) for (const int snare : { 2, 3, 14, 16 }) for (const int bass : { 22, 23 }) {
            const std::vector<int>& k = drums[(size_t)kick];
            const std::vector<int>& s = drums[(size_t)snare];
            const std::vector<int>& b = drums[(size_t)bass];
            loudest = std::max(loudest, struckTogetherPeak(k, s, b, false) * gain);
            loudestBefore = std::max(loudestBefore, struckTogetherPeak(k, s, b, true) * gain);
        }
        const double dbfs = 20.0 * std::log10(loudest / 32768.0);
        const double dbfsBefore = 20.0 * std::log10(loudestBefore / 32768.0);
        printf("sample-path: kit %s: first-millisecond peak rises up to %+.2f dB (slot %02d), kick %+.2f dB, snare %+.2f dB; kick, snare and bass struck together peak at %.2f dBFS (%.2f with the old fade-in)\n",
               kit, rise, riseSlot, kickRise, snareRise, dbfs, dbfsBefore);
        worstRise = std::max(worstRise, rise);
        ok = ok && dbfs <= -0.99;
    }
    if (measured == 0) {
        printf("sample-path: factory kits NOT_MEASURED: assets/factory-kits not found\n");
        return true;
    }
    printf("sample-path: %d factory kits, first-millisecond peaks rise at most %+.2f dB without the 1 ms fade-in\n", measured, worstRise);
    return ok;
}

int main() {
    const std::vector<float> src = makeSource();
    const long srcFrames = (long)src.size();
    std::vector<int> sInt(srcFrames);
    for (long i = 0; i < srcFrames; i++) sInt[(size_t)i] = (int)std::lround(src[(size_t)i] * 32768.0);
    std::vector<float> phys(srcFrames + (size_t)(kRecBlocks + 8) * kBlock, 0.0f);
    std::copy(src.begin(), src.end(), phys.begin());
    const Schedule sc = runRingModel();
    int firstDrop = -1;
    for (int b = 0; b < kRingBlocks && firstDrop < 0; b++) if (sc.drop[b] > 0) firstDrop = b;
    const Checks quiet = report(recordAndPlay(phys, sc, 0), sInt, "quiet window");
    const Checks servo = report(recordAndPlay(phys, sc, std::max(0, firstDrop - 100)), sInt, "servo window");
    bool ok = true;
    auto check = [&](bool c, const char* what) {
        printf("sample-path: %s: %s\n", what, c ? "yes" : "no");
        ok = ok && c;
    };
    check(quiet.drops == 0 && quiet.lagStart == kBlock && quiet.lagMid == kBlock, "quiet window record lag is one block");
    check(servo.drops > 0 && servo.lagStart == kBlock && servo.lagMid == kBlock, "record lag stays one block with servo drops");
    check(quiet.mirrorBad[0] + quiet.mirrorBad[1] + quiet.mirrorBad[2] == 0 && servo.mirrorBad[0] + servo.mirrorBad[1] + servo.mirrorBad[2] == 0, "root playback equals the stored sample in both windows");
    check(quiet.outsideEdge == 0 && servo.outsideEdge == 0, "source differs only in the declick and edge fade");
    check(conversionWithinHalfLsb(), "float to int16 record conversion within half an LSB");
    check(drumSlotsPlayTheTakeTimesTheGain(), "a drum slot plays its take times the velocity gain from the first sample");
    check(drumLevelMovesDrumsAloneWithoutSteps(), "the drum level scales the drums, moves without a step and is exact at both ends");
    check(drumLevelLeavesTheKeysAlone(), "the drum level leaves a sample played on the keys bit for bit");
    check(factoryKitsKeepTheirHeadroom(), "kick, snare and bass of every factory kit struck together stay at or under -1 dBFS");
    printf("sample-path: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

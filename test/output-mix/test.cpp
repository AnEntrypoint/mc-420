#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "../../src/dsp/capture_route.h"
#include "../../src/dsp/output_mix.h"

static int failures = 0;

static void check(bool ok, const char* what, int a, int b, int c) {
    if (!ok) {
        failures++;
        if (failures < 20) std::printf("FAIL %s (%d %d %d)\n", what, a, b, c);
    }
}

static bool sameBits(float a, float b) { uint32_t x, y; std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4); return x == y; }

static bool close(float a, float b) { return std::fabs(a - b) <= 2e-7f * std::max(1.0f, std::max(std::fabs(a), std::fabs(b))); }

struct PerSampleOutput {
    std::vector<float> play;
    std::vector<int16_t> otg;
    std::vector<float> tap;
    float outPeak = 0.0f, masterPeak = 0.0f, gainAfter = 0.0f;
};

static PerSampleOutput perSample(int n, int playCh, int wireCh, bool stereoOut, float audGainNow, float sustainGate, float step,
                                 const float* rawLoopSum, float loopDirectGateNow, const float* inputFxOut, const float* mixOnlyBuf, const float* fout) {
    PerSampleOutput r;
    r.play.assign((size_t)n * playCh, 0.0f);
    r.otg.assign((size_t)n * wireCh, 0);
    for (int i = 0; i < n; i++) {
        if (audGainNow < sustainGate) { audGainNow += step; if (audGainNow > sustainGate) audGainNow = sustainGate; }
        else if (audGainNow > sustainGate) { audGainNow -= step; if (audGainNow < sustainGate) audGainNow = sustainGate; }
        float masterSample = (rawLoopSum[i] * loopDirectGateNow + inputFxOut[i] + mixOnlyBuf[i]) * audGainNow;
        float cueSample = fout[i] + mixOnlyBuf[i];
        float* outFrame = r.play.data() + (size_t)i * playCh;
        outFrame[0] = masterSample;
        r.tap.push_back(masterSample);
        r.tap.push_back(rawLoopSum[i] * loopDirectGateNow * audGainNow);
        r.tap.push_back(inputFxOut[i] * audGainNow);
        if (playCh > 1) outFrame[1] = stereoOut ? masterSample : cueSample;
        for (int c = 2; c < playCh; c++) outFrame[c] = cueSample;
        float mv16 = masterSample * 32768.0f;
        int16_t ms16 = (int16_t)(mv16 > 32767 ? 32767 : (mv16 < -32768 ? -32768 : mv16));
        r.otg[(size_t)i * wireCh + 0] = ms16;
        r.otg[(size_t)i * wireCh + 1] = ms16;
        for (int c = 2; c < wireCh; c++) r.otg[(size_t)i * wireCh + c] = ms16;
        float a = cueSample < 0 ? -cueSample : cueSample;
        float b = masterSample < 0 ? -masterSample : masterSample;
        if (a > r.outPeak) r.outPeak = a;
        if (b > r.masterPeak) r.masterPeak = b;
    }
    r.gainAfter = audGainNow;
    return r;
}

static void outputMatches(std::mt19937& rng, int n, int playCh, int wireCh, bool stereoOut, float audGainNow, float sustainGate) {
    std::uniform_real_distribution<float> u(-1.2f, 1.2f);
    std::vector<float> loop(n), fx(n), mix(n), fout(n);
    for (int i = 0; i < n; i++) { loop[i] = u(rng); fx[i] = u(rng); mix[i] = u(rng) * 0.3f; fout[i] = u(rng); }
    const float gate = 0.73f, step = 1.0f / 4800.0f;
    const PerSampleOutput want = perSample(n, playCh, wireCh, stereoOut, audGainNow, sustainGate, step, loop.data(), gate, fx.data(), mix.data(), fout.data());
    std::vector<float> gain(n), master(n), cue(n), play((size_t)n * playCh, 0.0f);
    std::vector<int16_t> otg((size_t)n * wireCh, 0);
    float now = audGainNow;
    aloop::rampGainBlock(now, sustainGate, step, gain.data(), n);
    aloop::mixMasterBlock(loop.data(), gate, fx.data(), mix.data(), gain.data(), master.data(), n);
    aloop::sumBlock(fout.data(), mix.data(), cue.data(), n);
    aloop::interleaveOutput(master.data(), stereoOut ? master.data() : cue.data(), cue.data(), play.data(), n, playCh);
    aloop::mirrorToInt16(master.data(), otg.data(), n, wireCh);
    bool ok = sameBits(now, want.gainAfter);
    for (size_t k = 0; k < play.size(); k++) ok = ok && sameBits(play[k], want.play[k]);
    for (size_t k = 0; k < otg.size(); k++) ok = ok && otg[k] == want.otg[k];
    for (int i = 0; i < n; i++) {
        ok = ok && sameBits(master[i], want.tap[(size_t)i * 3]);
        ok = ok && sameBits(loop[i] * gate * gain[i], want.tap[(size_t)i * 3 + 1]);
        ok = ok && sameBits(fx[i] * gain[i], want.tap[(size_t)i * 3 + 2]);
    }
    ok = ok && sameBits(aloop::absPeakBlock(cue.data(), n), want.outPeak) && sameBits(aloop::absPeakBlock(master.data(), n), want.masterPeak);
    check(ok, "output block matches the per-sample loop bit for bit", n, playCh, wireCh);
}

static void captureMatches(std::mt19937& rng, int n, int capCh, bool ko2, bool exact) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const int inputChannels = 2;
    std::vector<float> frames((size_t)n * capCh);
    for (float& s : frames) s = u(rng);
    const float gains[2] = { u(rng) < 0.0f ? 0.0f : 1.0f, std::fabs(u(rng)) };
    std::vector<float> fin(n), mix(n), rec(n), finB(n), mixB(n), recB(n);
    float peak = 0.0f;
    for (int i = 0; i < n; i++) {
        const float* frame = frames.data() + (size_t)i * capCh;
        float fullAcc = 0.0f;
        for (int c = 0; c < capCh; c++) fullAcc += frame[c];
        const float fullNorm = fullAcc / (float)capCh;
        const float a = fullNorm < 0 ? -fullNorm : fullNorm;
        if (a > peak) peak = a;
        aloop::splitCaptureFrame(frame, capCh, inputChannels, gains, ko2, fin[i], mix[i], rec[i]);
    }
    aloop::splitCaptureBlock(frames.data(), n, capCh, inputChannels, gains, ko2, finB.data(), mixB.data(), recB.data());
    const float peakB = aloop::captureMeanPeak(frames.data(), n, capCh);
    bool ok = exact ? sameBits(peak, peakB) : close(peak, peakB);
    for (int i = 0; i < n; i++) {
        ok = ok && (exact ? sameBits(fin[i], finB[i]) && sameBits(mix[i], mixB[i]) && sameBits(rec[i], recB[i])
                          : close(fin[i], finB[i]) && close(mix[i], mixB[i]) && close(rec[i], recB[i]));
    }
    check(ok, exact ? "capture block split matches the per-frame split bit for bit" : "capture block split matches the per-frame split within 2e-7", n, capCh, ko2);
}

static void softKneeHolds() {
    for (int k = 0; k <= 1000000; k++) {
        const float x = (float)k / 1000000.0f * aloop::kSoftKneeLevel;
        check(sameBits(aloop::softKneeOf(x), x) && sameBits(aloop::softKneeOf(-x), -x), "soft knee is the identity at and below -3 dBFS", k, 0, 0);
    }
    float prev = aloop::kSoftKneeLevel;
    float largestSlope = 0.0f;
    const float step = 1.0f / 4096.0f;
    const float twoRoundingsBelowFullScale = 2.0f * (1.0f - std::nextafter(1.0f, 0.0f));
    for (int k = 1; k <= 64 * 4096; k++) {
        const float x = aloop::kSoftKneeLevel + (float)k * step;
        const float y = aloop::softKneeOf(x);
        check(y <= 1.0f && y >= prev - twoRoundingsBelowFullScale && sameBits(aloop::softKneeOf(-x), -y), "soft knee stays at or under full scale, never falls by more than two roundings (-138 dBFS) and is odd", k, 0, 0);
        largestSlope = std::max(largestSlope, (y - prev) / step);
        prev = y;
    }
    check(largestSlope <= 1.001f, "soft knee slope never exceeds one, so the knee has no slope jump", (int)(largestSlope * 1e6f), 0, 0);
    const float justAbove = aloop::softKneeOf(aloop::kSoftKneeLevel + step) - aloop::kSoftKneeLevel;
    check(std::fabs(justAbove / step - 1.0f) < 1e-3f, "soft knee slope is one just above the knee", (int)(justAbove / step * 1e6f), 0, 0);
    std::vector<float> block(64);
    for (int i = 0; i < 64; i++) block[i] = 0.6f * std::sin((float)i);
    std::vector<float> before = block;
    aloop::SoftKneeCounts counts;
    aloop::softKneeBlock(block.data(), 64, aloop::absPeakBlock(block.data(), 64), counts);
    bool same = counts.playedSamples == 64 && counts.aboveKneeSamples == 0 && counts.wouldClipSamples == 0;
    for (int i = 0; i < 64; i++) same = same && sameBits(block[i], before[i]);
    check(same, "a quiet block passes the knee untouched", 0, 0, 0);
    for (int i = 0; i < 64; i++) block[i] = 1.5f * std::sin((float)i * 0.3f);
    aloop::softKneeBlock(block.data(), 64, aloop::absPeakBlock(block.data(), 64), counts);
    check(aloop::absPeakBlock(block.data(), 64) <= 1.0f && counts.wouldClipSamples > 0 && counts.aboveKneeSamples >= counts.wouldClipSamples && counts.playedSamples == 128,
          "a hot block is bounded by full scale, its overs are counted, and every played sample is counted, quiet or hot", (int)counts.aboveKneeSamples, (int)counts.wouldClipSamples, 0);
}

static void mirrorBackoffHolds() {
    aloop::MirrorWriteBackoff backoff;
    int writes = 0;
    for (int block = 0; block < 64 * 10; block++) {
        if (!backoff.shouldWrite()) continue;
        writes++;
        backoff.refused();
    }
    check(writes == aloop::MirrorWriteBackoff::kRefusalsBeforeBackoff + 9, "a refused mirror is retried every 64th block", writes, 0, 0);
    while (!backoff.shouldWrite()) {}
    backoff.wrote();
    int resumed = 0;
    for (int block = 0; block < 100; block++) if (backoff.shouldWrite()) { resumed++; backoff.wrote(); }
    check(resumed == 100 && !backoff.backingOff(), "a mirror that takes a write again is written every block", resumed, 0, 0);
}

static void mirrorPaceHolds() {
    constexpr int n = 64, buffer = 1024;
    for (const double drift : { -200e-6, -11e-6, 11e-6, 200e-6 }) {
        for (const bool paced : { false, true }) {
            aloop::MirrorPace pace(buffer);
            double queued = 256.0;
            int lost = 0, corrections = 0, sinceLast = 1000, closest = 1000;
            for (int block = 0; block < 750 * 600; block++) {
                const int frames = paced ? pace.framesFor(n, (long)queued) : n;
                if (frames != n) {
                    corrections++;
                    closest = std::min(closest, sinceLast);
                    sinceLast = 0;
                }
                sinceLast++;
                if (queued + frames > buffer) lost++;
                else queued += frames;
                queued -= n * (1.0 + drift);
                if (queued < 0.0) { lost++; queued = 0.0; }
            }
            if (paced) {
                check(lost == 0, "a paced mirror loses nothing to a host whose clock differs", lost, (int)(drift * 1e6), corrections);
                check(closest >= aloop::MirrorPace::kBlocksBetweenCorrections - 1 && std::abs(queued - buffer / 2) < 4 * n, "it corrects rarely and holds the ring near half", closest, (int)queued, (int)(drift * 1e6));
            } else if (std::fabs(drift) > 100e-6) {
                check(lost > 0, "[negative-control] an unpaced mirror loses blocks", lost, (int)(drift * 1e6), 0);
            }
        }
    }
    for (const double drift : { -11e-6, 11e-6, 200e-6 }) {
        for (const int rest : { 0, 500 }) {
            aloop::MirrorPace pace(buffer);
            double queued = 0.0, taken = 0.0;
            int lost = 0, unsent = 0;
            const int reads = 750 * 30, blocks = reads + 750 * 600;
            for (int block = 0; block < blocks; block++) {
                const bool reading = block >= reads;
                if (reading && block - reads == 0) lost = 0;
                const int frames = pace.framesFor(n, (long)queued);
                if (frames == 0) unsent += reading;
                else if (queued + frames > buffer) lost++;
                else queued += frames;
                if (!reading) continue;
                taken += n * (1.0 + drift);
                const double packet = 48.0 * (rest && block % rest == 0 ? 8 : 1);
                while (taken >= packet && queued > 0.0) {
                    const double took = std::min(queued, packet);
                    queued -= took;
                    taken -= packet;
                }
            }
            check(lost == 0, "a host that starts reading a full ring loses nothing after it", lost, (int)(drift * 1e6), rest);
            check(unsent < 40, "a full ring is emptied to half at once, not a frame at a time", unsent, (int)(drift * 1e6), rest);
        }
    }
    float x[n], out[n + 1];
    for (int i = 0; i < n; i++) x[i] = 0.5f * std::sin(0.034f * (float)(i + 1));
    for (const int frames : { n - 1, n, n + 1 }) {
        aloop::stretchBlock(x, 0.0f, n, out, frames);
        double bend = 0.0, before = 0.0, last = 0.0;
        for (int i = 0; i < frames; i++) {
            if (i > 0) bend = std::max(bend, std::fabs((double)out[i] - 2.0 * before + last));
            last = before;
            before = out[i];
        }
        check(bend < 0.5 * 0.034 * 0.034 * 2.0 + 0.5 * 0.034 / 32.0, "a stretched block has no step in it", frames, (int)(bend * 1e6), 0);
        check(out[frames - 1] == x[n - 1], "a stretched block ends on the block's last sample", frames, 0, 0);
        if (frames == n) check(std::memcmp(out, x, sizeof x) == 0, "a block of its own length is the same to the bit", frames, 0, 0);
    }
}

int main() {
    softKneeHolds();
    mirrorBackoffHolds();
    mirrorPaceHolds();
    std::mt19937 rng(420);
    const int sizes[] = { 32, 64, 128, 129, 256 };
    for (int n : sizes) {
        for (int playCh : { 1, 2, 3, 4, 8 }) {
            for (int wireCh : { 2, 4 }) {
                for (bool stereo : { false, true }) {
                    outputMatches(rng, n, playCh, wireCh, stereo, 1.0f, 1.0f);
                    outputMatches(rng, n, playCh, wireCh, stereo, 0.0f, 0.0f);
                    outputMatches(rng, n, playCh, wireCh, stereo, 0.98f, 0.0f);
                    outputMatches(rng, n, playCh, wireCh, stereo, 0.01f, 1.0f);
                    outputMatches(rng, n, playCh, wireCh, stereo, 0.5f, 0.5000001f);
                }
            }
        }
        for (int capCh : { 1, 2, 3, 4, 6, 8 }) {
            for (bool ko2 : { false, true }) {
                captureMatches(rng, n, capCh, ko2, false);
            }
        }
    }
    std::printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
    return failures ? 1 : 0;
}

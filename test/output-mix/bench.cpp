#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../../src/dsp/capture_route.h"
#include "../../src/dsp/output_mix.h"

static const int N = 128;
static const int playCh = 2;
static const int wireCh = 2;
static const int capCh = 2;

struct Buffers {
    std::vector<float> loop, fx, mix, fout, gain, master, cue, play, cap, fin, mixOnly, rec;
    std::vector<int16_t> otg;
    Buffers() : loop(N), fx(N), mix(N), fout(N), gain(N), master(N), cue(N), play((size_t)N * playCh), cap((size_t)N * capCh), fin(N), mixOnly(N), rec(N), otg((size_t)N * wireCh) {
        for (int i = 0; i < N; i++) { loop[i] = 0.001f * (float)(i % 37); fx[i] = -0.002f * (float)(i % 23); mix[i] = 0.0005f * (float)(i % 11); fout[i] = 0.003f * (float)(i % 7); }
        for (int i = 0; i < N * capCh; i++) cap[(size_t)i] = 0.0007f * (float)((i * 13) % 101) - 0.03f;
    }
};

__attribute__((noinline)) static float perSampleBlock(Buffers& b, float& audGainNow, float sustainGate, float gate, bool stereoOut, bool otgReady) {
    const float step = 1.0f / 4800.0f;
    float outPeak = 0.0f, masterPeak = 0.0f;
    const float inputRecGain[2] = { 1.0f, 0.0f };
    float inPeak = 0.0f;
    for (int i = 0; i < N; i++) {
        float fullAcc = 0.0f;
        const float* frame = b.cap.data() + (size_t)i * capCh;
        for (int c = 0; c < capCh; c++) fullAcc += frame[c];
        float fullNorm = fullAcc / (float)capCh;
        aloop::splitCaptureFrame(frame, capCh, 2, inputRecGain, false, b.fin[i], b.mixOnly[i], b.rec[i]);
        float a = fullNorm < 0 ? -fullNorm : fullNorm;
        if (a > inPeak) inPeak = a;
    }
    for (int i = 0; i < N; i++) {
        if (audGainNow < sustainGate) { audGainNow += step; if (audGainNow > sustainGate) audGainNow = sustainGate; }
        else if (audGainNow > sustainGate) { audGainNow -= step; if (audGainNow < sustainGate) audGainNow = sustainGate; }
        float masterSample = (b.loop[i] * gate + b.fx[i] + b.mix[i]) * audGainNow;
        float cueSample = b.fout[i] + b.mix[i];
        float* outFrame = b.play.data() + (size_t)i * playCh;
        outFrame[0] = masterSample;
        if (playCh > 1) outFrame[1] = stereoOut ? masterSample : cueSample;
        for (int c = 2; c < playCh; c++) outFrame[c] = cueSample;
        if (otgReady) {
            float mv16 = masterSample * 32768.0f;
            int16_t ms16 = (int16_t)(mv16 > 32767 ? 32767 : (mv16 < -32768 ? -32768 : mv16));
            b.otg[(size_t)i * wireCh + 0] = ms16;
            b.otg[(size_t)i * wireCh + 1] = ms16;
            for (int c = 2; c < wireCh; c++) b.otg[(size_t)i * wireCh + c] = ms16;
        }
        float a = cueSample < 0 ? -cueSample : cueSample;
        float c = masterSample < 0 ? -masterSample : masterSample;
        if (a > outPeak) outPeak = a;
        if (c > masterPeak) masterPeak = c;
    }
    return outPeak + masterPeak + inPeak;
}

__attribute__((noinline)) static float blockwise(Buffers& b, float& audGainNow, float sustainGate, float gate, bool stereoOut, bool otgReady) {
    const float inputRecGain[2] = { 1.0f, 0.0f };
    aloop::splitCaptureBlock(b.cap.data(), N, capCh, 2, inputRecGain, false, b.fin.data(), b.mixOnly.data(), b.rec.data());
    const float inPeak = aloop::captureMeanPeak(b.cap.data(), N, capCh);
    aloop::rampGainBlock(audGainNow, sustainGate, 1.0f / 4800.0f, b.gain.data(), N);
    aloop::mixMasterBlock(b.loop.data(), gate, b.fx.data(), b.mix.data(), b.gain.data(), b.master.data(), N);
    aloop::sumBlock(b.fout.data(), b.mix.data(), b.cue.data(), N);
    aloop::interleaveOutput(b.master.data(), stereoOut ? b.master.data() : b.cue.data(), b.cue.data(), b.play.data(), N, playCh);
    if (otgReady) aloop::mirrorToInt16(b.master.data(), b.otg.data(), N, wireCh);
    return aloop::absPeakBlock(b.cue.data(), N) + aloop::absPeakBlock(b.master.data(), N) + inPeak;
}

int main(int argc, char** argv) {
    const bool block = argc > 1 && argv[1][0] == 'b';
    const int blocks = argc > 2 ? std::atoi(argv[2]) : 20000;
    Buffers b;
    float gain = 1.0f, sink = 0.0f;
    for (int k = 0; k < blocks; k++) {
        sink += block ? blockwise(b, gain, 1.0f, 0.9f, false, true) : perSampleBlock(b, gain, 1.0f, 0.9f, false, true);
        b.loop[(size_t)(k % N)] += 1e-6f;
    }
    std::printf("%s %d blocks sink %g\n", block ? "block" : "per-sample", blocks, (double)sink);
    return 0;
}

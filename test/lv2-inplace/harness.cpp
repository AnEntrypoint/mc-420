#include "host/lv2_host.h"
#include <cmath>
#include <cstdio>
#include <vector>

struct ReferenceFx {
    float gain = 2.0f;
    float y = 0.0f;
    void process(float* buf, int n) {
        for (int i = 0; i < n; i++) {
            const float x = buf[i];
            y = 0.9f * y + 0.1f * std::tanh(gain * x);
            buf[i] = y + 0.5f * x;
        }
    }
};

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const int frames = 128, blocks = 3000;
    aloop::Lv2Host first, second, switching;
    for (aloop::Lv2Host* host : {&first, &second, &switching}) {
        host->loadDir(argv[1], 0);
        host->connect(frames, 1, 48000);
        if (!host->hasPlugins()) { std::printf("lv2-inplace: no plugin loaded: FAIL\n"); return 1; }
    }
    ReferenceFx firstRef, secondRef, switchingRef;
    std::vector<float> chain(frames), x(frames), y(frames), chainRef, xRef, yRef;
    unsigned long t = 0;
    long differing = 0;
    for (int k = 0; k < blocks; k++) {
        for (int i = 0; i < frames; i++, t++) {
            chain[i] = 0.7f * std::sin(0.013f * (float)t) + 0.2f * std::sin(0.31f * (float)t);
            x[i] = 0.5f * std::sin(0.002f * (float)t);
            y[i] = 0.9f * std::cos(0.05f * (float)t);
        }
        chainRef = chain; xRef = x; yRef = y;
        if (k == 1000) { first.setControl("fx/GAIN", 5.0f); firstRef.gain = 5.0f; }
        first.process(chain.data(), frames);
        second.process(chain.data(), frames);
        switching.process(k % 3 == 0 ? x.data() : y.data(), frames);
        firstRef.process(chainRef.data(), frames);
        secondRef.process(chainRef.data(), frames);
        switchingRef.process(k % 3 == 0 ? xRef.data() : yRef.data(), frames);
        for (int i = 0; i < frames; i++) differing += (chain[i] != chainRef[i]) + (x[i] != xRef[i]) + (y[i] != yRef[i]);
    }
    std::printf("lv2-inplace: %d blocks through three hosts, one changing buffers, %ld samples differ: %s\n", blocks, differing, differing ? "FAIL" : "PASS");
    return differing ? 1 : 0;
}

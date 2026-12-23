#include "../../src/dsp/capture_route.h"
#include "../../src/dsp/input_level.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kTone = 220.0;
int failures = 0;

void check(bool ok, const char* what, double value) {
    std::printf("%s  %s (%.6g)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) failures++;
}

std::vector<float> tone(int frames, float left, float right) {
    std::vector<float> x((size_t)frames * 2);
    for (int i = 0; i < frames; i++) {
        const float s = (float)std::sin(2.0 * 3.14159265358979 * kTone * i / kRate);
        x[(size_t)i * 2] = left * s;
        x[(size_t)i * 2 + 1] = right * s;
    }
    return x;
}

}

int main() {
    check(aloop::inputGainOf(aloop::kInputLevelAtUnity) == 1.0f, "the middle of the dial is unity", aloop::inputGainOf(0.5f));
    check(aloop::inputGainOf(64.0f / 127.0f) == 1.0f && aloop::inputGainOf(32768.0f / 65535.0f) == 1.0f && aloop::inputGainOf(63.0f / 127.0f) == 1.0f, "a knob of 128 steps and the page both find unity exactly", aloop::inputGainOf(64.0f / 127.0f));
    check(aloop::inputGainOf(0.0f) == 0.0f && aloop::inputGainOf(-1.0f) == 0.0f, "its lower end is silence", aloop::inputGainOf(0.0f));
    check(std::fabs(20.0 * std::log10(aloop::inputGainOf(1.0f)) - 12.0) < 0.1 && aloop::inputGainOf(2.0f) == 4.0f, "its upper end is 12 dB more", 20.0 * std::log10(aloop::inputGainOf(1.0f)));

    {
        aloop::InputLevels levels;
        std::vector<float> x = tone(kBlock * 10, 0.3f, 0.7f);
        const std::vector<float> before = x;
        for (int b = 0; b < 10; b++) {
            levels.aimAt(0, 0.5f);
            levels.aimAt(1, 0.5f);
            levels.apply(x.data() + b * kBlock * 2, kBlock, 2);
        }
        check(std::memcmp(x.data(), before.data(), x.size() * sizeof(float)) == 0, "at unity the input is the input bit for bit", 0.0);
    }
    {
        aloop::InputLevels levels;
        std::vector<float> x = tone(kRate, 0.5f, 0.5f);
        const std::vector<float> before = x;
        const int blocks = kRate / kBlock;
        for (int b = 0; b < blocks; b++) {
            if (b == 100) levels.aimAt(1, 0.25f);
            levels.apply(x.data() + b * kBlock * 2, kBlock, 2);
        }
        double otherInput = 0.0, worst = 0.0;
        for (int i = 0; i < blocks * kBlock; i++) otherInput = std::max(otherInput, (double)std::fabs(x[(size_t)i * 2] - before[(size_t)i * 2]));
        for (int i = 100 * kBlock + 240; i < blocks * kBlock; i++) worst = std::max(worst, (double)std::fabs(x[(size_t)i * 2 + 1] - 0.25f * before[(size_t)i * 2 + 1]));
        check(otherInput == 0.0, "turning one input leaves the other alone", otherInput);
        check(worst < 1e-6, "after 5 ms the level is there exactly", worst);
    }
    {
        aloop::InputLevels levels;
        std::vector<float> x(kRate * 2, 0.5f);
        const int blocks = kRate / kBlock;
        for (int b = 0; b < blocks; b++) {
            if (b >= 100 && b < 227) levels.aimAt(0, (float)(b - 100) / 127.0f);
            if (b == 300) levels.aimAt(0, 0.0f);
            if (b == 400) levels.aimAt(0, 1.0f);
            levels.apply(x.data() + b * kBlock * 2, kBlock, 2);
        }
        double step = 0.0;
        for (int i = 1; i < blocks * kBlock; i++) step = std::max(step, (double)std::fabs(x[(size_t)i * 2] - x[(size_t)(i - 1) * 2]));
        check(step <= 0.5 * 4.0 / 240.0 + 1e-5, "no step however it is turned: a jump from silence to +12 dB takes 240 samples", step);
        check(x[(size_t)(blocks * kBlock - 1) * 2] == 2.0f, "and arrives", x[(size_t)(blocks * kBlock - 1) * 2]);
    }
    {
        aloop::InputLevels levels;
        levels.aimAt(1, 0.0f);
        std::vector<float> x = tone(kBlock * 8, 0.5f, 0.5f), fin(kBlock), mix(kBlock), rec(kBlock);
        for (int b = 0; b < 8; b++) levels.apply(x.data() + b * kBlock * 2, kBlock, 2);
        const float recordable[2] = { 1.0f, 0.0f };
        aloop::splitCaptureBlock(x.data() + 7 * kBlock * 2, kBlock, 2, 2, recordable, false, fin.data(), mix.data(), rec.data());
        float peaks[2];
        aloop::peaksOfInputs(x.data() + 7 * kBlock * 2, kBlock, 2, peaks);
        check(aloop::captureMeanPeak(mix.data(), kBlock, 1) == 0.0f && aloop::captureMeanPeak(fin.data(), kBlock, 1) > 0.0f, "an input turned down is gone from the mix, the other one is recorded", aloop::captureMeanPeak(fin.data(), kBlock, 1));
        check(peaks[0] > 0.4f && peaks[1] == 0.0f, "each meter shows its own input after the level", peaks[0]);
        std::vector<float> mono(kBlock, 0.5f);
        levels.apply(mono.data(), kBlock, 1);
        check(mono[0] == 0.5f, "a card with one input has one level", mono[0]);
    }
    std::printf("input-level: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

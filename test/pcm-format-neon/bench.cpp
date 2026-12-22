#include "../../src/dsp/pcm_format.h"
#include "pcm_format_before.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {

constexpr int kStereoBlockSamples = 2 * 128;

int formatNamed(const char* name) {
    const char* names[] = { "S32", "S24In32", "Float32", "S24Packed", "S16" };
    for (int f = 0; f < 5; f++) {
        if (strcmp(name, names[f]) == 0) return f;
    }
    return -1;
}

}

extern "C" {

__attribute__((noipa)) void readBefore(const uint8_t* in, int format, float* out, int n) {
    aloop_before::pcmToFloat(in, static_cast<aloop_before::PcmFormat>(format), out, n);
}

__attribute__((noipa)) void readAfter(const uint8_t* in, int format, float* out, int n) {
    aloop::pcmToFloat(in, static_cast<aloop::PcmFormat>(format), out, n);
}

__attribute__((noipa)) void writeBefore(const float* in, int format, uint8_t* out, int n) {
    aloop_before::floatToPcm(in, static_cast<aloop_before::PcmFormat>(format), out, n);
}

__attribute__((noipa)) void writeAfter(const float* in, int format, uint8_t* out, int n) {
    aloop::floatToPcm(in, static_cast<aloop::PcmFormat>(format), out, n);
}

__attribute__((noipa)) void measuredBlocks(bool after, bool write, int format, int blocks, const float* floats, uint8_t* bytes, float* back) {
    for (int b = 0; b < blocks; b++) {
        if (write) (after ? writeAfter : writeBefore)(floats, format, bytes, kStereoBlockSamples);
        else (after ? readAfter : readBefore)(bytes, format, back, kStereoBlockSamples);
    }
}

}

int main(int argc, char** argv) {
    const int format = argc == 5 ? formatNamed(argv[1]) : -1;
    if (format < 0) {
        fprintf(stderr, "usage: bench S32|S24In32|Float32|S24Packed|S16 read|write before|after blocks\n");
        return 2;
    }
    const bool write = strcmp(argv[2], "write") == 0;
    const bool after = strcmp(argv[3], "after") == 0;
    const int blocks = atoi(argv[4]);
    std::mt19937 rng(48000);
    std::uniform_real_distribution<float> level(-1.1f, 1.1f);
    std::vector<float> floats(kStereoBlockSamples), back(kStereoBlockSamples);
    std::vector<uint8_t> bytes((size_t)kStereoBlockSamples * 4);
    for (float& v : floats) v = level(rng);
    for (uint8_t& v : bytes) v = (uint8_t)rng();
    measuredBlocks(after, write, format, blocks, floats.data(), bytes.data(), back.data());
    unsigned sum = 0;
    for (const uint8_t v : bytes) sum = sum * 31u + v;
    for (const float v : back) sum = sum * 31u + (unsigned)(int)(v * 1000.0f);
    printf("%u\n", sum);
    return 0;
}

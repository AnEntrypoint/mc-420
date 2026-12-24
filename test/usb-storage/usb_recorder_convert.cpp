#include "storage/usb_recorder.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <thread>
#include <vector>

static int16_t reference(float s) {
    if (s > 1.0f) s = 1.0f;
    else if (s < -1.0f) s = -1.0f;
    return (int16_t)(s * 32767.0f);
}

template <typename Done>
static bool waitUntil(Done done) {
    for (int tries = 0; tries < 2000; tries++) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

int main(int argc, char** argv) {
    const std::string mount = argc > 1 ? argv[1] : "/dev/shm";
    std::vector<float> in;
    for (float v = -2.0f; v <= 2.0f; v = std::nextafter(v, 3.0f)) { if (std::fabs(v) > 0.999f || std::fabs(v) < 1e-3f || in.size() % 97 == 0) in.push_back(v); if (in.size() > 3000000) break; }
    std::mt19937 rng(7);
    for (int i = 0; i < 500000; i++) in.push_back(std::uniform_real_distribution<float>(-1.5f, 1.5f)(rng));
    const float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, std::nextafter(1.0f, 2.0f), std::nextafter(-1.0f, -2.0f), 1e30f, -1e30f,
                              std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::denorm_min()};
    for (float s : specials) in.push_back(s);
    while (in.size() % 128) in.push_back(0.25f);
    {
        aloop::UsbRecorder rec(mount, 48000, 60, 2);
        rec.start();
        if (!waitUntil([&] { return rec.recording(); })) { printf("not recording\n"); return 1; }
        for (size_t at = 0; at < in.size(); at += 128) {
            if (rec.bufferedSamples() + 128 > rec.ringCapacity() / 2) {
                rec.requestDrain();
                waitUntil([&] { return rec.bufferedSamples() + 128 <= rec.ringCapacity() / 2; });
            }
            rec.pushBlock(in.data() + at, 128);
        }
        rec.requestDrain();
        if (!waitUntil([&] { return rec.bufferedSamples() == 0; })) { printf("the drain thread never emptied the ring\n"); return 1; }
        printf("overruns %llu drains %llu\n", (unsigned long long)rec.overruns(), (unsigned long long)rec.drains());
        if (rec.overruns() != 0) return 1;
    }
    FILE* f = fopen((mount + "/aloop-rec/aloop_chunk_00.wav").c_str(), "rb");
    if (!f) { printf("no chunk file\n"); return 1; }
    std::vector<int16_t> got(in.size());
    fseek(f, 44, SEEK_SET);
    const size_t n = fread(got.data(), sizeof(int16_t), got.size(), f);
    fclose(f);
    size_t diff = 0;
    for (size_t i = 0; i < n; i++) if (got[i] != reference(in[i])) diff++;
    printf("samples %zu read %zu differing from the scalar conversion %zu\n", in.size(), n, diff);
    if (system(("rm -rf '" + mount + "/aloop-rec'").c_str()) != 0) return 2;
    return n == in.size() && diff == 0 ? 0 : 1;
}

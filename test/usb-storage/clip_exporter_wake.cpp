#include "storage/clip_exporter.h"
#include "dsp/sample_pool.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <dirent.h>

using namespace aloop;

static std::set<long> taskIds() {
    std::set<long> out;
    DIR* d = opendir("/proc/self/task");
    while (dirent* e = readdir(d)) if (e->d_name[0] != '.') out.insert(atol(e->d_name));
    closedir(d);
    return out;
}

static long voluntarySwitches(long tid) {
    char path[64];
    snprintf(path, sizeof path, "/proc/self/task/%ld/status", tid);
    FILE* f = fopen(path, "r");
    char line[256];
    long v = -1;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, "voluntary_ctxt_switches: %ld", &v) == 1) break;
    if (f) fclose(f);
    return v;
}

int main(int argc, char** argv) {
    const std::string mount = argc > 1 ? argv[1] : "/dev/shm";
    samplePoolConfigure(64u << 20);
    const std::set<long> before = taskIds();
    auto* ex = new ClipExporter(mount, 48000);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    long worker = -1;
    for (long t : taskIds()) if (!before.count(t)) worker = t;
    const long s0 = voluntarySwitches(worker);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    const long s1 = voluntarySwitches(worker);
    printf("idle worker wakeups in 2 s: %ld\n", s1 - s0);

    bool has[kClipExporterMaxLoopers] = {};
    float wrap[kClipExporterMaxLoopers] = {};
    has[3] = true;
    wrap[3] = 9600.0f;
    ex->trigger(has, wrap, 1234);
    std::vector<float> block(128);
    int pushed = 0;
    std::vector<float> expect;
    while (ex->state() == ClipExportState::Capturing) {
        for (int i = 0; i < 128; i++) block[(size_t)i] = std::sin(0.01f * (float)(pushed + i)) * 0.5f;
        ex->pushBlock(3, block.data(), 128);
        for (int i = 0; i < 128 && (int)expect.size() < 9600; i++) expect.push_back(block[(size_t)i]);
        pushed += 128;
        ex->poll(0);
    }
    const auto t0 = std::chrono::steady_clock::now();
    while (ex->state() == ClipExportState::Writing) std::this_thread::sleep_for(std::chrono::microseconds(200));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const bool done = ex->state() == ClipExportState::Done;
    printf("export state %s after %.1f ms\n", done ? "Done" : "not Done", ms);

    std::string found;
    if (DIR* d = opendir((mount + "/aloop-clips").c_str())) {
        while (dirent* e = readdir(d)) if (e->d_name[0] != '.') found = mount + "/aloop-clips/" + e->d_name;
        closedir(d);
    }
    bool same = false;
    if (FILE* f = fopen((found + "/looper03.wav").c_str(), "rb")) {
        std::vector<float> got(9600);
        fseek(f, 44, SEEK_SET);
        same = fread(got.data(), sizeof(float), got.size(), f) == got.size() && memcmp(got.data(), expect.data(), got.size() * sizeof(float)) == 0;
        fclose(f);
    }
    printf("looper03.wav bit-identical to the pushed samples: %s\n", same ? "yes" : "no");
    const auto j0 = std::chrono::steady_clock::now();
    delete ex;
    const double joinMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - j0).count();
    printf("destructor joined the worker in %.2f ms\n", joinMs);
    if (argc > 2) printf("kept %s\n", found.c_str());
    else if (!found.empty()) { std::string rm = "rm -rf '" + mount + "/aloop-clips'"; if (system(rm.c_str()) != 0) return 2; }
    return done && same ? 0 : 1;
}

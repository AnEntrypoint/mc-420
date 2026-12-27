#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "snacPeriodTracker.h"
#include "snac_legacy.h"
#include "../../src/dsp/pitch_lock_guard.h"

static const int kSr = 48000;
static int kBlock = 64;

static bool readWav(const char* path, std::vector<float>& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(f);
    if (d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) return false;
    size_t p = 12;
    int fmt = 0, ch = 0, bits = 0;
    while (p + 8 <= d.size()) {
        uint32_t len = d[p + 4] | (d[p + 5] << 8) | (d[p + 6] << 16) | ((uint32_t)d[p + 7] << 24);
        if (!memcmp(d.data() + p, "fmt ", 4)) {
            fmt = d[p + 8] | (d[p + 9] << 8);
            ch = d[p + 10] | (d[p + 11] << 8);
            bits = d[p + 22] | (d[p + 23] << 8);
        } else if (!memcmp(d.data() + p, "data", 4)) {
            size_t end = p + 8 + len;
            if (end > d.size()) end = d.size();
            if (ch < 1) return false;
            for (size_t q = p + 8; q + (size_t)(bits / 8) * ch <= end; q += (size_t)(bits / 8) * ch) {
                if (fmt == 1 && bits == 16) out.push_back((int16_t)(d[q] | (d[q + 1] << 8)) / 32768.0f);
                else if (fmt == 3 && bits == 32) { float v; memcpy(&v, &d[q], 4); out.push_back(v); }
                else return false;
            }
            return true;
        }
        p += 8 + len + (len & 1);
    }
    return false;
}

static bool writeF32(const std::string& path, const std::vector<float>& v) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fwrite(v.data(), sizeof(float), v.size(), f);
    fclose(f);
    return true;
}

static bool readF32(const std::string& path, std::vector<float>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    float v;
    while (fread(&v, sizeof v, 1, f) == 1) out.push_back(v);
    fclose(f);
    return true;
}

static std::string liftsPath(const std::string& trace) {
    const size_t at = trace.rfind(".new.f32");
    return at == std::string::npos ? std::string() : trace.substr(0, at) + ".lifts.f32";
}

static float liftOf(const SnacPeriodTracker& t) { return (float)t.octavesLow(); }
static float liftOf(const SnacPeriodTrackerLegacy&) { return 0.0f; }

template <class T>
static double runTracker(const std::vector<float>& x, std::vector<float>& hz, std::vector<float>& lifts) {
    std::unique_ptr<T> t(new T());
    hz.clear();
    lifts.clear();
    auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < x.size(); i++) {
        t->tick(x[i]);
        if ((i + 1) % kBlock == 0) {
            float v = (t->m_periodValid && t->m_periodF > 0.0f) ? (float)kSr / t->m_periodF : 0.0f;
            hz.push_back(v);
            lifts.push_back(liftOf(*t));
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return x.empty() ? 0.0 : secs * 1e9 / (double)x.size();
}

struct Note { double hz; double seconds; double amp; };

static void synthSequence(const std::vector<Note>& notes, std::vector<float>& out, int harmonics, double vibratoCents) {
    double phase = 0.0;
    for (const Note& n : notes) {
        size_t len = (size_t)(n.seconds * kSr);
        for (size_t i = 0; i < len; i++) {
            double t = (double)i / kSr;
            double vib = vibratoCents > 0.0 ? pow(2.0, vibratoCents * sin(2.0 * M_PI * 5.5 * t) / 1200.0) : 1.0;
            double f = n.hz * vib;
            phase += f / kSr;
            if (phase > 1e6) phase -= floor(phase);
            double s = 0.0;
            if (n.hz > 0.0) {
                for (int h = 1; h <= harmonics; h++) {
                    if (f * h > 0.45 * kSr) break;
                    s += sin(2.0 * M_PI * phase * h + 0.7 * h) / pow((double)h, 1.1);
                }
            }
            double env = std::min(1.0, t / 0.004) * std::min(1.0, (n.seconds - t) / 0.004);
            out.push_back((float)(0.25 * n.amp * env * s));
        }
    }
}

static int envInt(const char* k, int d) { const char* v = getenv(k); return v ? atoi(v) : d; }
static float envFloat(const char* k, float d) { const char* v = getenv(k); return v ? (float)atof(v) : d; }

static int runGuard(int argc, char** argv) {
    aloop::PitchLockGuard::Params p;
    p.octaveConfirmBlocks = envInt("GUARD_CONFIRM", p.octaveConfirmBlocks);
    p.octaveHardConfirmBlocks = envInt("GUARD_HARD", p.octaveHardConfirmBlocks);
    p.freshOnsetConfirmBlocks = envInt("GUARD_ONSET", p.freshOnsetConfirmBlocks);
    p.anchorSmoothCoeff = envFloat("GUARD_SMOOTH", p.anchorSmoothCoeff);
    p.confirmedJumpSmoothCoeff = envFloat("GUARD_JUMP_SMOOTH", p.confirmedJumpSmoothCoeff);
    for (int a = 2; a + 1 < argc; a += 2) {
        std::vector<float> in, lifts, out;
        if (!readF32(argv[a], in)) { fprintf(stderr, "cannot read %s\n", argv[a]); return 1; }
        readF32(liftsPath(argv[a]), lifts);
        aloop::PitchLockGuard g(p);
        aloop::OctaveRestore restore;
        g.setUpdateInterval((float)kBlock / (float)kSr);
        for (size_t i = 0; i < in.size(); i++)
            out.push_back(restore.apply(g.update(in[i]), in[i], i < lifts.size() ? (int)lifts[i] : 0));
        writeF32(argv[a + 1], out);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (const char* b = getenv("BENCH_BLOCK")) kBlock = atoi(b);
    if (argc >= 2 && !strcmp(argv[1], "guard")) return runGuard(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "synth")) {
        std::string dir = argv[2];
        uint32_t seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; };
        std::vector<Note> leaps;
        std::vector<float> truthHz;
        double cur = 110.0;
        const double intervals[] = { 7, -5, 12, -12, 4, -7, 9, -3, 12, 5, -12, 2, 19, -19, -2, 7 };
        for (int k = 0; k < 64; k++) {
            double iv = intervals[k % 16];
            double next = cur * pow(2.0, iv / 12.0);
            if (next < 70.0 || next > 1100.0) next = cur * pow(2.0, -iv / 12.0);
            cur = next;
            double dur = 0.25 + 0.25 * rnd();
            leaps.push_back({ cur, dur, 0.6 + 0.4 * rnd() });
            if (k % 8 == 7) leaps.push_back({ 0.0, 0.15, 0.0 });
        }
        std::vector<float> legato;
        synthSequence(leaps, legato, 8, 0.0);
        std::vector<float> vib;
        synthSequence(leaps, vib, 8, 25.0);
        std::vector<float> truth;
        for (const Note& n : leaps) {
            size_t len = (size_t)(n.seconds * kSr);
            for (size_t i = 0; i < len; i++) truth.push_back((float)n.hz);
        }
        writeF32(dir + "/synth_leaps.f32", legato);
        writeF32(dir + "/synth_vibrato.f32", vib);
        writeF32(dir + "/synth_truth.f32", truth);
        printf("synth: %zu samples, %zu notes\n", legato.size(), leaps.size());
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: bench synth <dir> | bench <outdir> <in.wav|in.f32>...\n");
        return 2;
    }
    std::string outDir = argv[1];
    double nsLegacy = 0.0, nsNew = 0.0;
    size_t total = 0;
    for (int a = 2; a < argc; a++) {
        std::string path = argv[a];
        std::vector<float> x;
        if (path.size() > 4 && path.substr(path.size() - 4) == ".f32") {
            FILE* f = fopen(path.c_str(), "rb");
            if (!f) { fprintf(stderr, "cannot read %s\n", path.c_str()); return 1; }
            float v;
            while (fread(&v, sizeof v, 1, f) == 1) x.push_back(v);
            fclose(f);
        } else if (!readWav(path.c_str(), x)) {
            fprintf(stderr, "cannot read %s\n", path.c_str());
            return 1;
        }
        std::string stem = path.substr(path.find_last_of('/') + 1);
        stem = stem.substr(0, stem.find_last_of('.'));
        std::vector<float> hzLegacy, hzNew, liftsLegacy, liftsNew;
        double l = runTracker<SnacPeriodTrackerLegacy>(x, hzLegacy, liftsLegacy);
        double n = runTracker<SnacPeriodTracker>(x, hzNew, liftsNew);
        nsLegacy += l * (double)x.size();
        nsNew += n * (double)x.size();
        total += x.size();
        writeF32(outDir + "/" + stem + ".legacy.f32", hzLegacy);
        writeF32(outDir + "/" + stem + ".new.f32", hzNew);
        writeF32(outDir + "/" + stem + ".lifts.f32", liftsNew);
    }
    printf("cost ns/sample: legacy %.1f new %.1f (%.2fx) over %zu samples\n",
           nsLegacy / (double)total, nsNew / (double)total, nsLegacy / nsNew, total);
    return 0;
}

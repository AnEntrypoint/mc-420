#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"

#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kN = 64;
constexpr double kRate = 48000.0;
constexpr int kWindow = 1 << 18;
constexpr int kSettle = 4096;
constexpr int kLeadBeforeEnd = 300000;

struct Controls {
    std::map<std::string, float*> zones;
    bool first = false;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) first = std::strcmp(n, "looper 0") == 0; }
    void closeBox() {}
    void add(const char* n, float* z) { if (first) zones[n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

enum class Signal { Noise, Sine10k };

struct Scenario { const char* name; double beats; double bpm; double slope; Signal signal; };

struct Source {
    Signal signal;
    uint32_t state = 22222u;
    long t = 0;
    float next() {
        const long at = t++;
        if (signal == Signal::Sine10k) return 0.5f * (float)std::sin(2.0 * M_PI * 10000.0 * (double)at / kRate);
        state = state * 1664525u + 1013904223u;
        return (float)((double)state / 4294967296.0 - 0.5);
    }
};

class Player {
public:
    Player() : m_pool(std::make_unique<aloop::SamplePool>()) {
        if (!m_pool->init(48u << 20)) {
            std::fprintf(stderr, "sample pool allocation failed\n");
            std::exit(2);
        }
        m_engine = std::make_unique<aloop::LoopEngine>(m_pool.get());
        m_engine->buildUserInterface(&m_ui);
        m_inputs.masterPhase = m_phase.data();
        m_inputs.prevFiltIn = m_in.data();
        m_inputs.effSpeed = 1.0f;
        m_inputs.manualSpeed = 1.0f;
        m_inputs.recordedBeats = 64.0f;
    }
    void set(const char* name, double v) { *m_ui.zones.at(name) = (float)v; }
    void masterLen(double len, double slope) { m_inputs.masterLen = (float)len; m_inputs.effSpeed = (float)slope; }
    const float* run(const float* in, const double* phase) {
        std::memcpy(m_in.data(), in, sizeof(float) * kN);
        std::memcpy(m_phase.data(), phase, sizeof(double) * kN);
        m_engine->compute(kN, m_inputs, m_out.data(), nullptr);
        return m_out.data();
    }

private:
    std::unique_ptr<aloop::SamplePool> m_pool;
    std::unique_ptr<aloop::LoopEngine> m_engine;
    Controls m_ui;
    aloop::LoopEngine::Inputs m_inputs{};
    std::vector<float> m_in = std::vector<float>(kN);
    std::vector<double> m_phase = std::vector<double>(kN);
    std::vector<float> m_out = std::vector<float>(kN);
};

long double catmullRomLong(long double fr, long double ym1, long double y0, long double y1, long double y2) {
    return y0 + 0.5L * fr * ((y1 - ym1) + fr * ((2.0L * ym1 - 5.0L * y0 + 4.0L * y1 - y2) + fr * (3.0L * (y0 - y1) + y2 - ym1)));
}

void fft(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = -2.0 * M_PI / (double)len;
        const std::complex<double> unit(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; k++) {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= unit;
            }
        }
    }
}

std::vector<double> octaveEnergies(const std::vector<double>& x, std::vector<double>& edgesHz) {
    std::vector<std::complex<double>> spectrum(x.size());
    for (size_t i = 0; i < x.size(); i++) {
        const double hann = 0.5 - 0.5 * std::cos(2.0 * M_PI * (double)i / (double)x.size());
        spectrum[i] = x[i] * hann;
    }
    fft(spectrum);
    edgesHz.clear();
    for (double f = 23.4375; f < kRate / 2.0; f *= 2.0) edgesHz.push_back(f);
    std::vector<double> energy(edgesHz.size(), 0.0);
    for (size_t k = 1; k < x.size() / 2; k++) {
        const double hz = (double)k * kRate / (double)x.size();
        for (size_t b = 0; b < edgesHz.size(); b++) {
            const double top = b + 1 < edgesHz.size() ? edgesHz[b + 1] : kRate / 2.0;
            if (hz >= edgesHz[b] && hz < top) { energy[b] += std::norm(spectrum[k]); break; }
        }
    }
    return energy;
}

double db(double ratio) { return 10.0 * std::log10(ratio + 1e-30); }

bool measure(const Scenario& sc) {
    const long takeBlocks = (long)std::round(sc.beats * kRate * 60.0 / sc.bpm / kN);
    const double len = (double)(takeBlocks * kN - 1);
    Player viaFloat, viaDouble;
    Source source{sc.signal};
    std::vector<float> fed;
    fed.reserve((size_t)len + 8192);
    std::vector<float> in(kN);
    std::vector<double> zeroPhase(kN, 0.0), phaseD(kN), phaseF(kN);
    std::vector<long double> exact(kN);
    for (Player* p : { &viaFloat, &viaDouble }) { p->set("play", 1.0); p->set("rec", 1.0); }
    for (long b = 0; b < takeBlocks; b++) {
        for (int i = 0; i < kN; i++) { in[(size_t)i] = source.next(); fed.push_back(in[(size_t)i]); }
        viaFloat.run(in.data(), zeroPhase.data());
        viaDouble.run(in.data(), zeroPhase.data());
    }
    for (Player* p : { &viaFloat, &viaDouble }) p->set("rec", 0.0);
    for (int i = 0; i < kN; i++) { in[(size_t)i] = source.next(); fed.push_back(in[(size_t)i]); }
    viaFloat.run(in.data(), zeroPhase.data());
    viaDouble.run(in.data(), zeroPhase.data());
    for (Player* p : { &viaFloat, &viaDouble }) p->masterLen(len, sc.slope);
    const long playBlocks = (kSettle + kWindow) / kN + 1;
    const long double startPhase = (long double)(len - kLeadBeforeEnd);
    std::vector<double> errFloat, errDouble, reference;
    for (long b = 0; b < playBlocks; b++) {
        for (int i = 0; i < kN; i++) {
            in[(size_t)i] = source.next();
            if (fed.size() < (size_t)len + 4096) fed.push_back(in[(size_t)i]);
            long double pos = startPhase + (long double)(b * kN + i) * (long double)sc.slope;
            pos -= std::floor(pos / (long double)len) * (long double)len;
            exact[(size_t)i] = pos;
            phaseD[(size_t)i] = (double)pos;
            phaseF[(size_t)i] = (double)(float)phaseD[(size_t)i];
        }
        const float* outF = viaFloat.run(in.data(), phaseF.data());
        const float* outD = viaDouble.run(in.data(), phaseD.data());
        for (int i = 0; i < kN; i++) {
            const long k = b * kN + i;
            if (k < kSettle || (long)reference.size() >= kWindow) continue;
            const long double pos = exact[(size_t)i];
            const long base = (long)pos;
            const bool clearOfSeam = pos >= (long double)(aloop::LoopEngine::kSeam + 4) && base + 4 < (long)len;
            long double ref = 0.0L;
            if (clearOfSeam)
                ref = catmullRomLong(pos - (long double)base, fed[(size_t)base - 1], fed[(size_t)base], fed[(size_t)base + 1], fed[(size_t)base + 2]);
            reference.push_back((double)ref);
            errFloat.push_back(clearOfSeam ? (double)((long double)outF[i] - ref) : 0.0);
            errDouble.push_back(clearOfSeam ? (double)((long double)outD[i] - ref) : 0.0);
        }
    }
    std::vector<double> edges;
    const std::vector<double> sig = octaveEnergies(reference, edges);
    const std::vector<double> ef = octaveEnergies(errFloat, edges);
    const std::vector<double> ed = octaveEnergies(errDouble, edges);
    double sigTotal = 0.0, efTotal = 0.0, edTotal = 0.0;
    for (size_t b = 0; b < edges.size(); b++) { sigTotal += sig[b]; efTotal += ef[b]; edTotal += ed[b]; }
    std::printf("%s: %.0f-sample master, slope %.5f: position error against long double, float %.1f dB, double %.1f dB of the signal\n",
                sc.name, len, sc.slope, db(efTotal / sigTotal), db(edTotal / sigTotal));
    for (size_t b = 0; b < edges.size(); b++) {
        const double top = b + 1 < edges.size() ? edges[b + 1] : kRate / 2.0;
        if (sig[b] <= 0.0) continue;
        std::printf("  %7.0f-%5.0f Hz  float %7.1f dB  double %7.1f dB\n", edges[b], top, db(ef[b] / sigTotal), db(ed[b] / sigTotal));
    }
    return db(edTotal / sigTotal) < -90.0 && edTotal <= efTotal;
}

}

int main() {
    const Scenario scenarios[] = {
        {"64-beat noise loop at 120 bpm", 64, 120, 1.00004, Signal::Noise},
        {"64-beat noise loop at 120 bpm", 64, 120, 0.999, Signal::Noise},
        {"64-beat noise loop at 90 bpm", 64, 90, 1.00004, Signal::Noise},
        {"64-beat noise loop at 90 bpm", 64, 90, 0.999, Signal::Noise},
        {"64-beat 10 kHz sine loop at 120 bpm", 64, 120, 1.00004, Signal::Sine10k},
        {"64-beat 10 kHz sine loop at 90 bpm", 64, 90, 1.00004, Signal::Sine10k},
        {"64-beat 10 kHz sine loop at 90 bpm", 64, 90, 0.999, Signal::Sine10k},
    };
    int failed = 0;
    for (const Scenario& sc : scenarios) if (!measure(sc)) failed++;
    std::printf("phase precision: %s\n", failed ? "FAIL" : "PASS");
    return failed ? 1 : 0;
}

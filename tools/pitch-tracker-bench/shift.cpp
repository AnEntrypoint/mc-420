#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "soladSnacOctaver.h"
#include "solad_legacy.h"

static const int kSr = 48000;

static void fft(std::vector<std::complex<double>>& a) {
    size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * M_PI / (double)len;
        std::complex<double> wl(cos(ang), sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0);
            for (size_t k = 0; k < len / 2; k++) {
                std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

static std::vector<float> tone(double f0, double secs, double vibCents) {
    std::vector<float> x((size_t)(secs * kSr));
    double ph = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        double t = (double)i / kSr;
        double f = f0 * pow(2.0, vibCents * sin(2.0 * M_PI * 5.5 * t) / 1200.0);
        ph += f / kSr;
        double s = 0.0;
        for (int h = 1; h <= 10 && f * h < 20000.0; h++) s += sin(2.0 * M_PI * ph * h + 0.4 * h) / h;
        x[i] = (float)(0.3 * s * std::min(1.0, t / 0.01));
    }
    return x;
}

static double harmonicNoiseDb(const std::vector<float>& y, double f0, double vibCents) {
    const size_t N = 8192;
    double harm = 0.0, rest = 0.0;
    std::vector<double> win(N);
    for (size_t i = 0; i < N; i++) win[i] = 0.5 - 0.5 * cos(2.0 * M_PI * i / (N - 1));
    for (size_t start = kSr / 2; start + N <= y.size(); start += N / 2) {
        std::vector<std::complex<double>> a(N);
        for (size_t i = 0; i < N; i++) a[i] = y[start + i] * win[i];
        fft(a);
        double tolCents = vibCents + 35.0;
        for (size_t k = 1; k < N / 2; k++) {
            double hz = (double)k * kSr / N;
            if (hz < 40.0 || hz > 16000.0) continue;
            double p = std::norm(a[k]);
            double h = hz / f0;
            double nearest = std::max(1.0, std::round(h));
            double c = fabs(1200.0 * log2(h / nearest));
            if (c <= tolCents || fabs(hz - nearest * f0) <= 2.0 * kSr / N) harm += p; else rest += p;
        }
    }
    return 10.0 * log10((rest + 1e-30) / (harm + 1e-30));
}

static int clicks(const std::vector<float>& y) {
    const size_t W = 256;
    std::vector<double> d2(y.size(), 0.0);
    for (size_t i = 2; i < y.size(); i++) d2[i] = fabs((double)y[i] - 2.0 * y[i - 1] + y[i - 2]);
    double run = 0.0;
    int n = 0;
    size_t last = 0;
    for (size_t i = 0; i < d2.size(); i++) {
        run += d2[i];
        if (i >= W) run -= d2[i - W];
        if (i < W + kSr / 2) continue;
        double mean = run / (double)W;
        if (d2[i] > 6.0 * mean + 1e-4 && i - last > 64) { n++; last = i; }
    }
    return n;
}

template <class E>
static std::vector<float> render(const std::vector<float>& x, float scale, double& ns) {
    std::unique_ptr<E> e(new E());
    e->setPitchScale(scale);
    std::vector<float> y(x.size(), 0.0f);
    auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < x.size(); i += 64) {
        int n = (int)std::min<size_t>(64, x.size() - i);
        e->processBlock(&x[i], &y[i], n);
    }
    ns += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 1e9;
    return y;
}

int main() {
    const double f0s[] = { 82.4, 110.0, 196.0, 329.6, 523.3, 880.0 };
    const int semis[] = { -12, -7, -5, 3, 7, 12, 19 };
    const double vibs[] = { 0.0, 25.0 };
    double nsOld = 0.0, nsNew = 0.0, sumOld = 0.0, sumNew = 0.0;
    int clicksOld = 0, clicksNew = 0, cases = 0, better = 0, worse = 0;
    size_t samples = 0;
    for (double vib : vibs) {
        for (double f0 : f0s) {
            std::vector<float> x = tone(f0, 2.5, vib);
            for (int st : semis) {
                float scale = (float)pow(2.0, st / 12.0);
                std::vector<float> a = render<EngineSoladSnacLegacy>(x, scale, nsOld);
                std::vector<float> b = render<EngineSoladSnac>(x, scale, nsNew);
                double ha = harmonicNoiseDb(a, f0 * scale, vib), hb = harmonicNoiseDb(b, f0 * scale, vib);
                int ca = clicks(a), cb = clicks(b);
                sumOld += ha; sumNew += hb; clicksOld += ca; clicksNew += cb; cases++;
                samples += x.size();
                if (hb < ha - 0.5) better++;
                if (hb > ha + 0.5) worse++;
                printf("f0=%6.1f vib=%2.0f st=%+3d  noise/harm dB legacy %7.2f new %7.2f  clicks %5d %5d\n", f0, vib, st, ha, hb, ca, cb);
            }
        }
    }
    printf("summary: %d cases, mean noise/harm dB legacy %.2f new %.2f, better %d worse %d (0.5 dB), clicks %d -> %d, ns/sample %.1f -> %.1f\n",
           cases, sumOld / cases, sumNew / cases, better, worse, clicksOld, clicksNew, nsOld / samples, nsNew / samples);
    bool pass = sumNew <= sumOld && worse <= 2;
    printf("shifter-bench: %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}

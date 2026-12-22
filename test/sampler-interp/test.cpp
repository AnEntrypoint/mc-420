#include "sampler/sampler.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

namespace {

using aloop::Sampler;
using aloop::samplePool;

constexpr double kPi = 3.14159265358979323846;
constexpr double kRate = 48000.0;
constexpr int kBlock = 64;
constexpr int kNoiseFrames = 1 << 17;
constexpr int kFft = 4096;
constexpr int kSegments = 16;
constexpr int kSkip = 4096;
constexpr double kNoiseRms = 4000.0;

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

void fft(std::vector<std::complex<double>>& a, bool inverse) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2.0 * kPi / (double)len * (inverse ? 1.0 : -1.0);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; k++) {
                const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

std::vector<int> bandNoise(double loHz, double hiHz, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> phase(0.0, 2.0 * kPi);
    std::vector<std::complex<double>> spec((size_t)kNoiseFrames);
    for (int k = 1; k < kNoiseFrames / 2; k++) {
        const double hz = (double)k * kRate / kNoiseFrames;
        if (hz < loHz || hz > hiHz) continue;
        spec[(size_t)k] = std::polar(1.0, phase(rng));
        spec[(size_t)(kNoiseFrames - k)] = std::conj(spec[(size_t)k]);
    }
    fft(spec, true);
    double power = 0.0;
    for (const auto& c : spec) power += c.real() * c.real();
    const double scale = kNoiseRms / std::sqrt(power / kNoiseFrames);
    std::vector<int> out((size_t)kNoiseFrames);
    for (int i = 0; i < kNoiseFrames; i++) out[(size_t)i] = (int)std::lround(std::clamp(spec[(size_t)i].real() * scale, -32767.0, 32767.0));
    return out;
}

constexpr double kToneHz[3] = { 1000.0, 3000.0, 5000.0 };

std::vector<int> tones() {
    std::vector<int> out((size_t)kNoiseFrames);
    const double amplitude = kNoiseRms * std::sqrt(2.0 / 3.0);
    for (int i = 0; i < kNoiseFrames; i++) {
        double v = 0.0;
        for (const double hz : kToneHz) v += amplitude * std::sin(2.0 * kPi * hz * i / kRate);
        out[(size_t)i] = (int)std::lround(v);
    }
    return out;
}

std::vector<float> storedTake(const std::vector<int>& captured) {
    long start = -1, end = -1;
    for (long k = 0; k < (long)captured.size(); k++) {
        const int a = std::abs(captured[(size_t)k]);
        if (a > Sampler::TRIM_THRESH && start < 0) start = k;
        if (a > 0) end = k;
    }
    std::vector<float> out;
    if (start < 0 || end < start) return out;
    start = std::max<long>(0, start - Sampler::PREROLL);
    const long len = end - start + 1;
    for (long k = 0; k < len; k++) out.push_back((float)captured[(size_t)(start + k)]);
    const long fin = std::min<long>(len, Sampler::LEAD_DECLICK);
    for (long i = 0; i < fin; i++) out[(size_t)i] = (float)(short)(out[(size_t)i] * ((float)i / (float)fin));
    const long fout = std::min<long>(len, Sampler::EDGE_FADE);
    for (long i = 0; i < fout; i++) {
        const long j = len - 1 - i;
        out[(size_t)j] = (float)(short)(out[(size_t)j] * ((float)i / (float)fout));
    }
    return out;
}

float linearAt(const std::vector<float>& s, double pos) {
    const int len = (int)s.size();
    if (pos < 0.0) pos = 0.0;
    const int i0 = (int)pos;
    if (i0 >= len) return 0.0f;
    float frac = (float)(pos - (double)i0);
    if (frac < 0.0f) frac = 0.0f;
    const float a = s[(size_t)i0];
    const float b = i0 + 1 < len ? s[(size_t)i0 + 1] : a;
    return a * (1.0f - frac) + b * frac;
}

float cubicAt(const std::vector<float>& s, double pos) {
    const int len = (int)s.size();
    if (pos < 0.0) pos = 0.0;
    const int i1 = (int)pos;
    if (i1 >= len) return 0.0f;
    float frac = (float)(pos - (double)i1);
    if (frac < 0.0f) frac = 0.0f;
    const int i0 = i1 > 0 ? i1 - 1 : 0;
    const int i2 = i1 + 1 < len ? i1 + 1 : i1;
    const int i3 = i1 + 2 < len ? i1 + 2 : i2;
    const float c1 = frac * (-0.5f + frac * (1.0f - 0.5f * frac));
    const float c2 = 1.0f + frac * frac * (1.5f * frac - 2.5f);
    const float c3 = frac * (0.5f + frac * (2.0f - 1.5f * frac));
    const float c4 = 0.5f * frac * frac * (frac - 1.0f);
    return s[(size_t)i0] * c1 + s[(size_t)i1] * c2 + s[(size_t)i2] * c3 + s[(size_t)i3] * c4;
}

template <typename Kernel>
std::vector<double> resample(const std::vector<float>& s, double rate, int frames, Kernel kernel) {
    std::vector<double> out((size_t)frames);
    double pos = 0.0;
    for (int i = 0; i < frames; i++, pos += rate) out[(size_t)i] = kernel(s, pos);
    return out;
}

struct Played {
    std::vector<double> lsb;
    std::vector<float> stored;
};

Played play(const std::vector<int>& noise, int note, int frames) {
    auto s = std::make_unique<Sampler>();
    std::vector<float> scratch(kBlock, 0.0f);
    s->pushEvent(Sampler::EV_REC_START, -1, 0);
    s->renderInto(scratch.data(), kBlock);
    for (int at = 0; at < kNoiseFrames; at += kBlock) s->captureBlock(noise.data() + at, kBlock);
    s->pushEvent(Sampler::EV_REC_STOP, 0, 0);
    s->renderInto(scratch.data(), kBlock);
    Played p;
    p.stored = storedTake(noise);
    s->pushEvent(Sampler::EV_NOTE_ON, note, 127);
    for (int at = 0; at < frames; at += kBlock) {
        std::fill(scratch.begin(), scratch.end(), 0.0f);
        s->renderInto(scratch.data(), kBlock);
        for (const float v : scratch) p.lsb.push_back(32768.0 * (double)v);
    }
    p.lsb.resize((size_t)frames);
    return p;
}

std::vector<double> psd(const std::vector<double>& x) {
    std::vector<double> sum(kFft / 2 + 1, 0.0);
    std::vector<std::complex<double>> a((size_t)kFft);
    for (int seg = 0; seg < kSegments; seg++) {
        const size_t from = (size_t)kSkip + (size_t)seg * kFft / 2;
        for (int i = 0; i < kFft; i++) {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * i / kFft);
            a[(size_t)i] = std::complex<double>(x[from + (size_t)i] * w, 0.0);
        }
        fft(a, false);
        for (int k = 0; k <= kFft / 2; k++) sum[(size_t)k] += std::norm(a[(size_t)k]);
    }
    return sum;
}

double bandMean(const std::vector<double>& p, double loHz, double hiHz) {
    double s = 0.0;
    int n = 0;
    for (int k = 0; k <= kFft / 2; k++) {
        const double hz = (double)k * kRate / kFft;
        if (hz < loHz || hz > hiHz) continue;
        s += p[(size_t)k];
        n++;
    }
    return n ? s / n : 0.0;
}

double db(double ratio) { return 10.0 * std::log10(std::max(ratio, 1e-30)); }

double power(const std::vector<double>& x) {
    double s = 0.0;
    for (size_t i = (size_t)kSkip; i < (size_t)kSkip + (size_t)kSegments * kFft / 2; i++) s += x[i] * x[i];
    return s / ((double)kSegments * kFft / 2);
}

double worstDifference(const std::vector<double>& a, const std::vector<double>& b) {
    double worst = 0.0;
    for (size_t i = 0; i < a.size() && i < b.size(); i++) worst = std::max(worst, std::fabs(a[i] - b[i]));
    return worst;
}

struct Figures {
    double droop[3];
    double beyond;
};

constexpr double kDroopHz[3] = { 10000.0, 12000.0, 15000.0 };

Figures whiteFigures(const std::vector<double>& out, double rate) {
    const std::vector<double> p = psd(out);
    const double pass = bandMean(p, 1000.0, 4000.0);
    Figures f{};
    for (int i = 0; i < 3; i++) f.droop[i] = db(bandMean(p, kDroopHz[i] - 250.0, kDroopHz[i] + 250.0) / pass);
    const double transposedNyquist = 0.5 * kRate * rate;
    f.beyond = transposedNyquist < 0.5 * kRate - 1000.0 ? db(bandMean(p, transposedNyquist + 500.0, 0.5 * kRate - 500.0) / pass) : 0.0;
    return f;
}

double spurs(const std::vector<double>& out, double rate) {
    const std::vector<double> p = psd(out);
    const double binHz = kRate / kFft;
    double tone = 0.0, rest = 0.0;
    for (int k = 1; k < kFft / 2; k++) {
        const double hz = (double)k * binHz;
        bool near = false;
        for (const double t : kToneHz) near = near || std::fabs(hz - t * rate) <= 12.0 * binHz;
        (near ? tone : rest) += p[(size_t)k];
    }
    return db(rest / tone);
}

void transposition(const std::vector<int>& white, const std::vector<int>& above, const std::vector<int>& sines, int semitones) {
    const int note = Sampler::ROOT_NOTE + semitones;
    const double rate = std::pow(2.0, semitones / 12.0);
    const int frames = kSkip + kSegments * kFft / 2 + kFft;
    const Played w = play(white, note, frames);
    const std::vector<double> lin = resample(w.stored, rate, frames, linearAt);
    const std::vector<double> cub = resample(w.stored, rate, frames, cubicAt);
    const double offCubic = worstDifference(w.lsb, cub);
    const double offLinear = worstDifference(w.lsb, lin);
    std::printf("INFO %+d semitones: the sampler differs from Catmull-Rom by at most %.2g LSB and from linear by %.1f LSB\n", semitones, offCubic, offLinear);
    expect(offCubic <= 0.03 && offLinear > 10.0, semitones > 0 ? "+7 semitones reads with the cubic kernel" : "-5 semitones reads with the cubic kernel");

    const Figures before = whiteFigures(lin, rate);
    const Figures after = whiteFigures(w.lsb, rate);
    std::printf("RESULT %+d semitones white noise, level against 1-4 kHz: 10 kHz %.2f -> %.2f dB, 12 kHz %.2f -> %.2f dB, 15 kHz %.2f -> %.2f dB (linear -> cubic)\n",
                semitones, before.droop[0], after.droop[0], before.droop[1], after.droop[1], before.droop[2], after.droop[2]);
    bool flatter = true;
    for (int i = 0; i < 3; i++) flatter = flatter && after.droop[i] > before.droop[i];
    expect(flatter, "cubic droops less than linear at 10, 12 and 15 kHz");

    if (rate < 1.0) {
        std::printf("RESULT %+d semitones white noise images above the transposed Nyquist %.0f Hz: %.1f -> %.1f dB against 1-4 kHz (linear -> cubic)\n",
                    semitones, 0.5 * kRate * rate, before.beyond, after.beyond);
    } else {
        const Played a = play(above, note, frames);
        const std::vector<double> aboveLin = resample(a.stored, rate, frames, linearAt);
        const double inPower = kNoiseRms * kNoiseRms;
        std::printf("RESULT %+d semitones input above the transposed Nyquist %.0f Hz folds back at %.1f -> %.1f dB of its level (linear -> cubic)\n",
                    semitones, 0.5 * kRate / rate, db(power(aboveLin) / inPower), db(power(a.lsb) / inPower));
    }

    const Played t = play(sines, note, frames);
    const double spursBefore = spurs(resample(t.stored, rate, frames, linearAt), rate);
    const double spursAfter = spurs(t.lsb, rate);
    std::printf("RESULT %+d semitones 1, 3 and 5 kHz tones: images and aliases away from the transposed tones %.1f -> %.1f dB against the tones (linear -> cubic)\n",
                semitones, spursBefore, spursAfter);
    expect(spursAfter < spursBefore - 10.0, "images of the tones are at least 10 dB lower than linear's");
}

void unitRateIsTheTake(const std::vector<int>& white) {
    const Played p = play(white, Sampler::ROOT_NOTE, kSkip + kFft);
    long differ = 0;
    for (size_t i = 0; i < p.lsb.size() && i < p.stored.size(); i++) differ += p.lsb[i] != (double)p.stored[i];
    std::printf("INFO the root key differs from the take in %ld of %zu samples\n", differ, p.lsb.size());
    expect(differ == 0, "the root key plays the take bit for bit");
}

}

int main() {
    if (!samplePool().init(1024u * 4096u * sizeof(float))) {
        std::printf("FAIL pool init\n");
        return 1;
    }
    const std::vector<int> white = bandNoise(20.0, 0.5 * kRate, 20261222u);
    const std::vector<int> above = bandNoise(0.5 * kRate / std::pow(2.0, 7.0 / 12.0) + 500.0, 0.5 * kRate - 500.0, 7u);
    const std::vector<int> sines = tones();
    unitRateIsTheTake(white);
    transposition(white, above, sines, 7);
    transposition(white, above, sines, -5);
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}

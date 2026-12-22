#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "src/dsp/lofi_chain.h"
#include "src/dsp/post_stage.h"

namespace {

const int kRate = 48000;
const int kBlock = 64;
const double kToneHz = 1000.0;
const float kToneLevel = 0.5f;
const int kSidebandFft = 1 << 18;
const int kClickFft = 4096;
const size_t kSettle = 24000;
const double kBlockRateHz = (double)kRate / (double)kBlock;
const double kSidebandHalfWidthHz = 120.0;
const double kCarrierHalfWidthHz = 150.0;
const double kClickFloorHz = 3000.0;
const double kTwoPi = 6.283185307179586476925;
const double kShippedImagesCeilingDbc = -80.0;
const double kRequiredImageDropDb = 20.0;
const double kRequiredClickDropDb = 15.0;
const float kClickRateZone = 0.5f;

struct ZoneUI {
    std::map<std::string, float*> zones;
    void addHorizontalSlider(const char* label, float* zone, float, float, float, float) { zones[label] = zone; }
    void set(const char* label, float v)
    {
        std::map<std::string, float*>::iterator it = zones.find(label);
        if (it == zones.end()) {
            std::fprintf(stderr, "no zone %s\n", label);
            std::exit(2);
        }
        *it->second = v;
    }
};

void fft(std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = -kTwoPi / (double)len;
        for (size_t i = 0; i < n; i += len) {
            for (size_t k = 0; k < len / 2; k++) {
                const std::complex<double> w(std::cos(angle * (double)k), std::sin(angle * (double)k));
                const std::complex<double> u = a[i + k];
                const std::complex<double> v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

std::vector<double> powerSpectrum(const std::vector<float>& x, size_t from, int n)
{
    std::vector<std::complex<double>> a((size_t)n);
    for (int i = 0; i < n; i++) {
        const double p = kTwoPi * (double)i / (double)n;
        const double w = 0.35875 - 0.48829 * std::cos(p) + 0.14128 * std::cos(2.0 * p) - 0.01168 * std::cos(3.0 * p);
        a[(size_t)i] = std::complex<double>((double)x[from + (size_t)i] * w, 0.0);
    }
    fft(a);
    std::vector<double> power((size_t)n / 2 + 1);
    for (size_t k = 0; k < power.size(); k++) power[k] = std::norm(a[k]);
    return power;
}

double db(double ratio) { return ratio > 0.0 ? 10.0 * std::log10(ratio) : -999.0; }

struct Sidebands {
    double upperDbc;
    double lowerDbc;
    double imagesDbc;
};

Sidebands sidebandsOf(const std::vector<double>& p, const std::vector<double>& ref, int n)
{
    const double binHz = (double)kRate / (double)n;
    double refPeak = 0.0, refTotal = 0.0, upper = 0.0, lower = 0.0, images = 0.0;
    for (size_t k = 1; k < p.size(); k++) {
        refPeak = std::max(refPeak, ref[k]);
        refTotal += ref[k];
        const double f = (double)k * binHz;
        if (std::fabs(f - (kToneHz + kBlockRateHz)) <= kSidebandHalfWidthHz) upper = std::max(upper, p[k]);
        if (std::fabs(f - (kToneHz - kBlockRateHz)) <= kSidebandHalfWidthHz) lower = std::max(lower, p[k]);
        if (f >= 20.0 && std::fabs(f - kToneHz) > kCarrierHalfWidthHz) images += p[k];
    }
    return Sidebands{db(upper / refPeak), db(lower / refPeak), db(images / refTotal)};
}

double gatePhaseAt(double bpm, size_t sample)
{
    const double beatLen = (double)kRate * 60.0 / bpm;
    return std::fmod((double)sample / beatLen, 4.0) / 4.0;
}

std::vector<float> toneOf(size_t n)
{
    std::vector<float> x(n);
    for (size_t i = 0; i < n; i++) x[i] = kToneLevel * (float)std::sin(kTwoPi * kToneHz * (double)i / (double)kRate);
    return x;
}

enum class Model { Staircase, LinearRamp, Shipped };

const char* nameOf(Model m)
{
    switch (m) {
    case Model::Staircase: return "staircase_faust";
    case Model::LinearRamp: return "linear_ramp";
    default: return "shipped_cpp";
    }
}

std::vector<float> renderModelGate(Model model, int pattern, double bpm, const std::vector<float>& tone)
{
    std::vector<float> out(tone.size(), 0.0f);
    for (size_t at = 0; at + kBlock <= tone.size(); at += kBlock) {
        const double e0 = aloop::GateSweep::shapeAt(pattern, gatePhaseAt(bpm, at));
        const double e1 = aloop::GateSweep::shapeAt(pattern, gatePhaseAt(bpm, at + kBlock));
        for (int i = 0; i < kBlock; i++) {
            const double env = model == Model::Staircase ? e0 : e0 + (e1 - e0) * (double)i / (double)kBlock;
            out[at + (size_t)i] = tone[at + (size_t)i] * (float)env;
        }
    }
    return out;
}

struct PostRig {
    std::unique_ptr<aloop::PostStage> post{new aloop::PostStage()};
    ZoneUI ui;
    std::vector<float> zeros = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> filt = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> loop = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> fx = std::vector<float>((size_t)kBlock, 0.0f);

    PostRig()
    {
        post->init(kRate, kBlock);
        post->buildUserInterface(&ui);
    }
    std::vector<float> run(const std::vector<float>& tone, double bpm)
    {
        std::vector<float> out(tone.size(), 0.0f);
        float* ins[aloop::PostStage::kInputs];
        for (int i = 0; i < aloop::PostStage::kInputs; i++) ins[i] = zeros.data();
        for (size_t at = 0; at + kBlock <= tone.size(); at += kBlock) {
            post->setGatePhases(gatePhaseAt(bpm, at), gatePhaseAt(bpm, at + kBlock));
            ins[0] = const_cast<float*>(&tone[at]);
            ins[1] = ins[0];
            float* outs[4] = {filt.data(), loop.data(), &out[at], fx.data()};
            post->compute(kBlock, ins, outs);
        }
        return out;
    }
};

std::vector<float> renderShippedDubGate(int pattern, double bpm, const std::vector<float>& tone)
{
    PostRig rig;
    rig.ui.set("fx/dubgate/amt", 1.0f);
    rig.ui.set("fx/dubgate/pattern", 0.25f * (float)pattern);
    return rig.run(tone, bpm);
}

std::vector<float> renderShippedLofiGate(double bpm, const std::vector<float>& tone)
{
    std::unique_ptr<aloop::LofiChain> chain(new aloop::LofiChain());
    chain->init(kRate, kBlock);
    *chain->controlCell("fx2/GATEAMT") = 1.0f;
    std::vector<float> out = tone;
    for (size_t at = 0; at + kBlock <= out.size(); at += kBlock) {
        chain->setGatePhases(gatePhaseAt(bpm, at), gatePhaseAt(bpm, at + kBlock));
        chain->process(&out[at], kBlock);
    }
    return out;
}

struct Verdict {
    bool pass = true;
    void require(bool ok, const std::string& what)
    {
        if (ok) return;
        pass = false;
        std::printf("#FAIL\t%s\n", what.c_str());
    }
};

void sidebandSuite(Verdict& verdict)
{
    const std::vector<float> tone = toneOf(kSettle + (size_t)kSidebandFft + (size_t)kBlock);
    const std::vector<double> ref = powerSpectrum(tone, kSettle, kSidebandFft);
    std::printf("stage\tbpm\tpattern\tmodel\tupper_sideband_1750hz_dbc\tlower_sideband_250hz_dbc\tall_images_dbc\n");
    const double tempos[2] = {120.0, 140.0};
    for (double bpm : tempos) {
        for (int stage = 0; stage < 2; stage++) {
            const bool lofi = stage == 1;
            const int patterns = lofi ? 1 : 4;
            for (int pattern = 0; pattern < patterns; pattern++) {
                double staircaseImages = 0.0;
                for (Model m : {Model::Staircase, Model::LinearRamp, Model::Shipped}) {
                    std::vector<float> out;
                    if (m != Model::Shipped) out = renderModelGate(m, pattern, bpm, tone);
                    else out = lofi ? renderShippedLofiGate(bpm, tone) : renderShippedDubGate(pattern, bpm, tone);
                    const Sidebands s = sidebandsOf(powerSpectrum(out, kSettle, kSidebandFft), ref, kSidebandFft);
                    const char* stageName = lofi ? "lofi_gate" : "dub_gate";
                    std::printf("%s\t%.0f\t%d\t%s\t%.1f\t%.1f\t%.1f\n", stageName, bpm, pattern, nameOf(m), s.upperDbc, s.lowerDbc, s.imagesDbc);
                    if (m == Model::Staircase) staircaseImages = s.imagesDbc;
                    if (m == Model::Shipped) {
                        char where[96];
                        std::snprintf(where, sizeof where, "%s %.0f bpm pattern %d", stageName, bpm, pattern);
                        verdict.require(s.imagesDbc <= kShippedImagesCeilingDbc, std::string(where) + " images above ceiling");
                        verdict.require(s.imagesDbc <= staircaseImages - kRequiredImageDropDb, std::string(where) + " images not below the staircase");
                    }
                }
            }
        }
    }
}

std::vector<float> renderHardSquareLfo(const std::vector<float>& tone, std::vector<size_t>& edges)
{
    std::vector<float> out(tone.size());
    const float increment = 0.02f / (float)kRate * std::pow(10.0f, 3.0f * kClickRateZone);
    float turn = 0.0f;
    float previous = -1.0f;
    for (size_t i = 0; i < tone.size(); i++) {
        turn = aloop::fractionalPart(turn + increment);
        const float sine = aloop::sineOfTurns(aloop::fractionalPart(turn));
        const float square = (float)((sine > 0.0f) - (sine < 0.0f));
        const float unipolar = (square + 1.0f) * 0.5f;
        out[i] = tone[i] + (tone[i] * unipolar - tone[i]);
        if (i > 0 && unipolar != previous) edges.push_back(i);
        previous = unipolar;
    }
    return out;
}

std::vector<float> renderShippedSquareLfo(const std::vector<float>& tone)
{
    PostRig rig;
    rig.ui.set("fx/dublfo/depth", 1.0f);
    rig.ui.set("fx/dublfo/shape", 1.0f);
    rig.ui.set("fx/dublfo/target", 0.0f);
    rig.ui.set("fx/dublfo/rate", kClickRateZone);
    return rig.run(tone, 120.0);
}

struct Click {
    double splatterDbc;
    double peakDbc;
};

Click clickAt(const std::vector<float>& out, const std::vector<float>& tone, size_t edge)
{
    const size_t from = edge - (size_t)kClickFft / 2;
    const std::vector<double> p = powerSpectrum(out, from, kClickFft);
    const std::vector<double> ref = powerSpectrum(tone, from, kClickFft);
    const double binHz = (double)kRate / (double)kClickFft;
    double refTotal = 0.0, refPeak = 0.0, above = 0.0, peak = 0.0;
    for (size_t k = 1; k < p.size(); k++) {
        refTotal += ref[k];
        refPeak = std::max(refPeak, ref[k]);
        if ((double)k * binHz >= kClickFloorHz) {
            above += p[k];
            peak = std::max(peak, p[k]);
        }
    }
    return Click{db(above / refTotal), db(peak / refPeak)};
}

void clickSuite(Verdict& verdict)
{
    const std::vector<float> tone = toneOf(4 * (size_t)kRate);
    std::vector<size_t> edges;
    const std::vector<float> hard = renderHardSquareLfo(tone, edges);
    const std::vector<float> shipped = renderShippedSquareLfo(tone);
    std::printf("stage\tedge\tsample\tmodel\tsplatter_above_3khz_dbc\tpeak_bin_above_3khz_dbc\n");
    int measured = 0;
    double loudestHard = -999.0;
    double loudestSlewed = -999.0;
    for (size_t e : edges) {
        if (e < (size_t)kClickFft || e + (size_t)kClickFft > tone.size() || measured == 4) continue;
        const Click before = clickAt(hard, tone, e);
        const Click after = clickAt(shipped, tone, e);
        const char* direction = hard[e] == 0.0f && tone[e] != 0.0f ? "falling" : "rising";
        std::printf("square_lfo\t%s\t%zu\thard_faust\t%.1f\t%.1f\n", direction, e, before.splatterDbc, before.peakDbc);
        std::printf("square_lfo\t%s\t%zu\tslewed_1ms_cpp\t%.1f\t%.1f\n", direction, e, after.splatterDbc, after.peakDbc);
        loudestHard = std::max(loudestHard, before.splatterDbc);
        loudestSlewed = std::max(loudestSlewed, after.splatterDbc);
        measured++;
    }
    std::printf("square_lfo\tloudest_edge\t-\thard_faust\t%.1f\t-\nsquare_lfo\tloudest_edge\t-\tslewed_1ms_cpp\t%.1f\t-\n", loudestHard, loudestSlewed);
    verdict.require(measured >= 2, "square lfo edges not found");
    verdict.require(loudestSlewed <= loudestHard - kRequiredClickDropDb, "square lfo edges still click");
}

}

int main()
{
    Verdict verdict;
    sidebandSuite(verdict);
    clickSuite(verdict);
    std::printf("#dub_gate\t%s\n", verdict.pass ? "PASS" : "FAIL");
    return verdict.pass ? 0 : 1;
}

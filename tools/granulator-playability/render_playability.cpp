#include "sampler.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr int kSR = 48000;
constexpr int kBlock = 64;
constexpr double kPi = 3.14159265358979323846;
constexpr double kSourceHz = 220.0;
constexpr double kSilenceDb = -60.0;

using aloop::Sampler;

[[noreturn]] void fail(const std::string& why) {
    std::fprintf(stderr, "granulator-playability: FAIL: %s\n", why.c_str());
    std::exit(1);
}

int sineSample(long n) {
    return static_cast<int>(0.3 * 32767.0 * std::sin(2.0 * kPi * kSourceHz * static_cast<double>(n) / kSR));
}

void settle(Sampler& s) {
    std::vector<float> scratch(kBlock, 0.0f);
    s.renderInto(scratch.data(), kBlock);
}

void loadInto(Sampler& s, int target, int frames) {
    std::vector<int> in(kBlock);
    s.pushEvent(Sampler::EV_REC_START, target, 0);
    settle(s);
    for (int pos = 0; pos < frames; pos += kBlock) {
        for (int i = 0; i < kBlock; i++) in[i] = sineSample(pos + i);
        s.captureBlock(in.data(), kBlock);
    }
    s.pushEvent(Sampler::EV_REC_STOP, -1, 0);
    settle(s);
}

void feedLive(Sampler& s, int frames) {
    std::vector<int> in(kBlock);
    for (int pos = 0; pos < frames; pos += kBlock) {
        for (int i = 0; i < kBlock; i++) in[i] = sineSample(pos + i);
        s.feedLiveGrainSource(in.data(), kBlock);
    }
}

void patch(Sampler& s) {
    s.setGranulatorEnabled(true);
    s.setGrainPatch(80.0f, 25.0f, 0.0f, 5.0f, 1.0f, 0.0f, 0.5f, 0.0f, 1.0f);
    s.setGrainFreeze(0.0f);
    s.setGrainTransposeCents(0.0f);
    s.setGrainPitchQuantize(0);
}

struct Event { double at; Sampler::EvType type; int note; int vel; };

std::vector<double> render(Sampler& s, double seconds, const std::vector<Event>& events) {
    const int frames = static_cast<int>(seconds * kSR);
    std::vector<double> y(frames, 0.0);
    std::vector<float> buf(kBlock, 0.0f);
    size_t next = 0;
    for (int pos = 0; pos + kBlock <= frames; pos += kBlock) {
        while (next < events.size() && events[next].at * kSR <= pos) {
            s.pushEvent(events[next].type, events[next].note, events[next].vel);
            next++;
        }
        std::fill(buf.begin(), buf.end(), 0.0f);
        s.renderInto(buf.data(), kBlock);
        for (int i = 0; i < kBlock; i++) y[pos + i] = buf[i];
    }
    return y;
}

double rms(const std::vector<double>& y, double from, double to) {
    const size_t a = static_cast<size_t>(from * kSR);
    const size_t b = std::min(y.size(), static_cast<size_t>(to * kSR));
    if (b <= a) fail("empty window");
    double acc = 0.0;
    for (size_t i = a; i < b; i++) acc += y[i] * y[i];
    const double r = std::sqrt(acc / static_cast<double>(b - a));
    if (std::isnan(r)) fail("NaN in rms");
    return r;
}

double db(double r, double ref) {
    if (ref <= 0.0) return -200.0;
    return r <= 0.0 ? -200.0 : 20.0 * std::log10(r / ref);
}

double tailMs(const std::vector<double>& y, double releaseAt, double ref) {
    const int win = kSR / 100;
    const size_t start = static_cast<size_t>(releaseAt * kSR);
    for (size_t a = start; a + win <= y.size(); a += win) {
        double acc = 0.0;
        for (size_t i = a; i < a + win; i++) acc += y[i] * y[i];
        if (db(std::sqrt(acc / win), ref) < kSilenceDb) return 1000.0 * static_cast<double>(a - start) / kSR;
    }
    return 1000.0 * static_cast<double>(y.size() - start) / kSR;
}

double maxStep(const std::vector<double>& y, double from, double to) {
    const size_t a = static_cast<size_t>(from * kSR) + 1;
    const size_t b = std::min(y.size(), static_cast<size_t>(to * kSR));
    double m = 0.0;
    for (size_t i = a; i < b; i++) m = std::max(m, std::fabs(y[i] - y[i - 1]));
    return m;
}

}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: render_playability <out.tsv>\n");
        return 2;
    }
    std::ofstream out(argv[1]);
    if (!out) fail(std::string("cannot write ") + argv[1]);
    out << "case\tmetric\tvalue\tcriterion\tverdict\n";
    bool allPass = true;
    auto row = [&](const char* c, const char* m, double v, const char* crit, bool pass) {
        out << c << "\t" << m << "\t" << v << "\t" << crit << "\t" << (pass ? "PASS" : "FAIL") << "\n";
        std::printf("%-16s %-24s %12.3f  %-28s %s\n", c, m, v, crit, pass ? "PASS" : "FAIL");
        if (!pass) allPass = false;
    };

    {
        Sampler s;
        patch(s);
        feedLive(s, 3 * kSR);
        auto y = render(s, 1.5, {{0.0, Sampler::EV_NOTE_ON, 60, 110}, {1.0, Sampler::EV_NOTE_OFF, 60, 0}});
        const double held = rms(y, 0.2, 1.0);
        row("live_ring", "held_rms", held, "> 0.005", held > 0.005);
    }

    {
        const int ring = 1 << 17;
        const auto heldAcrossRingEnd = [](int fed) {
            Sampler s;
            patch(s);
            feedLive(s, fed);
            s.setGrainFreeze(1.0f);
            return rms(render(s, 1.5, {{0.0, Sampler::EV_NOTE_ON, 60, 110}}), 0.2, 1.4);
        };
        const double clear = heldAcrossRingEnd(ring + ring / 2);
        double quietest = 0.0;
        for (int past = 256; past < 3840; past += 256) quietest = std::min(quietest, db(heldAcrossRingEnd(ring + past), clear));
        row("live_ring", "across_ring_end_db", quietest, ">= -1", quietest >= -1.0);
    }

    {
        Sampler s;
        loadInto(s, -1, 2 * kSR);
        patch(s);
        auto y = render(s, 4.0, {{0.0, Sampler::EV_NOTE_ON, 60, 110}, {1.0, Sampler::EV_NOTE_OFF, 60, 0}});
        const double held = rms(y, 0.4, 1.0);
        const double tail = tailMs(y, 1.0, held);
        const double after100 = db(rms(y, 1.08, 1.12), held);
        row("chrom_release", "held_rms", held, "> 0.005", held > 0.005);
        row("chrom_release", "tail_ms_to_-60dB", tail, ">= 250 and <= 1500", tail >= 250.0 && tail <= 1500.0);
        row("chrom_release", "db_at_100ms", after100, ">= -12", after100 >= -12.0);
        row("chrom_release", "silent_after_db", db(rms(y, 3.0, 4.0), held), "< -60", db(rms(y, 3.0, 4.0), held) < -60.0);
        row("chrom_release", "onset_max_step", maxStep(y, 0.0, 0.01), "< 0.02", maxStep(y, 0.0, 0.01) < 0.02);
    }

    {
        Sampler s;
        loadInto(s, 0, kSR / 2);
        patch(s);
        auto y = render(s, 5.0, {{0.0, Sampler::EV_NOTE_ON, Sampler::BASE_NOTE, 110}, {1.0, Sampler::EV_NOTE_OFF, Sampler::BASE_NOTE, 0}});
        const double held = rms(y, 0.2, 1.0);
        const double late = db(rms(y, 4.0, 5.0), held);
        row("drum_grain", "held_rms", held, "> 0.005", held > 0.005);
        row("drum_grain", "after_release_db", late, "< -60", late < -60.0);
        row("drum_grain", "active_voices_end", s.activeVoices(), "== 0", s.activeVoices() == 0);
    }

    {
        Sampler s;
        loadInto(s, -1, 2 * kSR);
        patch(s);
        auto y = render(s, 5.0, {{0.0, Sampler::EV_SUSTAIN, 1, 0},
                                 {0.05, Sampler::EV_NOTE_ON, 60, 110},
                                 {0.5, Sampler::EV_NOTE_OFF, 60, 0},
                                 {2.5, Sampler::EV_SUSTAIN, 0, 0}});
        const double held = rms(y, 0.2, 0.5);
        const double pedal = db(rms(y, 1.5, 2.4), held);
        const double released = db(rms(y, 4.2, 5.0), held);
        row("pedal_hold", "held_after_keyup_db", pedal, ">= -3", pedal >= -3.0);
        row("pedal_hold", "after_pedal_up_db", released, "< -60", released < -60.0);
    }

    std::printf("granulator-playability: %s\n", allPass ? "PASS" : "FAIL");
    return allPass ? 0 : 1;
}

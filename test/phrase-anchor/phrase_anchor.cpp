#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int kSampleRate = 48000;
constexpr int kBlock = 64;
constexpr double kPi = 3.14159265358979323846;

struct FirstLooper {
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

struct Take {
    long n = 0;
    std::vector<float> input;
    std::vector<double> masterPhase;
    std::vector<float> masterLen;
    float effSpeed = 1.0f;
    float recordedBeats = 4.0f;
    long press = 0;
    long finish = 0;
    float finishTarget = 0.0f;

    explicit Take(long samples) : n(samples), input(samples, 0.0f), masterPhase(samples, 0.0), masterLen(samples, 0.0f) {}

    float rec(long i) const { return i >= press && i < finish ? 1.0f : 0.0f; }
    float finishReq(long i) const { return i >= finish && i < finish + 32 ? 1.0f : 0.0f; }
    float target(long i) const { return i >= finish ? finishTarget : 0.0f; }
    float play(long i) const { return i >= finish ? 1.0f : 0.0f; }
    bool controlsChangeAt(long i) const {
        return rec(i) != rec(i - 1) || finishReq(i) != finishReq(i - 1) || target(i) != target(i - 1)
            || play(i) != play(i - 1) || masterLen[(size_t)i] != masterLen[(size_t)(i - 1)];
    }
};

std::vector<float> render(const Take& take) {
    auto pool = std::make_unique<aloop::SamplePool>();
    pool->init(64u << 20);
    auto engine = std::make_unique<aloop::LoopEngine>(pool.get());
    FirstLooper ui;
    engine->buildUserInterface(&ui);
    auto set = [&](const char* name, float v) { *ui.zones.at(name) = v; };
    set("vol", 1.0f);
    set("sidechainsrc", 0.0f);
    set("latencybias", 0.0f);
    aloop::LoopEngine::Inputs inputs{};
    inputs.effSpeed = take.effSpeed;
    inputs.manualSpeed = 1.0f;
    inputs.recordedBeats = take.recordedBeats;
    std::vector<float> out((size_t)take.n, 0.0f);
    long at = 0;
    while (at < take.n) {
        set("rec", take.rec(at));
        set("finishreq", take.finishReq(at));
        set("finishtarget", take.target(at));
        set("play", take.play(at));
        inputs.masterLen = take.masterLen[(size_t)at];
        long end = at + 1;
        while (end < take.n && end < at + kBlock && !take.controlsChangeAt(end)) end++;
        inputs.prevFiltIn = &take.input[(size_t)at];
        inputs.masterPhase = &take.masterPhase[(size_t)at];
        engine->compute((int)(end - at), inputs, &out[(size_t)at], nullptr);
        at = end;
    }
    return out;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    const size_t m = v.size() / 2;
    return v.size() % 2 ? v[m] : 0.5 * (v[m - 1] + v[m]);
}

namespace drift {

constexpr double kMasterBpm = 120.0;
constexpr double kMasterBeats = 4.0;
constexpr double kTakeBeats = 4.0;
constexpr long kMarkerPeriod = 4000;
constexpr double kToleranceRatio = 0.004;

std::vector<long> peakSpacings(const float* seg, long n, long minSeparation) {
    std::vector<long> above;
    for (long i = 0; i < n; i++) if (std::fabs(seg[i]) > 0.3f) above.push_back(i);
    std::vector<long> spacings;
    if (above.size() < 4) return spacings;
    std::vector<long> peaks;
    long last = -minSeparation;
    for (long i : above) {
        if (i - last < minSeparation) {
            if (std::fabs(seg[i]) > std::fabs(seg[last])) { peaks.back() = i; last = i; }
            continue;
        }
        peaks.push_back(i);
        last = i;
    }
    for (size_t k = 1; k < peaks.size(); k++) spacings.push_back(peaks[k] - peaks[k - 1]);
    return spacings;
}

struct Played { std::vector<float> out; long recordEnd = 0; long playbackLen = 0; long finishTarget = 0; long takeReal = 0; };

Played play(double effSpeed) {
    const long masterLen = std::lround(kMasterBeats * (60.0 / kMasterBpm) * kSampleRate);
    const double oneBeat = masterLen / kMasterBeats;
    const double meshBpm = kMasterBpm * effSpeed;
    Played p;
    p.takeReal = std::lround(kTakeBeats * (60.0 / meshBpm) * kSampleRate);
    p.finishTarget = std::lround(kTakeBeats * oneBeat / effSpeed);
    p.recordEnd = p.finishTarget;
    const long n = p.recordEnd + (long)(2.5 * masterLen / effSpeed) + 8000;
    Take take(n);
    for (long i = 0; i < n; i++) {
        take.masterPhase[(size_t)i] = std::fmod((double)i * effSpeed, (double)masterLen);
        take.masterLen[(size_t)i] = (float)masterLen;
        if (i % kMarkerPeriod == 0) take.input[(size_t)i] = 1.0f;
    }
    take.effSpeed = (float)effSpeed;
    take.recordedBeats = (float)kMasterBeats;
    take.press = 0;
    take.finish = p.takeReal;
    take.finishTarget = (float)p.finishTarget;
    p.out = render(take);
    p.playbackLen = (long)(2.0 * masterLen / effSpeed);
    return p;
}

bool check(double meshBpm) {
    const double effSpeed = meshBpm / kMasterBpm;
    const Played p = play(effSpeed);
    const long len = std::min(p.playbackLen, (long)p.out.size() - p.recordEnd);
    const std::vector<long> spacings = peakSpacings(&p.out[(size_t)p.recordEnd], len, kMarkerPeriod / 2);
    std::vector<double> asDouble(spacings.begin(), spacings.end());
    const double med = spacings.empty() ? 0.0 : median(asDouble);
    const double widest = spacings.empty() ? 0.0 : (double)*std::max_element(spacings.begin(), spacings.end());
    const long peaks = spacings.empty() ? 0 : (long)spacings.size() + 1;
    const double ratio = med ? med / kMarkerPeriod : 0.0;
    const bool tight = widest > 0.0 && widest <= 2.0 * kMarkerPeriod;
    const bool ok = peaks >= 8 && std::fabs(ratio - 1.0) <= kToleranceRatio && tight;
    printf("  mesh %.2f BPM (effSpeed %.4f) finish_target=%ld take_real=%ld peaks=%ld spacing=%.1f ratio=%.4f widest=%.0f -> %s\n",
           meshBpm, effSpeed, p.finishTarget, p.takeReal, peaks, med, ratio, widest, ok ? "PASS" : "FAIL");
    return ok;
}

int run() {
    printf("A take recorded while the mesh runs at another tempo must come back at the speed it was performed.\n");
    printf("  master %.1f BPM, take %.1f beats, markers every %ld samples\n", kMasterBpm, kTakeBeats, kMarkerPeriod);
    const bool results[] = { check(kMasterBpm), check(124.0), check(90.0) };
    int passed = 0;
    for (bool r : results) passed += r;
    printf("\n%d/3 passed\n", passed);
    return passed == 3 ? 0 : 1;
}

}

namespace content {

void addToneBurst(std::vector<float>& x, long start, long length, double freq, double amp = 0.9) {
    const long n = (long)x.size();
    if (start >= n) return;
    const long end = std::min(n, start + length);
    const long segN = end - start;
    const long ramp = std::min(200L, segN / 4);
    for (long k = 0; k < segN; k++) {
        double env = 1.0;
        if (ramp > 0 && k < ramp) env = ramp > 1 ? (double)k / (ramp - 1) : 0.0;
        if (ramp > 0 && k >= segN - ramp) {
            const long j = k - (segN - ramp);
            env = ramp > 1 ? 1.0 - (double)j / (ramp - 1) : 0.0;
        }
        x[(size_t)(start + k)] += (float)(std::sin(2.0 * kPi * freq * k / kSampleRate) * env * amp);
    }
}

double toneEnergy(const float* seg, long len, double freq) {
    if (len < 256) return 0.0;
    const long bins = len / 2 + 1;
    long idx = 0;
    double best = 1e300;
    for (long k = 0; k < bins; k++) {
        const double d = std::fabs((double)k * kSampleRate / len - freq);
        if (d < best) { best = d; idx = k; }
    }
    double energy = 0.0;
    for (long k = std::max(0L, idx - 3); k < std::min(bins, idx + 4); k++) {
        double re = 0.0, im = 0.0;
        for (long t = 0; t < len; t++) {
            const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * t / (len - 1));
            const double a = -2.0 * kPi * (double)k * t / len;
            re += seg[t] * w * std::cos(a);
            im += seg[t] * w * std::sin(a);
        }
        energy += re * re + im * im;
    }
    return energy;
}

std::vector<float> play(long masterLen, long takeLen, const std::vector<double>& freqs) {
    const long n = takeLen + takeLen * 3 + 6000 + masterLen * 2 + 8000;
    const long arm = 4000;
    Take take(n);
    for (long i = 0; i < n; i++) {
        take.masterPhase[(size_t)i] = (double)(i % masterLen);
        take.masterLen[(size_t)i] = (float)masterLen;
    }
    const long markers = (long)freqs.size();
    for (long i = 0; i < markers; i++)
        addToneBurst(take.input, arm + (long)((i + 0.5) * takeLen / markers), 400, freqs[(size_t)i]);
    take.press = arm;
    take.finish = arm + takeLen;
    take.finishTarget = (float)takeLen;
    const std::vector<float> out = render(take);
    const long from = take.finish, to = std::min((long)out.size(), take.finish + takeLen * 3);
    return std::vector<float>(out.begin() + from, out.begin() + to);
}

bool check(const char* name, long masterLen, long takeLen, const std::vector<double>& freqs) {
    const std::vector<float> playback = play(masterLen, takeLen, freqs);
    const long win = 2048, step = 512;
    std::vector<double> maxEnergy(freqs.size(), 0.0);
    for (long start = 0; start < (long)playback.size() - win; start += step)
        for (size_t f = 0; f < freqs.size(); f++)
            maxEnergy[f] = std::max(maxEnergy[f], toneEnergy(&playback[(size_t)start], win, freqs[f]));
    const double overall = *std::max_element(maxEnergy.begin(), maxEnergy.end());
    bool ok = true;
    std::string detail;
    for (size_t f = 0; f < freqs.size(); f++) {
        const bool present = overall > 0.0 && maxEnergy[f] > 0.02 * overall;
        ok = ok && present;
        char part[96];
        snprintf(part, sizeof part, "%s%.1fHz=%s(%.2f)", f ? ", " : "", freqs[f], present ? "present" : "MISSING", maxEnergy[f]);
        detail += part;
    }
    printf("[%s] %s: %s\n", name, ok ? "PASS" : "FAIL", detail.c_str());
    return ok;
}

int run() {
    printf("Every marker recorded across a full take must survive into playback, regardless of wlenNext grid-snap.\n");
    const long beat = 12000, masterLen = beat * 4;
    const bool results[] = {
        check("exact-4beat-take-4-markers", masterLen, masterLen, {220.0, 660.0, 1100.0, 1760.0}),
        check("shrink-snap-6beat-take-to-4-3-markers", masterLen, (long)(beat * 5.9), {220.0, 880.0, 1760.0}),
        check("extend-snap-3beat-take-to-4-3-markers", masterLen, (long)(beat * 3.1), {220.0, 880.0, 1760.0}),
        check("multi-masterlen-8beat-take-4-markers", masterLen, masterLen * 2, {220.0, 660.0, 1100.0, 1760.0}),
    };
    int passed = 0;
    for (bool r : results) passed += r;
    printf("\n%d/4 passed\n", passed);
    return passed == 4 ? 0 : 1;
}

}

void addMarkerTone(std::vector<float>& x, long at, long length, double freq = 880.0, double amp = 0.9) {
    const long n = (long)x.size();
    if (at >= n) return;
    const long end = std::min(n, at + length);
    const double seconds = (double)length / kSampleRate;
    for (long k = 0; k < end - at; k++) {
        const double t = (double)k / kSampleRate;
        x[(size_t)(at + k)] = (float)(std::sin(2.0 * kPi * freq * t + kPi / 2.0) * std::exp(-t * (6.0 / seconds)) * amp);
    }
}

std::vector<long> onsets(const float* x, long n, double threshFrac = 0.3, long minGap = 200) {
    float peak = 0.0f;
    for (long i = 0; i < n; i++) peak = std::max(peak, std::fabs(x[i]));
    std::vector<long> found;
    if (peak < 1e-4f) return found;
    const float thresh = (float)(threshFrac * peak);
    auto above = [&](long i) { return std::fabs(x[i]) > thresh; };
    for (long i = 0; i < n; i++) {
        const bool edge = i == 0 ? above(0) : above(i) && !above(i - 1);
        if (edge && (found.empty() || i - found.back() >= minGap)) found.push_back(i);
    }
    return found;
}

namespace anchor {

struct Landing { std::vector<long> positions; long period = 0; };

Landing play(long masterLen, long armOffset, long takeLen) {
    const long markerLen = 400;
    const double oneBeat = masterLen > 0 ? masterLen / 4.0 : 0.0;
    const long margin = masterLen > 0 ? (long)(oneBeat * 0.25) + 4000 : 0;
    const long n = takeLen + takeLen * 3 + 6000 + margin + 4000;
    long basePress = masterLen > 0 ? (long)(oneBeat * 0.875) + 1 : 4000;
    if (masterLen > 0) basePress = (basePress + kBlock - 1) / kBlock * kBlock;
    const long press = basePress + armOffset;
    const long finish = press + takeLen;
    Take take(n);
    for (long i = 0; i < n; i++) {
        if (masterLen > 0) {
            take.masterPhase[(size_t)i] = (double)(i % masterLen);
            take.masterLen[(size_t)i] = (float)masterLen;
        } else if (i >= finish) {
            const long established = std::max(1L, takeLen);
            take.masterPhase[(size_t)i] = (double)((i - finish) % established);
            take.masterLen[(size_t)i] = (float)established;
        }
    }
    addMarkerTone(take.input, press + takeLen / 2, markerLen);
    take.press = press;
    take.finish = finish;
    take.finishTarget = (float)takeLen;
    const std::vector<float> out = render(take);
    const long searchStart = std::max(0L, finish - masterLen - 4000);
    const std::vector<long> found = onsets(&out[(size_t)searchStart], (long)out.size() - searchStart);
    Landing landing;
    if (found.size() < 2) return landing;
    landing.period = found[1] - found[0];
    if (landing.period <= 0) { landing.period = 0; return landing; }
    for (long o : found) landing.positions.push_back((o + searchStart) % landing.period);
    return landing;
}

std::string list(const std::vector<long>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); i++) s += (i ? ", " : "") + std::to_string(v[i]);
    return s + "]";
}

long floorMod(long a, long m) { return ((a % m) + m) % m; }

bool check(const char* name, long masterLen, long takeLen, const std::vector<long>& offsets, long tol = 8) {
    std::vector<long> positions, periods;
    for (long off : offsets) {
        const Landing l = play(masterLen, off, takeLen);
        if (l.positions.size() < 2) {
            printf("[%s] FAIL: arm_offset=%ld produced no repeating marker in playback\n", name, off);
            return false;
        }
        positions.push_back(l.positions[0]);
        periods.push_back(l.period);
    }
    const long period = periods[0];
    for (size_t i = 0; i < offsets.size(); i++) {
        if (std::labs(periods[i] - period) > tol) {
            printf("[%s] FAIL: arm_offset=%ld looped every %ld samples, expected %ld (tol=%ld)\n", name, offsets[i], periods[i], period, tol);
            return false;
        }
    }
    for (size_t i = 0; i < offsets.size(); i++) {
        const long want = floorMod(offsets[i] - offsets[0], period);
        const long got = floorMod(positions[i] - positions[0], period);
        long err = std::labs(got - want);
        err = std::min(err, period - err);
        if (err > tol) {
            printf("[%s] FAIL: arm_offset=%ld landed the marker %ld samples past arm_offset=%ld, expected %ld (period=%ld, tol=%ld)\n",
                   name, offsets[i], got, offsets[0], want, period, tol);
            return false;
        }
    }
    printf("[%s] PASS: press offsets %s tracked the raw press at %s (period=%ld, tol=%ld)\n",
           name, list(offsets).c_str(), list(positions).c_str(), period, tol);
    return true;
}

int run() {
    const std::vector<long> loose = {0, kBlock, 2 * kBlock, 3 * kBlock, 5 * kBlock, 6 * kBlock, 7 * kBlock, 8 * kBlock};
    const bool results[] = {
        check("loop1-establish-raw-duration", 0, 9600, {0, kBlock, 2 * kBlock}),
        check("half-phrase-loose-arm-timing", 19200, 9600, loose),
        check("full-phrase-loose-arm-timing", 19200, 19200, loose),
        check("two-phrase-loose-arm-timing", 19200, 38400, loose),
        check("sixteenth-grid-loose-arm-timing", 19200, 2400, loose),
        check("quarter-phrase-loose-arm-timing", 19200, 4800, loose),
    };
    int passed = 0;
    for (bool r : results) passed += r;
    printf("\n%d/6 passed\n", passed);
    return passed == 6 ? 0 : 1;
}

}

namespace jitter {

std::vector<long> play(long masterLen, long takeLen, long markerOffset) {
    const long n = takeLen + takeLen * 3 + 6000 + std::max(1L, masterLen) + 500 + 4000;
    const long press = 4000;
    Take take(n);
    for (long i = 0; i < n; i++) {
        take.masterPhase[(size_t)i] = (double)(i % std::max(1L, masterLen));
        take.masterLen[(size_t)i] = (float)masterLen;
    }
    addMarkerTone(take.input, press + markerOffset, 400);
    take.press = press;
    take.finish = press + takeLen;
    take.finishTarget = (float)takeLen;
    const std::vector<float> out = render(take);
    return onsets(&out[(size_t)take.finish], (long)out.size() - take.finish);
}

bool check(const char* name, long trueMasterLen, const std::vector<long>& jitters, long takeLen, long markerOffset) {
    const long tol = std::max(8L, (long)(takeLen * 0.01));
    std::vector<long> positions;
    for (long j : jitters) {
        const long masterLen = trueMasterLen + j;
        const std::vector<long> found = play(masterLen, takeLen, markerOffset);
        if (found.empty()) {
            printf("[%s] FAIL: jitter=%ld produced no marker in playback\n", name, j);
            return false;
        }
        positions.push_back(found[0] % masterLen);
    }
    const long spread = *std::max_element(positions.begin(), positions.end()) - *std::min_element(positions.begin(), positions.end());
    const bool ok = spread <= tol;
    printf("[%s] %s: playback-relative marker positions across masterLen jitter %s = %s (spread=%ld, tol=%ld)\n",
           name, ok ? "PASS" : "FAIL", anchor::list(jitters).c_str(), anchor::list(positions).c_str(), spread, tol);
    return ok;
}

int run() {
    const std::vector<long> jitters = {-40, -10, 0, 15, 45};
    const bool results[] = {
        check("loop1-jitter-exact-phrase-repeat", 19200, jitters, 19200, 1400),
        check("loop1-jitter-half-phrase-repeat", 19200, jitters, 9600, 1400),
        check("loop1-jitter-two-phrase-repeat", 19200, jitters, 38400, 1400),
    };
    int passed = 0;
    for (bool r : results) passed += r;
    printf("\n%d/3 passed\n", passed);
    return passed == 3 ? 0 : 1;
}

}

int dumpDriftedTakes(const char* path) {
    FILE* f = std::fopen(path, "wb");
    if (!f) { std::perror(path); return 2; }
    for (double meshBpm : {124.0, 90.0}) {
        const drift::Played p = drift::play(meshBpm / drift::kMasterBpm);
        std::fwrite(p.out.data(), sizeof(float), p.out.size(), f);
    }
    return std::fclose(f) == 0 ? 0 : 2;
}

int usage() {
    fprintf(stderr, "usage: phrase_anchor take-speed|content|phase-anchor|jitter|dump <file>\n");
    return 2;
}

}

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string what = argv[1];
    if (what == "take-speed") return drift::run();
    if (what == "content") return content::run();
    if (what == "phase-anchor") return anchor::run();
    if (what == "jitter") return jitter::run();
    if (what == "dump" && argc == 3) return dumpDriftedTakes(argv[2]);
    return usage();
}

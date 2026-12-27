#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#define FAUSTFLOAT float

struct Meta { void declare(const char*, const char*) {} };
struct UI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    std::string full(const char* l) const {
        std::string p;
        for (auto& g : path) if (!g.empty()) { p += g; p += "/"; }
        return p + l;
    }
    void openTabBox(const char* l) { path.push_back(l ? l : ""); }
    void openHorizontalBox(const char* l) { path.push_back(l ? l : ""); }
    void openVerticalBox(const char* l) { path.push_back(l ? l : ""); }
    void closeBox() { if (!path.empty()) path.pop_back(); }
    void addButton(const char* l, float* z) { zones[full(l)] = z; }
    void addCheckButton(const char* l, float* z) { zones[full(l)] = z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addNumEntry(const char* l, float* z, float, float, float, float) { zones[full(l)] = z; }
    void addHorizontalBargraph(const char* l, float* z, float, float) { zones[full(l)] = z; }
    void addVerticalBargraph(const char* l, float* z, float, float) { zones[full(l)] = z; }
    void addSoundfile(const char*, const char*, void**) {}
    void declare(float*, const char*, const char*) {}
    float* find(const std::string& suffix) {
        for (auto& kv : zones) {
            const std::string& k = kv.first;
            if (k.size() >= suffix.size() && k.compare(k.size() - suffix.size(), suffix.size(), suffix) == 0) return kv.second;
        }
        return nullptr;
    }
};
struct dsp { virtual ~dsp() {} };

#include "gen_loop.cpp"

#include "../../src/dsp/loop_engine.h"

static const int kN = 64;
static const int kParityLoopers = 2;

struct Event { long at; int looper; const char* field; float value; };

struct Follower {
    const char* phaseKind;
    std::unique_ptr<aloop::LoopEngine> engine = std::make_unique<aloop::LoopEngine>(&aloop::samplePool());
    UI ui;
    std::vector<double> phase = std::vector<double>(kN);
    std::vector<float> sum = std::vector<float>(kN);
    std::vector<std::vector<float>> solo = std::vector<std::vector<float>>(aloop::LoopEngine::kLoopers, std::vector<float>(kN));
    std::vector<float*> solos;
    double diffSq = 0.0, maxDiff = 0.0, worstRead = 0.0;
    long metaMismatch = 0;

    explicit Follower(const char* kind) : phaseKind(kind) {
        engine->buildUserInterface(&ui);
        for (auto& v : solo) solos.push_back(v.data());
    }
};

int main() {
    aloop::samplePoolConfigure(64u * 1024u * 1024u);
    auto faust = std::make_unique<LoopRef>();
    faust->init(48000);
    UI fui;
    faust->buildUserInterface(&fui);
    Follower viaDouble("double"), viaFloat("float");
    Follower* followers[2] = { &viaDouble, &viaFloat };
    auto& engine = viaDouble.engine;
    UI& eui = viaDouble.ui;
    std::vector<float>& eSum = viaDouble.sum;
    std::vector<std::vector<float>>& eSolo = viaDouble.solo;

    auto setBoth = [&](int lp, const char* field, float v) {
        char z[48];
        snprintf(z, sizeof z, "looper%2d/%s", lp, field);
        float* a = fui.find(z);
        if (!a) { fprintf(stderr, "missing zone %s\n", z); exit(2); }
        *a = v;
        for (Follower* f : followers) {
            float* b = f->ui.find(z);
            if (!b) { fprintf(stderr, "missing zone %s\n", z); exit(2); }
            *b = v;
        }
    };

    const long take0 = 96000;
    const long t1 = take0 + 4000;
    const long kClearAt = t1 + 600000;
    std::vector<Event> ev = {
        { 1000, 0, "rec", 1 },
        { 50000, 1, "rec", 1 },
        { 1000 + take0 - 1280, 0, "finishtarget", (float)take0 },
        { 1000 + take0 - 1280, 0, "finishreq", 1 },
        { 1000 + take0 - 1216, 0, "finishreq", 0 },
        { 1000 + take0, 0, "rec", 0 },
        { 1000 + take0 + 64, 0, "play", 1 },
        { 110000, 1, "rec", 0 },
        { t1 + 20000, 1, "rec", 1 },
        { t1 + 20000 + 30000, 1, "finishtarget", 36000 },
        { t1 + 20000 + 30000, 1, "finishreq", 1 },
        { t1 + 20000 + 30064, 1, "finishreq", 0 },
        { t1 + 20000 + 30064, 1, "rec", 0 },
        { t1 + 20000 + 30128, 1, "play", 1 },
        { t1 + 120000, 1, "vol", 0.5f },
        { t1 + 400000, 0, "erase", 1 },
        { t1 + 400000, 0, "play", 0 },
        { t1 + 403200, 0, "erase", 0 },
        { t1 + 420000, 0, "rec", 1 },
        { t1 + 420000 + 40000, 0, "finishtarget", 48000 },
        { t1 + 420000 + 40000, 0, "finishreq", 1 },
        { t1 + 420000 + 40064, 0, "finishreq", 0 },
        { t1 + 420000 + 40064, 0, "rec", 0 },
        { t1 + 420000 + 50000, 0, "play", 1 },
        { kClearAt, -1, "clearall", 1 },
        { kClearAt, 0, "play", 0 },
        { kClearAt, 1, "play", 0 },
        { kClearAt + 3200, -1, "clearall", 0 },
    };
    const long kVolumeAt = t1 + 120000;
    const long kVolumeFade = 240;
    const long kEraseAt = t1 + 400000;
    const long kSeamEraseFrom = t1 + 262000;
    const long kSeamEraseUntil = t1 + 299000;
    const long kSeamEraseRelease = 3200;
    const double kSeamEraseWithin = 120.0;
    long seamEraseAt = -1;
    double seamEraseReadPos = -1.0;
    float clearAllNow = 0.0f;
    double stopStep = 0.0;
    float prevSum = 0.0f;

    const long total = t1 + 700000;
    std::vector<float> in(kN), prevFilt(kN), masterPhase(kN), clearAll(kN, 0.0f), effSpeed(kN), manualSpeed(kN);
    std::vector<float> masterLenB(kN), sidechain(kN, 0.0f), recordedBeats(kN), foldNow(kN, 0.0f);
    std::vector<std::vector<float>> fout(2 + kParityLoopers, std::vector<float>(kN));
    float* fins[10] = { in.data(), prevFilt.data(), clearAll.data(), effSpeed.data(), manualSpeed.data(),
                        masterPhase.data(), masterLenB.data(), sidechain.data(), recordedBeats.data(), foldNow.data() };
    std::vector<float*> fouts;
    for (auto& v : fout) fouts.push_back(v.data());

    double phase = 0.7 * (double)take0;
    double masterLen = 0.0;
    long anchoredAtTheGrid = 0;
    double sumSq = 0.0;
    double seamStep = 0.0;
    float s1 = 0.0f, s2 = 0.0f;
    size_t evi = 0;
    const long kRateSpan = 100 * kN;
    double rateAfterLatePunch = 0.0, rateAfterReleasedPunch = 0.0;
    double readFrom[2] = {};
    auto playedRate = [&](int lp, long since, long base, double& rate) {
        char z[48];
        snprintf(z, sizeof z, "looper%2d/readposdiag2", lp);
        const double at = *eui.find(z);
        snprintf(z, sizeof z, "looper%2d/wraplen", lp);
        const double len = *eui.find(z);
        if (base >= since && base < since + kN) readFrom[lp] = at;
        if (base >= since + kRateSpan && base < since + kRateSpan + kN) rate = std::fmod(at - readFrom[lp] + len, len) / (double)kRateSpan;
    };
    for (long base = 0; base < total; base += kN) {
        while (evi < ev.size() && ev[evi].at <= base) {
            if (ev[evi].looper < 0) clearAllNow = ev[evi].value;
            else setBoth(ev[evi].looper, ev[evi].field, ev[evi].value);
            evi++;
        }
        if (seamEraseAt < 0 && base >= kSeamEraseFrom && base < kSeamEraseUntil && *eui.find("looper 1/readposdiag2") < kSeamEraseWithin) {
            seamEraseAt = base;
            seamEraseReadPos = *eui.find("looper 1/readposdiag2");
            setBoth(1, "erase", 1);
            setBoth(1, "play", 0);
        }
        if (seamEraseAt >= 0 && base == seamEraseAt + kSeamEraseRelease) setBoth(1, "erase", 0);
        if (masterLen == 0.0 && base >= 1000 + take0 - 640) masterLen = (double)take0;
        const bool firstTakeRuns = ((int)*fui.find("looper 0/stateflagsdiag") & 8) != 0;
        const float firstTakeAge = firstTakeRuns ? *fui.find("looper 0/writeidx") + 1.0f : -1.0f;
        if (masterLen > 0.0 && anchoredAtTheGrid == 0 && firstTakeRuns && ((int)*fui.find("looper 1/stateflagsdiag") & 8) != 0) anchoredAtTheGrid = base;
        for (int lp = 0; lp < kParityLoopers; lp++) {
            char z[48];
            snprintf(z, sizeof z, "looper%2d/firsttakeage", lp);
            *fui.find(z) = firstTakeAge;
        }
        double link = base < t1 + 410000 ? 1.0000017 : 1.0;
        double manual = 1.0;
        if (base > t1 + 52000 && base < t1 + 58000) manual = 0.5;
        if (base > t1 + 440000 && base < t1 + 464000) manual = 2.0;
        if (base > t1 + 200000 && base < t1 + 260000) manual = 0.5;
        if (base > t1 + 300000 && base < t1 + 330000) manual = 2.0;
        double eff = manual * link;
        bool fold = base > t1 + 340000 && base < t1 + 350000;
        for (int i = 0; i < kN; i++) {
            long t = base + i;
            float x = 0.3f * (float)std::sin(2.0 * M_PI * 220.37 * t / 48000.0) + 0.2f * (float)std::sin(2.0 * M_PI * 331.21 * t / 48000.0);
            in[i] = x;
            prevFilt[i] = x;
            effSpeed[i] = (float)eff;
            manualSpeed[i] = (float)manual;
            masterLenB[i] = (float)masterLen;
            recordedBeats[i] = 8.0f;
            foldNow[i] = fold ? 1.0f : 0.0f;
            clearAll[i] = clearAllNow;
            if (masterLen > 0.0) {
                phase += link;
                if (phase >= masterLen) phase -= masterLen;
            }
            const double heard = masterLen > 0.0 ? phase : 0.0;
            masterPhase[i] = (float)heard;
            viaDouble.phase[i] = heard;
            viaFloat.phase[i] = (double)masterPhase[i];
        }
        faust->compute(kN, fins, fouts.data());
        for (Follower* f : followers) {
            aloop::LoopEngine::Inputs ein{ prevFilt.data(), f->phase.data(), clearAllNow, (float)eff, (float)manual,
                                           (float)masterLen, 0.0f, 8.0f, fold ? 1.0f : 0.0f };
            ein.masterLooper = 0;
            f->engine->compute(kN, ein, f->sum.data(), f->solos.data());
            for (int i = 0; i < kN; i++) {
                const double a = fout[1][i], b = f->sum[i];
                const bool volumeFades = base + kN > kVolumeAt && base + i < kVolumeAt + kN + kVolumeFade;
                if (volumeFades) continue;
                f->diffSq += (a - b) * (a - b);
                if (std::fabs(a - b) > f->maxDiff) f->maxDiff = std::fabs(a - b);
                if (std::fabs(a - b) > 1e-3 && f->maxDiff == std::fabs(a - b) && std::getenv("PARITY_TRACE"))
                    fprintf(stderr, "%s phase t=%ld diff %f faust %f engine %f\n", f->phaseKind, base + i, a - b, a, b);
            }
        }
        for (int i = 0; i < kN; i++) {
            const float s0 = eSolo[0][i];
            if (base + i >= 200000 && base + i < t1 + 200000 && std::fabs(s0 - 2.0f * s1 + s2) > seamStep) seamStep = std::fabs(s0 - 2.0f * s1 + s2);
            s2 = s1; s1 = s0;
            const long t = base + i;
            const bool nearSeamErase = seamEraseAt >= 0 && t >= seamEraseAt - 64 && t < seamEraseAt + 1024;
            const bool nearStop = (t >= kEraseAt - 64 && t < kEraseAt + 1024) || (t >= kClearAt - 64 && t < kClearAt + 1024) || nearSeamErase;
            if (nearStop && std::fabs(eSum[i] - prevSum) > stopStep) stopStep = std::fabs(eSum[i] - prevSum);
            prevSum = eSum[i];
            const double a = fout[1][i];
            sumSq += a * a;
        }
        playedRate(1, t1 + 80000, base, rateAfterLatePunch);
        playedRate(0, t1 + 480000, base, rateAfterReleasedPunch);
        for (Follower* fo : followers) {
            for (int lp = 0; lp < kParityLoopers; lp++) {
                char z[48];
                const char* exact[] = { "writeidx", "wraplen", "stateflagsdiag" };
                for (const char* f : exact) {
                    snprintf(z, sizeof z, "looper%2d/%s", lp, f);
                    float a = *fui.find(z), b = *fo->ui.find(z);
                    if (std::fabs(a - b) > 0.5f) {
                        if (fo->metaMismatch < 5) fprintf(stderr, "%s phase t=%ld %s faust=%f engine=%f\n", fo->phaseKind, base, z, a, b);
                        fo->metaMismatch++;
                    }
                }
                snprintf(z, sizeof z, "looper%2d/readposdiag2", lp);
                float ra = *fui.find(z), rb = *fo->ui.find(z);
                char wz[48];
                snprintf(wz, sizeof wz, "looper%2d/wraplen", lp);
                double wl = std::max(1.0f, *fo->ui.find(wz));
                double d = std::fabs(ra - rb);
                d = std::min(d, wl - d);
                char pz[48];
                snprintf(pz, sizeof pz, "looper%2d/play", lp);
                if (*fo->ui.find(pz) > 0.5f && d > fo->worstRead) fo->worstRead = d;
            }
        }
    }
    const bool punchLatched = std::fabs(rateAfterLatePunch - 1.0) < 0.01 && std::fabs(rateAfterReleasedPunch - 2.0) < 0.01;
    printf("loop engine parity vs dsp/loop.dsp over %ld samples, signal energy %.3f\n", total, sumSq);
    bool followersOk = sumSq > 1.0;
    for (Follower* f : followers) {
        const double rel = sumSq > 0 ? 10.0 * std::log10(f->diffSq / sumSq + 1e-30) : 0.0;
        const double peakDb = 20.0 * std::log10(f->maxDiff + 1e-30);
        printf("  engine fed the %s master phase: diff/signal %.1f dB (limit -60), peak diff %.1f dBFS, worst read-head offset %.4f samples (limit 0.5), meter mismatches %ld\n",
               f->phaseKind, rel, peakDb, f->worstRead, f->metaMismatch);
        followersOk = followersOk && rel < -60.0 && f->worstRead < 0.5 && f->metaMismatch == 0;
    }
    printf("  pool chunks held: looper0 %d looper1 %d, dropped writes %llu\n",
           engine->chunksHeld(0), engine->chunksHeld(1), (unsigned long long)engine->droppedWrites());
    printf("  largest second difference of a playing loop across its wraps %.5f\n", seamStep);
    printf("  looper 1 erased at %ld, %.1f samples after its loop top, inside its seam crossfade (needed: under %.0f)\n", seamEraseAt, seamEraseReadPos, kSeamEraseWithin);
    printf("  largest sample step of the loop sum at the erases and CLEAR_ALL %.5f (limit 0.05)\n", stopStep);
    printf("  a punch pressed after the stop press leaves the take at %.4f, one released after it at %.4f\n", rateAfterLatePunch, rateAfterReleasedPunch);
    printf("  whole-sample copy renders %llu\n", (unsigned long long)engine->wholeSampleRenders());
    const bool seamErased = seamEraseAt >= 0 && seamEraseReadPos >= 0.0 && seamEraseReadPos < kSeamEraseWithin;
    printf("  a second take was running when the first take brought the grid, at %ld (needed: above 0)\n", anchoredAtTheGrid);
    bool ok = anchoredAtTheGrid > 0 && punchLatched && followersOk && seamErased && seamStep < 0.01 && stopStep < 0.05;
    printf(ok ? "loop engine parity: PASS\n" : "loop engine parity: FAIL\n");
    return ok ? 0 : 1;
}

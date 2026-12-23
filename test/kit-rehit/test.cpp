#include "dsp/output_mix.h"
#include "storage/performance_store.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {

using aloop::Sampler;

constexpr int kRate = Sampler::SR;
constexpr int kBlock = 64;
constexpr uint8_t kFullVelocity = 127;
constexpr double kLsbPerFullScale = 32768.0;
constexpr double kFullScale = 1.0;
constexpr double kRollMs = 3000.0;
constexpr double kRehitMs[] = { 10.0, 20.0, 30.0, 50.0, 80.0, 125.0, 250.0 };
constexpr int kRehits = (int)(sizeof kRehitMs / sizeof kRehitMs[0]);
constexpr double kTwoFullVoicesRiseDb = 6.0206;
constexpr double kFloatRounding = 1e-7;
constexpr double kModelToleranceLsb = 1.0;
constexpr int kVoicesOneKeyMayUse = 2;
constexpr int kKitStateSlot = 0;
constexpr int kGrooveBars = 8;
constexpr int kStepsPerBar = 16;
constexpr double kFallbackTempoBpm = 120.0;
constexpr int kSilenceBlocks = 4;
constexpr double kNoLevelDb = -200.0;

enum Pad : int {
    kKick, kCrossStick, kSnare, kSnare2, kGhostSnare, kTomLow, kHatClosed, kTomMid, kHatPedal, kTomHigh,
    kHatOpen, kKick2, kCrash, kRide, kRimshot, kRideBell, kSnare3, kHatHalf, kShaker, kPerc1,
    kPerc2, kPerc3, kBass1, kBass2, kTonal, kPads
};
static_assert(kPads == Sampler::NUM_DRUM, "the groove names every drum key of the shared kit layout");

struct Stroke {
    Pad pad;
    int step;
    int strokes;
    double apartMs;
};

constexpr Stroke kGrooveBar[] = {
    { kKick, 0, 1, 0.0 }, { kCrash, 0, 1, 0.0 }, { kBass1, 0, 1, 0.0 }, { kTonal, 0, 1, 0.0 }, { kHatClosed, 0, 1, 0.0 },
    { kShaker, 1, 1, 0.0 },
    { kHatClosed, 2, 1, 0.0 }, { kRide, 2, 1, 0.0 },
    { kGhostSnare, 3, 2, 30.0 }, { kPerc1, 3, 1, 0.0 },
    { kSnare, 4, 1, 0.0 }, { kHatClosed, 4, 1, 0.0 },
    { kRideBell, 5, 1, 0.0 }, { kShaker, 5, 1, 0.0 },
    { kHatOpen, 6, 1, 0.0 }, { kRimshot, 6, 1, 0.0 },
    { kKick, 7, 1, 0.0 }, { kPerc3, 7, 1, 0.0 },
    { kHatClosed, 8, 1, 0.0 }, { kKick2, 8, 1, 0.0 }, { kBass2, 8, 1, 0.0 },
    { kGhostSnare, 9, 1, 0.0 }, { kShaker, 9, 1, 0.0 },
    { kKick, 10, 2, 20.0 }, { kHatClosed, 10, 1, 0.0 }, { kSnare3, 10, 1, 0.0 },
    { kHatHalf, 11, 1, 0.0 }, { kPerc2, 11, 1, 0.0 },
    { kSnare, 12, 2, 30.0 }, { kSnare2, 12, 1, 0.0 }, { kHatClosed, 12, 1, 0.0 },
    { kHatPedal, 13, 1, 0.0 }, { kTomHigh, 13, 1, 0.0 }, { kShaker, 13, 1, 0.0 },
    { kHatOpen, 14, 1, 0.0 }, { kTomMid, 14, 1, 0.0 }, { kCrossStick, 14, 1, 0.0 },
    { kTomLow, 15, 1, 0.0 }, { kSnare, 15, 4, 10.0 },
};

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}

long framesOf(double ms) { return std::lround(ms * kRate / 1000.0); }

double dbfs(double level) { return level > 0.0 ? 20.0 * std::log10(level) : kNoLevelDb; }

double lsb(double fullScaleUnits) { return fullScaleUnits * kLsbPerFullScale; }

struct Level {
    double peak = 0.0;
    long fullScale = 0;

    void add(double x) {
        const double a = std::fabs(x);
        if (a > peak) peak = a;
        if (a >= kFullScale) fullScale++;
    }
};

template <typename Sample>
Level levelOf(const std::vector<Sample>& x) {
    Level level;
    for (const Sample v : x) level.add((double)v);
    return level;
}

struct Hit {
    long at;
    int pad;
};

template <typename Sample>
Level levelFrom(const std::vector<Sample>& x, long first) {
    Level level;
    for (size_t t = (size_t)std::max(0L, first); t < x.size(); t++) level.add((double)x[t]);
    return level;
}

struct Kit {
    std::string name;
    double tempoBpm = kFallbackTempoBpm;
    std::string role[Sampler::NUM_DRUM];
    std::vector<float> clip[Sampler::NUM_DRUM];
    std::unique_ptr<Sampler> sampler;
    int rendersStillSounding = 0;
    int mostVoicesOneKey = 0;
};

bool loadKit(const std::string& root, const std::string& name, Kit& kit) {
    const std::string folder = root + "/" + name;
    kit.name = name;
    std::string text;
    aloop::JsonValue manifest;
    if (aloop::readTextFile(folder + "/kit.json", text) && aloop::JsonValue::parse(text, manifest)) {
        kit.tempoBpm = manifest["tempo_bpm"].number(kFallbackTempoBpm);
        for (const auto& [slot, entry] : manifest["slots"].fields) {
            const int pad = std::atoi(slot.c_str());
            if (pad >= 0 && pad < Sampler::NUM_DRUM) kit.role[pad] = entry["role"].str;
        }
    }
    Sampler::Bank bank;
    bank.reserve(&aloop::samplePool());
    aloop::SamplerSound sound;
    if (!aloop::readKit(folder, kRate, bank, sound)) return false;
    for (int pad = 0; pad < Sampler::NUM_DRUM; pad++) {
        const Sampler::Clip& c = bank.drum[pad];
        if (!c.loaded) continue;
        kit.clip[pad].resize((size_t)c.len);
        c.track.copyRange(c.origin, c.len, kit.clip[pad].data());
    }
    kit.sampler = std::make_unique<Sampler>();
    kit.sampler->setEnvelopes(sound.envelopes);
    kit.sampler->offerState(kKitStateSlot, bank);
    kit.sampler->pushEvent(Sampler::EV_STATE_APPLY, kKitStateSlot, 0);
    float settle[kBlock] = {};
    kit.sampler->renderInto(settle, kBlock);
    return true;
}

long framesFor(const Kit& kit, const std::vector<Hit>& hits) {
    long end = 0;
    for (const Hit& h : hits) end = std::max(end, h.at + (long)kit.clip[h.pad].size());
    return end + kSilenceBlocks * kBlock;
}

std::vector<float> render(Kit& kit, std::vector<Hit> hits, int* mostVoices = nullptr) {
    const long frames = framesFor(kit, hits);
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.at < b.at; });
    const long blocks = (frames + kBlock - 1) / kBlock;
    std::vector<float> out((size_t)(blocks * kBlock), 0.0f);
    std::vector<Sampler::TimedNote> notes;
    size_t next = 0;
    int voices = 0;
    for (long b = 0; b < blocks; b++) {
        const long first = b * kBlock;
        notes.clear();
        for (; next < hits.size() && hits[next].at < first + kBlock; next++)
            notes.push_back(Sampler::TimedNote{ (int)(hits[next].at - first), true, (uint8_t)(Sampler::BASE_NOTE + hits[next].pad), kFullVelocity });
        kit.sampler->renderInto(out.data() + first, kBlock, notes.data(), (int)notes.size());
        voices = std::max(voices, kit.sampler->activeVoices());
    }
    if (kit.sampler->activeVoices() != 0) kit.rendersStillSounding++;
    if (mostVoices) *mostVoices = voices;
    return out;
}

std::vector<double> stackedVoices(const Kit& kit, const std::vector<Hit>& hits) {
    const size_t frames = (size_t)framesFor(kit, hits);
    std::vector<double> sum(frames, 0.0);
    for (const Hit& h : hits) {
        const std::vector<float>& c = kit.clip[h.pad];
        const size_t from = (size_t)h.at;
        const size_t n = std::min(c.size(), frames - from);
        for (size_t i = 0; i < n; i++) sum[from + i] += (double)c[i];
    }
    for (double& v : sum) v /= kLsbPerFullScale;
    return sum;
}

std::vector<double> oneVoicePerKey(const std::vector<float>& clip, const std::vector<Hit>& hits, size_t frames, bool rampInOverStolen) {
    std::vector<double> out(frames, 0.0);
    const long len = (long)clip.size();
    const double fadeStep = 1.0 / Sampler::RETRIGGER_FADE;
    for (size_t h = 0; h < hits.size(); h++) {
        const long start = hits[h].at;
        const long stolenAt = h + 1 < hits.size() ? hits[h + 1].at : std::numeric_limits<long>::max();
        const bool steals = h > 0 && start - hits[h - 1].at < len;
        for (long i = 0; i < len && start + i < (long)frames; i++) {
            const long t = start + i;
            const double fadeOut = t < stolenAt ? 1.0 : 1.0 - (double)(t - stolenAt + 1) * fadeStep;
            if (fadeOut <= 0.0) break;
            const double rampIn = rampInOverStolen && steals ? std::min(1.0, (double)(i + 1) * fadeStep) : 1.0;
            const double lastSampleFade = i == len - 1 && t < stolenAt ? 1.0 - fadeStep : 1.0;
            out[(size_t)t] += (double)clip[(size_t)i] * fadeOut * rampIn * lastSampleFade;
        }
    }
    for (double& v : out) v /= kLsbPerFullScale;
    return out;
}

std::vector<Hit> roll(int pad, long apart) {
    std::vector<Hit> hits;
    for (long at = 0; at < framesOf(kRollMs); at += apart) hits.push_back(Hit{ at, pad });
    return hits;
}

double largestStep(const std::vector<float>& clip) {
    double step = 0.0;
    for (size_t i = 1; i < clip.size(); i++) step = std::max(step, std::fabs((double)clip[i] - (double)clip[i - 1]));
    return step / kLsbPerFullScale;
}

struct Steal {
    double fadeStep = 0.0;
    double cutStep = 0.0;
    double leftover = 0.0;
};

Steal stealAt(Kit& kit, int pad, long apart, const std::vector<float>& alone) {
    const std::vector<float> both = render(kit, { Hit{ 0, pad }, Hit{ apart, pad } });
    Steal steal;
    const long fadeEnd = apart + Sampler::RETRIGGER_FADE;
    double previous = 0.0;
    for (long t = 0; t < (long)both.size(); t++) {
        const long laterAt = t - apart;
        const double later = laterAt >= 0 && laterAt < (long)alone.size() ? (double)alone[(size_t)laterAt] : 0.0;
        const double stolen = (double)both[(size_t)t] - later;
        if (t >= apart && t <= fadeEnd) steal.fadeStep = std::max(steal.fadeStep, std::fabs(stolen - previous));
        if (t > fadeEnd) steal.leftover = std::max(steal.leftover, std::fabs(stolen));
        previous = stolen;
    }
    if (apart >= 1 && apart - 1 < (long)alone.size()) steal.cutStep = std::fabs((double)alone[(size_t)(apart - 1)]);
    return steal;
}

struct PadResult {
    double clipPeak = 0.0;
    double modelMismatch = 0.0;
    Level single;
    Level sampler[kRehits];
    Level stacked[kRehits];
    Level crossfade[kRehits];
    Steal steal[kRehits];
    double clipStep = 0.0;
    int mostVoices = 0;
};

struct KitResult {
    std::string name;
    Level single, sampler, stacked;
    int singlePad = -1, samplerPad = -1, samplerAt = 0, stackedPad = -1, stackedAt = 0;
    double worstRiseDb = kNoLevelDb;
    int risePad = -1, riseAt = 0;
    double worstCrossfadeRiseDb = kNoLevelDb;
    int crossfadePad = -1, crossfadeAt = 0;
    double deepestShaveDb = 0.0;
    int shavePad = -1, shaveAt = 0;
    double worstModelMismatch = 0.0;
    double worstStepRatio = 0.0, stepFade = 0.0, stepClip = 0.0;
    int stepPad = -1, stepAt = 0;
    Level grooveBefore, grooveAfter, grooveStacked;
    uint64_t kneeSamples = 0;
    uint32_t steals = 0, cuts = 0, refused = 0;
    int grooveHits = 0;
    double grooveTempo = 0.0;
};

double riseDb(const Level& rehit, const Level& single) {
    return single.peak > 0.0 ? 20.0 * std::log10(rehit.peak / single.peak) : 0.0;
}

PadResult measurePad(Kit& kit, int pad) {
    PadResult r;
    const std::vector<float> alone = render(kit, { Hit{ 0, pad } });
    r.single = levelOf(alone);
    r.clipStep = largestStep(kit.clip[pad]);
    for (const float v : kit.clip[pad]) r.clipPeak = std::max(r.clipPeak, std::fabs((double)v) / kLsbPerFullScale);
    for (int i = 0; i < kRehits; i++) {
        const long apart = framesOf(kRehitMs[i]);
        const std::vector<Hit> hits = roll(pad, apart);
        int voices = 0;
        const std::vector<float> rolled = render(kit, hits, &voices);
        r.sampler[i] = levelOf(rolled);
        r.mostVoices = std::max(r.mostVoices, voices);
        const std::vector<double> modelled = oneVoicePerKey(kit.clip[pad], hits, rolled.size(), false);
        for (size_t t = 0; t < rolled.size(); t++) r.modelMismatch = std::max(r.modelMismatch, std::fabs((double)rolled[t] - modelled[t]));
        r.crossfade[i] = levelFrom(oneVoicePerKey(kit.clip[pad], hits, rolled.size(), true), hits.size() > 1 ? hits[1].at : 0);
        r.stacked[i] = levelOf(stackedVoices(kit, hits));
        r.steal[i] = stealAt(kit, pad, apart, alone);
    }
    return r;
}

void printPadHeader() {
    std::printf("%-11s %3s %-12s %8s |", "kit", "pad", "role", "single");
    for (const double ms : kRehitMs) std::printf(" %6.0fms", ms);
    std::printf(" | %6s | %6s %6s | independent voices dBFS at the same intervals                | %6s %6s %6s | %6s %6s %6s\n",
                "rise", ">=0 s", ">=0 i", "clip", "fade", "cut", "model", "xfade", "shave");
}

void printPad(const Kit& kit, int pad, const PadResult& r) {
    std::printf("%-11s %3d %-12s %+8.2f |", kit.name.c_str(), pad, kit.role[pad].c_str(), dbfs(r.single.peak));
    long samplerFull = 0, stackedFull = 0;
    double rise = kNoLevelDb, crossfadeRise = kNoLevelDb, shave = 0.0, fade = 0.0, cut = 0.0;
    for (int i = 0; i < kRehits; i++) {
        std::printf(" %+8.2f", dbfs(r.sampler[i].peak));
        crossfadeRise = std::max(crossfadeRise, riseDb(r.crossfade[i], r.single));
        shave = std::min(shave, riseDb(r.crossfade[i], r.single));
        samplerFull += r.sampler[i].fullScale;
        stackedFull += r.stacked[i].fullScale;
        rise = std::max(rise, riseDb(r.sampler[i], r.single));
        if (r.steal[i].fadeStep > fade) { fade = r.steal[i].fadeStep; cut = r.steal[i].cutStep; }
    }
    std::printf(" | %+6.2f | %6ld %6ld |", rise, samplerFull, stackedFull);
    for (int i = 0; i < kRehits; i++) std::printf(" %+8.2f", dbfs(r.stacked[i].peak));
    std::printf(" | %6.0f %6.0f %6.0f | %6.3f %+6.2f %+6.2f\n", lsb(r.clipStep), lsb(fade), lsb(cut), lsb(r.modelMismatch), crossfadeRise, shave);
}

void foldPad(KitResult& k, int pad, const PadResult& r) {
    k.worstModelMismatch = std::max(k.worstModelMismatch, r.modelMismatch);
    if (r.single.peak > k.single.peak) k.singlePad = pad;
    k.single.peak = std::max(k.single.peak, r.single.peak);
    k.single.fullScale += r.single.fullScale;
    for (int i = 0; i < kRehits; i++) {
        if (r.sampler[i].peak > k.sampler.peak) { k.samplerPad = pad; k.samplerAt = i; }
        k.sampler.peak = std::max(k.sampler.peak, r.sampler[i].peak);
        k.sampler.fullScale += r.sampler[i].fullScale;
        if (r.stacked[i].peak > k.stacked.peak) { k.stackedPad = pad; k.stackedAt = i; }
        k.stacked.peak = std::max(k.stacked.peak, r.stacked[i].peak);
        k.stacked.fullScale += r.stacked[i].fullScale;
        const double rise = riseDb(r.sampler[i], r.single);
        if (rise > k.worstRiseDb) { k.worstRiseDb = rise; k.risePad = pad; k.riseAt = i; }
        const double crossfadeRise = riseDb(r.crossfade[i], r.single);
        if (crossfadeRise > k.worstCrossfadeRiseDb) { k.worstCrossfadeRiseDb = crossfadeRise; k.crossfadePad = pad; k.crossfadeAt = i; }
        if (crossfadeRise < k.deepestShaveDb) { k.deepestShaveDb = crossfadeRise; k.shavePad = pad; k.shaveAt = i; }
        const double ratio = r.clipStep > 0.0 ? r.steal[i].fadeStep / r.clipStep : 0.0;
        if (ratio > k.worstStepRatio || k.stepPad < 0) {
            k.worstStepRatio = ratio; k.stepFade = r.steal[i].fadeStep; k.stepClip = r.clipStep; k.stepPad = pad; k.stepAt = i;
        }
    }
}

struct KitChecks {
    std::string notLive, singleOffClip, offModel, reachesFullScale, risesTooFar, fadeSteps, fadeLingers, stacksVoices;

    static void note(std::string& failing, bool failed, const Kit& kit, int pad, const std::string& detail) {
        if (failed) failing += " " + std::to_string(pad) + " " + kit.role[pad] + " (" + detail + ");";
    }

    void report(const std::string& kit) const {
        auto verdict = [&](const std::string& failing, const std::string& claim) {
            expect(failing.empty(), kit + ": " + claim + (failing.empty() ? " on every pad" : ", failing pads:" + failing));
        };
        verdict(notLive, "every pad readKit loaded is live in the sampler after EV_STATE_APPLY");
        verdict(singleOffClip, "one hit through the sampler peaks where the clip readKit loaded peaks");
        verdict(offModel, "re-hits through the sampler match, sample for sample within 1 LSB, one voice per key: the new voice at full gain from its first sample and the old one faded linearly over " + std::to_string(Sampler::RETRIGGER_FADE) + " samples");
        verdict(reachesFullScale, "re-hits through the sampler stay under 0 dBFS");
        verdict(risesTooFar, "re-hits through the sampler rise less over one hit than two full voices would (+6.02 dB): the stolen voice is fading under the new attack");
        verdict(fadeSteps, "the stolen voice's fade steps no further than the clip's own largest sample-to-sample step");
        verdict(fadeLingers, "the stolen voice is silent " + std::to_string(Sampler::RETRIGGER_FADE) + " samples after the re-hit");
        verdict(stacksVoices, "a roll on one key sounds at most two voices, the new one and the one fading");
    }
};

void checkPad(const Kit& kit, int pad, const PadResult& r, KitChecks& checks) {
    char detail[96];
    std::snprintf(detail, sizeof detail, "%+.2f against %+.2f dBFS", dbfs(r.single.peak), dbfs(r.clipPeak));
    KitChecks::note(checks.singleOffClip, std::fabs(r.clipPeak - r.single.peak) > kFloatRounding, kit, pad, detail);
    std::snprintf(detail, sizeof detail, "%.3f LSB", lsb(r.modelMismatch));
    KitChecks::note(checks.offModel, lsb(r.modelMismatch) > kModelToleranceLsb, kit, pad, detail);
    for (int i = 0; i < kRehits; i++) {
        std::snprintf(detail, sizeof detail, "%.0f ms: %+.2f dBFS", kRehitMs[i], dbfs(r.sampler[i].peak));
        KitChecks::note(checks.reachesFullScale, r.sampler[i].peak >= kFullScale, kit, pad, detail);
        std::snprintf(detail, sizeof detail, "%.0f ms: %+.2f dB", kRehitMs[i], riseDb(r.sampler[i], r.single));
        KitChecks::note(checks.risesTooFar, riseDb(r.sampler[i], r.single) >= kTwoFullVoicesRiseDb, kit, pad, detail);
        std::snprintf(detail, sizeof detail, "%.0f ms: %.1f against %.1f LSB", kRehitMs[i], lsb(r.steal[i].fadeStep), lsb(r.clipStep));
        KitChecks::note(checks.fadeSteps, r.steal[i].fadeStep > r.clipStep + kFloatRounding, kit, pad, detail);
        std::snprintf(detail, sizeof detail, "%.0f ms: %.3f LSB", kRehitMs[i], lsb(r.steal[i].leftover));
        KitChecks::note(checks.fadeLingers, r.steal[i].leftover > 0.0, kit, pad, detail);
    }
    std::snprintf(detail, sizeof detail, "%d voices", r.mostVoices);
    KitChecks::note(checks.stacksVoices, r.mostVoices > kVoicesOneKeyMayUse, kit, pad, detail);
}

void runGroove(Kit& kit, KitResult& k) {
    const double stepFrames = 60.0 / kit.tempoBpm / 4.0 * kRate;
    const double barFrames = stepFrames * kStepsPerBar;
    std::vector<Hit> hits;
    uint32_t padsInBar = 0;
    for (int bar = 0; bar < kGrooveBars; bar++) {
        for (const Stroke& s : kGrooveBar) {
            if (kit.clip[s.pad].empty()) continue;
            for (int r = 0; r < s.strokes; r++)
                hits.push_back(Hit{ std::lround(bar * barFrames + s.step * stepFrames) + r * framesOf(s.apartMs), s.pad });
            if (bar == 0) padsInBar |= 1u << s.pad;
        }
    }
    uint32_t loadedPads = 0;
    for (int pad = 0; pad < Sampler::NUM_DRUM; pad++) if (!kit.clip[pad].empty()) loadedPads |= 1u << pad;
    expect(padsInBar == loadedPads, kit.name + ": the groove hits every pad of the kit in every bar");
    const uint32_t steals = kit.sampler->voiceSteals(), cuts = kit.sampler->voiceCuts(), refused = kit.sampler->refusedNotes();
    std::vector<float> master = render(kit, hits);
    k.grooveHits = (int)hits.size();
    k.grooveTempo = kit.tempoBpm;
    k.steals = kit.sampler->voiceSteals() - steals;
    k.cuts = kit.sampler->voiceCuts() - cuts;
    k.refused = kit.sampler->refusedNotes() - refused;
    k.grooveBefore = levelOf(master);
    k.grooveStacked = levelOf(stackedVoices(kit, hits));
    aloop::SoftKneeCounts knee;
    for (size_t first = 0; first + kBlock <= master.size(); first += kBlock) {
        float* const block = master.data() + first;
        aloop::softKneeBlock(block, kBlock, aloop::absPeakBlock(block, kBlock), knee);
    }
    k.grooveAfter = levelOf(master);
    k.kneeSamples = knee.aboveKneeSamples;
}

void printKit(FILE* out, const KitResult& k, bool markdown) {
    auto at = [](int i) { return kRehitMs[i]; };
    if (markdown) {
        std::fprintf(out, "| %s | %+.2f (%ld) | %+.2f (%ld), pad %d at %.0f ms | %+.2f (%ld), pad %d at %.0f ms | %+.2f dB, pad %d at %.0f ms | %.3f LSB | %+.2f dB, pad %d at %.0f ms; %+.2f dB off a re-hit, pad %d at %.0f ms | %.0f / %.0f LSB, pad %d at %.0f ms | %.0f bpm, %d hits: %+.2f (%ld) | %+.2f (%ld), %llu in knee | %+.2f (%ld) | %u / %u / %u |\n",
                     k.name.c_str(), dbfs(k.single.peak), k.single.fullScale,
                     dbfs(k.sampler.peak), k.sampler.fullScale, k.samplerPad, at(k.samplerAt),
                     dbfs(k.stacked.peak), k.stacked.fullScale, k.stackedPad, at(k.stackedAt),
                     k.worstRiseDb, k.risePad, at(k.riseAt),
                     lsb(k.worstModelMismatch), k.worstCrossfadeRiseDb, k.crossfadePad, at(k.crossfadeAt), k.deepestShaveDb, k.shavePad, at(k.shaveAt),
                     lsb(k.stepFade), lsb(k.stepClip), k.stepPad, at(k.stepAt),
                     k.grooveTempo, k.grooveHits, dbfs(k.grooveBefore.peak), k.grooveBefore.fullScale,
                     dbfs(k.grooveAfter.peak), k.grooveAfter.fullScale, (unsigned long long)k.kneeSamples,
                     dbfs(k.grooveStacked.peak), k.grooveStacked.fullScale,
                     k.steals, k.cuts, k.refused);
        return;
    }
    std::fprintf(out, "%s: single hit %+.2f dBFS (%ld samples >= 0 dBFS, pad %d); re-hits through the sampler %+.2f dBFS (%ld, pad %d at %.0f ms); "
                      "independent voices %+.2f dBFS (%ld, pad %d at %.0f ms); worst rise over one hit %+.2f dB (pad %d at %.0f ms); "
                      "sampler against the one-voice-per-key model %.3f LSB at most; a 48-sample ramp-in over a stolen voice would rise %+.2f dB at most (pad %d at %.0f ms) and take up to %+.2f dB off a re-hit's peak (pad %d at %.0f ms); "
                      "largest fade step %.0f LSB against the clip's own %.0f LSB (pad %d at %.0f ms)\n",
                 k.name.c_str(), dbfs(k.single.peak), k.single.fullScale, k.singlePad,
                 dbfs(k.sampler.peak), k.sampler.fullScale, k.samplerPad, at(k.samplerAt),
                 dbfs(k.stacked.peak), k.stacked.fullScale, k.stackedPad, at(k.stackedAt),
                 k.worstRiseDb, k.risePad, at(k.riseAt), lsb(k.worstModelMismatch), k.worstCrossfadeRiseDb, k.crossfadePad, at(k.crossfadeAt), k.deepestShaveDb, k.shavePad, at(k.shaveAt), lsb(k.stepFade), lsb(k.stepClip), k.stepPad, at(k.stepAt));
    std::fprintf(out, "%s groove at %.0f bpm, %d bars, %d hits: before the knee %+.2f dBFS (%ld samples >= 0 dBFS), after the knee %+.2f dBFS (%ld), "
                      "%llu samples shaped by the knee; independent voices %+.2f dBFS (%ld); steals %u, cuts %u, refused %u\n",
                 k.name.c_str(), k.grooveTempo, kGrooveBars, k.grooveHits, dbfs(k.grooveBefore.peak), k.grooveBefore.fullScale,
                 dbfs(k.grooveAfter.peak), k.grooveAfter.fullScale, (unsigned long long)k.kneeSamples,
                 dbfs(k.grooveStacked.peak), k.grooveStacked.fullScale, k.steals, k.cuts, k.refused);
}

}

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "assets/factory-kits";
    const char* summaryPath = argc > 2 ? argv[2] : nullptr;
    aloop::samplePoolConfigure(256u << 20);
    std::vector<KitResult> results;
    std::printf("re-hits at full velocity for %.0f ms through the real Sampler at %d Hz in %d-frame blocks; peaks in dBFS, rise in dB, steps in 16-bit LSB\n",
                kRollMs, kRate, kBlock);
    std::printf("columns: single-hit peak | sampler peak per re-hit interval | worst rise | samples >= 0 dBFS through the sampler and with independent voices | "
                "independent-voices peak per interval | clip's largest step, largest fade step of the stolen voice, the step a cut would make there | "
                "largest difference from the one-voice-per-key model in LSB; if the new voice ramped in over 48 samples whenever it steals a sounding one: the re-hits' worst rise over one hit, and the most it would take off a re-hit's peak\n");
    for (int index = 0; index < aloop::kFactoryKits; index++) {
        Kit kit;
        const std::string name = aloop::kFactoryKitNames[index];
        const bool loaded = loadKit(root, name, kit);
        expect(loaded, name + ": readKit loads the kit at 48 kHz and it becomes the live bank through offerState and EV_STATE_APPLY");
        if (!loaded) continue;
        std::printf("%s: tempo %.0f bpm, hat choke keys 0x%x, ringing keys 0x%x\n", name.c_str(), kit.tempoBpm, kit.sampler->chokeKeys(), kit.sampler->ringingKeys());
        printPadHeader();
        KitResult k;
        k.name = name;
        KitChecks checks;
        for (int pad = 0; pad < Sampler::NUM_DRUM; pad++) {
            if (kit.clip[pad].empty()) {
                std::printf("%-11s %3d not in the kit\n", name.c_str(), pad);
                continue;
            }
            KitChecks::note(checks.notLive, !kit.sampler->drumLoaded(pad), kit, pad, "not live");
            const PadResult r = measurePad(kit, pad);
            printPad(kit, pad, r);
            foldPad(k, pad, r);
            checkPad(kit, pad, r, checks);
        }
        checks.report(name);
        runGroove(kit, k);
        expect(kit.rendersStillSounding == 0, name + ": every render ends with no voice sounding");
        printKit(stdout, k, false);
        results.push_back(k);
    }
    std::printf("\n");
    for (const KitResult& k : results) printKit(stdout, k, false);
    if (summaryPath) {
        if (FILE* summary = std::fopen(summaryPath, "a")) {
            std::fprintf(summary, "### Factory kits hit again while they still sound\n\n"
                                  "Velocity 127, re-hits every 10, 20, 30, 50, 80, 125 and 250 ms for %.0f ms per pad, through the real Sampler at %d Hz in %d-frame blocks. "
                                  "Peaks in dBFS with the samples at or above 0 dBFS in brackets. The groove is %d bars of every pad with flams, rolls and open hats choked by closed ones, "
                                  "before and after the master soft knee (-3 dBFS). Steals / cuts / refused notes are the sampler's counters over the groove.\n\n",
                         kRollMs, kRate, kBlock, kGrooveBars);
            std::fprintf(summary, "| kit | single hit | re-hits, sampler | re-hits, independent voices | worst rise | sampler against model | re-hits with a ramp-in over a stolen voice | fade step / clip step | groove before knee | after knee | groove, independent voices | steals / cuts / refused |\n"
                                  "|---|---|---|---|---|---|---|---|---|---|---|---|\n");
            for (const KitResult& k : results) printKit(summary, k, true);
            std::fprintf(summary, "\n%s\n\n", failures == 0 ? "Every check passed." : "Some checks FAILED: see the log.");
            std::fclose(summary);
        }
    }
    std::printf("%s: %d failed check(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}

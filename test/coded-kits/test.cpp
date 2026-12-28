#include "coded_drum_machine.h"
#include "coded_kits.h"
#include "storage/performance_store.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <stdlib.h>

using namespace aloop;

namespace {

constexpr int kBlock = 64;
constexpr int kRate = Sampler::SR;
constexpr int kDrumKeys[kCodedDrums] = { 0, 1, 2, 16, 11, 5, 6, 9, 18, 7, 10, 13 };
constexpr int kKickKey = 0, kSnareKey = 2, kClosedKey = 6, kOpenKey = 10, kKickShortKey = 11;

int failures = 0;

void expect(bool held, const std::string &what) {
    std::printf("%s %s\n", held ? "ok    " : "FAIL  ", what.c_str());
    failures += held ? 0 : 1;
}

std::string fault() {
    const char *named = std::getenv("CODED_KITS_FAULT");
    return named ? named : "";
}

class PlantedPlayer final : public CodedPlayer {
public:
    void prepare(unsigned kit) override { m_player->prepare(kit); }
    void hit(const CodedDrum &drum, int strength) override {
        if (fault() == "same-hits") {
            m_player = std::make_unique<CodedKitPlayer>();
            m_player->prepare(drum.kit);
        }
        if (fault() == "late") m_heldBack = 256;
        m_player->hit(drum, fault() == "one-strength" ? kCodedFirmStrength : strength);
    }
    void choke(unsigned drum) override {
        if (fault() != "no-choke") m_player->choke(drum);
    }
    void shape(int semitones, float decay) override { m_player->shape(semitones, decay); }
    bool sounding() const override { return m_player->sounding(); }
    bool working() const override { return m_heldBack > 0 || m_player->working(); }
    void addTo(float *mix, int frames) override {
        const int skipped = std::min(frames, m_heldBack);
        m_heldBack -= skipped;
        m_player->addTo(mix + skipped, frames - skipped);
    }

private:
    std::unique_ptr<CodedKitPlayer> m_player = std::make_unique<CodedKitPlayer>();
    int m_heldBack = 0;
};

struct Rig {
    PlantedPlayer player;
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();

    explicit Rig(const Sampler::Bank &kit) {
        sampler->setCodedPlayer(&player);
        sampler->playBank(kit);
        render(kRate);
    }

    std::vector<float> render(int frames, int key = -1, int strength = 0, int at = 0) {
        std::vector<float> out((size_t)((frames + kBlock - 1) / kBlock * kBlock), 0.0f);
        for (int from = 0; from < (int)out.size(); from += kBlock) {
            Sampler::TimedNote note{ at - from, true, (uint8_t)(Sampler::BASE_NOTE + std::max(key, 0)), (uint8_t)strength };
            const bool due = key >= 0 && at >= from && at < from + kBlock;
            sampler->renderInto(out.data() + from, kBlock, &note, due ? 1 : 0);
        }
        return out;
    }

    void settle() {
        for (int block = 0; block < 4000 && sampler->activeVoices() > 0; block++) render(kBlock);
    }
};

double energy(const std::vector<float> &x, int from = 0, int to = -1) {
    double sum = 0.0;
    for (int i = from; i < (to < 0 ? (int)x.size() : std::min(to, (int)x.size())); i++) sum += (double)x[(size_t)i] * x[(size_t)i];
    return sum;
}

std::vector<float> fromOnset(const std::vector<float> &x) {
    const auto onset = std::find_if(x.begin(), x.end(), [](float v) { return std::fabs(v) > 1e-6f; });
    return std::vector<float>(onset, x.end());
}

int firstDifference(const std::vector<float> &a, const std::vector<float> &b) {
    for (size_t i = 0; i < std::min(a.size(), b.size()); i++)
        if (std::fabs(a[i] - b[i]) > 1e-6f) return (int)i;
    return -1;
}

std::string kitFolder(const std::string &kits, unsigned number) {
    char name[16];
    std::snprintf(name, sizeof name, "kit-%02u", number);
    return kits + "/" + name;
}

std::vector<unsigned> shelfNumbers() {
    std::vector<unsigned> numbers;
    for (unsigned number = kFirstKitNumber; number < kFirstKitNumber + kShelfFamilies * kKitsInAFamily; number++)
        if (coded_drums_has_kit(number)) numbers.push_back(number);
    return numbers;
}

bool anyCodedKit() { return !shelfNumbers().empty(); }

void noCodedKits(CodedKitRenderer &renderer) {
    expect(!anyCodedKit(), "no coded kit is offered");
    for (unsigned number = kFirstKitNumber; number < kFirstKitNumber + kShelfFamilies * kKitsInAFamily; number++) {
        const CodedDrum drum = renderer.drum(number, 0);
        expect(!drum.present(), "kit " + std::to_string(number) + " has no drum from code");
    }
    std::vector<int16_t> out;
    CodedDrum asked;
    asked.kit = 9;
    asked.level = 1.0f;
    expect(!renderer.render(asked, kRate, out) && out.empty(), "the renderer refuses a kit that is not offered");
    std::vector<max_align_t> state((coded_drums_state_size() + sizeof(max_align_t) - 1) / sizeof(max_align_t));
    coded_drums_start(state.data(), 9, 9);
    coded_drums_kit(state.data(), 9);
    coded_drums_hit(state.data(), 0, 127, 1.0f);
    bool silent = true;
    for (int block = 0; block < 16; block++) {
        float mix[CODED_BLOCK] = {};
        coded_drums_render(state.data(), mix);
        for (const float v : mix) silent = silent && v == 0.0f;
    }
    expect(silent, "a coded drum state with no kit stays silent");
    CodedKitPlayer player;
    player.prepare(9);
    player.hit(asked, 127);
    float mix[64] = {};
    player.addTo(mix, 64);
    bool quiet = true;
    for (const float v : mix) quiet = quiet && v == 0.0f;
    expect(quiet, "a coded player with no kit adds silence");
}

bool drumIsSilent(CodedKitRenderer &renderer, unsigned kit, unsigned drum) {
    std::vector<int16_t> out;
    return !renderer.render(renderer.drum(kit, drum), kRate, out) || out.empty();
}

void kitsLoadAndAnswer(const std::string &kits, CodedKitRenderer &renderer) {
    for (const unsigned number : shelfNumbers()) {
        const std::string label = "kit " + std::to_string(number);
        auto bank = std::make_unique<Sampler::Bank>();
        bank->reserve(&samplePool());
        SamplerSound sound;
        const bool read = readKit(kitFolder(kits, number), kRate, *bank, sound, nullptr, &renderer);
        bool all = read;
        for (unsigned d = 0; read && d < kCodedDrums; d++) {
            const Sampler::Clip &clip = bank->drum[kDrumKeys[d]];
            const bool silent = drumIsSilent(renderer, number, d);
            all = all && (silent ? !clip.loaded : clip.loaded && clip.coded.present() && clip.coded.drum == d && clip.coded.kit == number && clip.len > 100);
        }
        expect(all, label + " loads with twelve drums rendered from code");
        if (!all) continue;
        std::printf("      %s level %.3f, drum lengths", label.c_str(), bank->drum[0].coded.level);
        for (unsigned d = 0; d < kCodedDrums; d++) std::printf(" %d", bank->drum[kDrumKeys[d]].len);
        std::printf("\n");
        Rig rig(*bank);
        for (unsigned d = 0; d < kCodedDrums; d++) {
            const int key = kDrumKeys[d];
            const std::string drum = label + " drum " + std::to_string(d);
            if (drumIsSilent(renderer, number, d)) {
                const std::vector<float> struck = rig.render(2 * kRate, key, 127);
                expect(energy(struck) == 0.0, drum + " is an empty slot and stays silent");
                continue;
            }
            rig.settle();
            const std::vector<float> soft = rig.render(2 * kRate, key, 40);
            rig.settle();
            const std::vector<float> firm = rig.render(2 * kRate, key, 127);
            rig.settle();
            const std::vector<float> again = rig.render(2 * kRate, key, 127);
            const double quiet = energy(soft), loud = energy(firm);
            expect(quiet > 0.0 && loud > 2.0 * quiet, drum + " is louder struck harder, by " + std::to_string(10.0 * std::log10(loud / std::max(quiet, 1e-20))) + " dB");
            if (d != 0 && d != 4) expect(firstDifference(fromOnset(firm), fromOnset(again)) >= 0, drum + " differs on the next hit");
        }
    }
}

void judgedLevels(CodedKitRenderer &renderer) {
    const struct { unsigned number; float level; } judged[] = { { 9, 0.585f }, { 10, 0.579f }, { 12, 0.637f } };
    for (const auto &k : judged) {
        if (!coded_drums_has_kit(k.number)) continue;
        const float level = renderer.drum(k.number, 0).level;
        expect(std::fabs(20.0f * std::log10(level / k.level)) < 0.75f,
               "kit " + std::to_string(k.number) + " kick is levelled as the judged recordings were: " + std::to_string(level) + " against " + std::to_string(k.level));
    }
}

double decibelsNear(const std::vector<float> &piece, double hertz, double &found) {
    double most = 0.0;
    for (double f = hertz - 12.0; f <= hertz + 12.0; f += 0.5) {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < piece.size(); i++) {
            const double windowed = piece[i] * (0.5 - 0.5 * std::cos(2.0 * M_PI * (double)i / (double)(piece.size() - 1)));
            const double turn = 2.0 * M_PI * f * (double)i / kRate;
            re += windowed * std::cos(turn);
            im -= windowed * std::sin(turn);
        }
        const double power = re * re + im * im;
        if (power > most) {
            most = power;
            found = f;
        }
    }
    return 10.0 * std::log10(most + 1e-24);
}

std::vector<float> kickFromStart(unsigned kit, bool setDrive) {
    constexpr unsigned kKickDriveControl = 5;
    std::vector<max_align_t> state((coded_drums_state_size() + sizeof(max_align_t) - 1) / sizeof(max_align_t));
    coded_drums_start(state.data(), kit, 9);
    if (setDrive) coded_drums_control(state.data(), 0, kKickDriveControl, 2458);
    else if (fault() == "no-drive") coded_drums_control(state.data(), 0, kKickDriveControl, 0);
    coded_drums_hit(state.data(), 0, 112, 1.0f);
    std::vector<float> kick;
    float block[CODED_BLOCK];
    for (int b = 0; b < kRate / 4 / CODED_BLOCK; b++) {
        coded_drums_render(state.data(), block);
        kick.insert(kick.end(), block, block + CODED_BLOCK);
    }
    return kick;
}

void kickDriveIsApplied(unsigned kit) {
    const std::vector<float> start = kickFromStart(kit, false), set = kickFromStart(kit, true);
    float difference = 0.0f;
    for (size_t i = 0; i < std::min(start.size(), set.size()); i++) difference = std::max(difference, std::fabs(start[i] - set[i]));
    expect(difference == 0.0f, "the kick starts with the judged rig's drive, differing from an explicit 2458 by " + std::to_string(difference));
}

void kickHasTheJudgedHarmonics(unsigned kit) {
    constexpr unsigned kKickDriveControl = 5;
    std::vector<max_align_t> state((coded_drums_state_size() + sizeof(max_align_t) - 1) / sizeof(max_align_t));
    coded_drums_start(state.data(), kit, 9);
    if (fault() == "no-drive") coded_drums_control(state.data(), 0, kKickDriveControl, 0);
    coded_drums_hit(state.data(), 0, 112, 1.0f);
    std::vector<float> kick;
    float block[CODED_BLOCK];
    while ((int)kick.size() < kRate / 4) {
        coded_drums_render(state.data(), block);
        kick.insert(kick.end(), block, block + CODED_BLOCK);
    }
    float peak = 0.0f;
    for (const float v : kick) peak = std::max(peak, std::fabs(v));
    size_t onset = 0;
    while (onset < kick.size() && std::fabs(kick[onset]) <= 0.02f * peak) onset++;
    const size_t from = onset + (size_t)(0.07 * kRate);
    const std::vector<float> piece(kick.begin() + (long)from, kick.begin() + (long)(from + (size_t)(0.06 * kRate)));
    double base = 0.0, loudest = -1e9, ignored = 0.0;
    for (double f = 37.0; f <= 118.0; f += 12.0) {
        double at = f;
        const double level = decibelsNear(piece, f, at);
        if (level > loudest) {
            loudest = level;
            base = at;
        }
    }
    const double third = decibelsNear(piece, 3.0 * base, ignored) - loudest, fifth = decibelsNear(piece, 5.0 * base, ignored) - loudest;
    expect(std::fabs(third + 15.1) < 2.0 && std::fabs(fifth + 28.9) < 3.0,
           "the kick at " + std::to_string(base) + " Hz has the judged rig's 3rd and 5th harmonics: " + std::to_string(third) + " and " + std::to_string(fifth) + " dB against -15.1 and -28.9");
}

void strikeTimingAndChoke(const Sampler::Bank &kit) {
    constexpr int kStrike = 997;
    Rig with(kit), without(kit);
    const std::vector<float> idle = with.render(kRate / 4, kKickKey, 127, kStrike);
    const std::vector<float> silent = without.render(kRate / 4);
    const int heard = firstDifference(idle, silent);
    expect(heard >= kStrike && heard < kStrike + 8, "a strike on a resting kit sounds at once, " + std::to_string(heard - kStrike) + " frames late");
    for (const int offset : { 3, 17, 31, 45, 63 }) {
        Rig a(kit), b(kit);
        a.render(20 * kBlock, kKickKey, 127);
        b.render(20 * kBlock, kKickKey, 127);
        const int at = kBlock + offset;
        const std::vector<float> struck = a.render(kRate / 8, kSnareKey, 127, at), plain = b.render(kRate / 8);
        const int first = firstDifference(struck, plain);
        expect(first >= at && first < at + 32 + 8, "a strike " + std::to_string(offset) + " frames into a block waits " + std::to_string(first - at) + " frames");
    }
    Rig open(kit), closed(kit);
    const int close = kRate / 20;
    open.render(close, kOpenKey, 127);
    closed.render(close, kOpenKey, 127);
    const std::vector<float> ringing = open.render(kRate / 2);
    const std::vector<float> shut = closed.render(kRate / 2, kClosedKey, 1);
    const double left = energy(ringing, kRate / 10), after = energy(shut, kRate / 10);
    expect(left > 0.0 && after < 0.2 * left, "the closed hat stops the open hat, leaving " + std::to_string(after / std::max(left, 1e-20)) + " of it");
}

void sampledStrikeStopsCodedHat(const Sampler::Bank &kit) {
    auto mixed = std::make_unique<Sampler::Bank>();
    mixed->reserve(&samplePool());
    mixed->shareFrom(kit);
    mixed->drum[kClosedKey].coded = CodedDrum{};
    Rig open(*mixed), closed(*mixed);
    const int close = kRate / 20;
    open.render(close, kOpenKey, 127);
    closed.render(close, kOpenKey, 127);
    const std::vector<float> ringing = open.render(kRate / 2);
    const std::vector<float> shut = closed.render(kRate / 2, kClosedKey, 1);
    expect(energy(shut, kRate / 10) < 0.2 * energy(ringing, kRate / 10), "a sampled closed hat stops the coded open hat");
}

void recordingReplacesPad(const Sampler::Bank &kit) {
    Rig rig(kit);
    rig.sampler->pushEvent(Sampler::EV_REC_START, kSnareKey, 0);
    rig.render(kBlock);
    int in[kBlock];
    for (int block = 0; block < 100; block++) {
        for (int i = 0; i < kBlock; i++) in[i] = (i & 8) ? 9000 : -9000;
        rig.sampler->captureBlock(in, kBlock);
    }
    rig.sampler->pushEvent(Sampler::EV_REC_STOP, -1, 0);
    rig.render(kBlock);
    rig.settle();
    auto live = std::make_unique<Sampler::Bank>();
    live->reserve(&samplePool());
    rig.sampler->shareLiveBank(*live);
    expect(live->drum[kSnareKey].loaded && !live->drum[kSnareKey].coded.present() && live->drum[kKickKey].coded.present(), "a recording on a pad takes the code's place there and nowhere else");
    const std::vector<float> struck = rig.render(kRate / 4, kSnareKey, 127);
    expect(energy(struck) > 0.0 && !rig.player.sounding(), "the recorded pad plays the recording");
}

bool finished(PerformanceStore &store, LoopEngine &loops, Sampler &sampler) {
    for (int i = 0; i < 100000 && store.status().running(); i++) {
        store.captureBlock(loops, &sampler, 0.0);
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    return store.state() == PerformanceSave::Done;
}

bool readSaved(const std::string &folder, Sampler::Bank &out, CodedKitRenderer &renderer) {
    std::string text;
    if (!readTextFile(folder + "/sampler/current/kit.json", text)) return false;
    if (fault() == "lost-on-save") {
        for (size_t at = text.find("\"coded\""); at != std::string::npos; at = text.find("\"coded\"")) text.replace(at, 7, "\"gone_\"");
        if (!(std::ofstream(folder + "/sampler/current/kit.json") << text)) return false;
    }
    SharedClips clips(folder + "/" + kClipsFolder);
    SamplerSound sound;
    return readKit(folder + "/sampler/current", kRate, out, sound, &clips, &renderer);
}

void everyShelfKitHasItsOwnPlace(const std::string &kits, const std::string &drive) {
    CodedKitRenderer forTheStore;
    auto loops = std::make_unique<LoopEngine>(&samplePool());
    PerformanceStore store(drive, kRate, { kits }, &forTheStore);
    const std::vector<unsigned> numbers = shelfNumbers();
    for (int i = 0; i < 60000 && !store.shelfKit(kitOfNumber(numbers.back())); i++) {
        store.captureBlock(*loops, nullptr, 0.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int number = kFirstKitNumber; kitOfNumber(number).there(); number++) {
        const ShelfPlace place = kitOfNumber(number);
        const Sampler::Bank *const bank = store.shelfKit(place);
        const std::string label = "place " + std::to_string(number);
        if (!coded_drums_has_kit((unsigned)number)) expect(!bank && !soundShelf().hasKit(place), label + " has no kit and stays dark");
        else expect(bank && soundShelf().hasKit(place) && bank->drum[kKickKey].coded.kit == (unsigned)number, label + " holds the kit of its own number");
    }
    soundShelf().clear();
}

void savedAndLoaded(const std::string &kits, const std::string &drive, unsigned number, CodedKitRenderer &renderer) {
    CodedKitRenderer forTheStore;
    auto loops = std::make_unique<LoopEngine>(&samplePool());
    PerformanceStore store(drive, kRate, { kits }, &forTheStore);
    auto sampler = std::make_unique<Sampler>();
    CodedKitPlayer player;
    sampler->setCodedPlayer(&player);
    const ShelfPlace place = kitOfNumber(number);
    char factory[16];
    std::snprintf(factory, sizeof factory, "kit-%02u", number);
    for (int i = 0; i < 60000 && !store.shelfKit(place); i++) {
        store.captureBlock(*loops, sampler.get(), 0.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const Sampler::Bank *const shelf = store.shelfKit(place);
    expect(shelf != nullptr, "the store reads the coded kit from the shelf");
    if (!shelf) return;
    sampler->playBank(*shelf);
    float out[kBlock] = {};
    sampler->renderInto(out, kBlock);

    auto live = std::make_unique<Sampler::Bank>(), back = std::make_unique<Sampler::Bank>();
    live->reserve(&samplePool());
    back->reserve(&samplePool());
    PerformanceControls controls;
    controls.patterns.resize(kPerformanceButtons + 1);
    for (NotePattern &p : controls.patterns) resetPattern(p);

    expect(store.save(controls) && finished(store, *loops, *sampler), "the untouched coded kit is saved");
    std::vector<SavedPerformance> saved = listPerformances(drive);
    std::string text;
    JsonValue kit;
    const bool named = !saved.empty() && readTextFile(saved.front().folder + "/sampler/current/kit.json", text) && JsonValue::parse(text, kit) && kit["factory"].str == factory;
    expect(named, "it names the shelf kit and keeps no clips of its own");
    if (named) {
        SamplerSound sound;
        const std::string copy = drive + "/" + kPerformancesFolder + "/" + kFactoryCopiesFolder + "/" + factory + "-" + kit["sha256"].str.substr(0, 16);
        expect(readKit(copy, kRate, *back, sound, nullptr, &renderer) && bankDigest(*back) == kit["sha256"].str && back->drum[kKickKey].coded.present(),
               "the drive's own copy of the kit comes back coded, with the same digest");
        removeTree(saved.front().folder);
    }

    live->shareFrom(*shelf);
    live->drum[kKickShortKey].clear();
    live->drum[kSnareKey].coded = CodedDrum{};
    sampler->playBank(*live);
    live->clear();
    for (int i = 0; i < 200; i++) sampler->renderInto(out, kBlock);
    expect(store.save(controls) && finished(store, *loops, *sampler), "a changed coded kit is saved");
    saved = listPerformances(drive);
    const bool read = !saved.empty() && readSaved(saved.front().folder, *back, renderer);
    expect(read, "and read back");
    if (read) {
        bool kept = true;
        for (unsigned d = 0; d < kCodedDrums; d++) {
            const Sampler::Clip &clip = back->drum[kDrumKeys[d]];
            if (kDrumKeys[d] == kKickShortKey || drumIsSilent(renderer, number, d)) kept = kept && !clip.loaded;
            else if (kDrumKeys[d] == kSnareKey) kept = kept && clip.loaded && !clip.coded.present();
            else kept = kept && clip.loaded && clip.coded.present() && clip.coded.kit == number && clip.coded.drum == d && clip.coded.level > 0.0f;
        }
        expect(kept, "every pad comes back as it was: coded, sampled or empty");
    }
    if (!saved.empty()) removeTree(saved.front().folder);
    removeTree(drive + "/" + kPerformancesFolder + "/" + kFactoryCopiesFolder);
    soundShelf().clear();
}

}

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: coded-kits <factory kits folder> <mounted drive>\n");
        return 2;
    }
    const std::string kits = argv[1];
    const std::string drive = argv[2];
    removeTree(drive + "/" + kPerformancesFolder);
    samplePoolConfigure(256u << 20);
    CodedKitRenderer renderer;
    if (!anyCodedKit()) {
        noCodedKits(renderer);
        std::printf("no coded kits\n");
        std::printf("%d checks failed\n", failures);
        return failures ? 1 : 0;
    }
    const std::vector<unsigned> numbers = shelfNumbers();
    const unsigned firstKit = numbers.front();
    kitsLoadAndAnswer(kits, renderer);
    judgedLevels(renderer);
    kickDriveIsApplied(firstKit);
    if (coded_drums_has_kit(9)) kickHasTheJudgedHarmonics(9);
    auto bank = std::make_unique<Sampler::Bank>();
    bank->reserve(&samplePool());
    SamplerSound sound;
    if (readKit(kitFolder(kits, firstKit), kRate, *bank, sound, nullptr, &renderer)) {
        strikeTimingAndChoke(*bank);
        sampledStrikeStopsCodedHat(*bank);
        recordingReplacesPad(*bank);
    }
    everyShelfKitHasItsOwnPlace(kits, drive);
    savedAndLoaded(kits, drive, firstKit, renderer);
    std::printf("%d checks failed\n", failures);
    return failures ? 1 : 0;
}

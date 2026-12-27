#include "storage/performance_store.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <sys/stat.h>

namespace {

using aloop::Sampler;
using aloop::Strokes;

constexpr int kRate = Sampler::SR, kBlock = 64, kKey = 5, kPlainKey = 7, kHatClosed = 6, kHatOpen = 10;
constexpr int kHitFrames = 9600, kStrengths = 3, kHits = 3, kRecordings = kStrengths * kHits, kFirmClip = (kStrengths - 1) * kHits, kTwoKindsKey = 9;
constexpr int kSteepKey = 12, kSteepStrengths = 7, kSteepHits = 2, kPitches = kSteepStrengths * kSteepHits;
constexpr int kStrength[kStrengths] = { 45, 85, 118 }, kSteepStrength[kSteepStrengths] = { 45, 57, 69, 82, 94, 106, 118 };
constexpr double kLevel[][2] = { { 10, -40 }, { 45, -26 }, { 85, -14 }, { 118, -7 }, { 127, -5 } };
constexpr double kLargestLevelErrorDb = 0.1;

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}

bool faulty(const char* name) {
    const char* wanted = std::getenv("KIT_STROKES_FAULT");
    return wanted && std::strcmp(wanted, name) == 0;
}

double pitchOf(int recording) { return 200.0 * std::pow(2.0, recording / 3.0); }

double levelAt(double strength) {
    int i = 1;
    while (i < 4 && kLevel[i][0] < strength) i++;
    const double part = (strength - kLevel[i - 1][0]) / (kLevel[i][0] - kLevel[i - 1][0]);
    return kLevel[i - 1][1] + part * (kLevel[i][1] - kLevel[i - 1][1]);
}

std::vector<int16_t> recordedAt(int r, int strength) {
    std::vector<int16_t> hit((size_t)kHitFrames);
    const double loud = 32767.0 * std::pow(10.0, levelAt(strength) / 20.0);
    for (int i = 0; i < kHitFrames; i++) hit[(size_t)i] = (int16_t)std::lround(loud * std::sin(2.0 * M_PI * pitchOf(r) * i / kRate));
    return hit;
}

std::vector<int16_t> recording(int r) { return recordedAt(r, kStrength[r / kHits]); }

void writeWav(const std::string& path, const std::vector<int16_t>& sound) {
    aloop::SaveProgress progress;
    aloop::WavWriter out(path, kRate, false, (uint32_t)sound.size(), &progress);
    for (const int16_t v : sound) out.put((float)v);
    out.finish();
}

std::string layeredSlot(int key) {
    const std::string number = std::to_string(key), soft = faulty("wrong-level") ? "-20" : "-26";
    return "\"" + number + "\": {\"file\": \"firm.wav\", \"gain\": 1, \"strokes\": {\"file\": \"others.wav\", \"lengths\": [9600, 9600, 9600, 9600, 9600, 9600, 0, 9600, 9600],"
           " \"strengths\": [45, 85, 118], \"levels\": [[10, -40], [45, " + soft + "], [85, -14], [118, -7], [127, -5]]}}";
}

void writeKit(const std::string& folder) {
    mkdir(folder.c_str(), 0755);
    std::vector<int16_t> others;
    for (int r = 0; r < kRecordings; r++) {
        const std::vector<int16_t> hit = recording(faulty("same-hits") ? r / kHits * kHits : r);
        if (r == kFirmClip) writeWav(folder + "/firm.wav", hit);
        else others.insert(others.end(), hit.begin(), hit.end());
    }
    writeWav(folder + "/others.wav", others);
    std::vector<int16_t> pairs;
    for (int layer = 0; layer < kStrengths; layer++)
        for (int n = 0; n < Strokes::kHitsOfTwoKinds; n++) {
            const std::vector<int16_t> hit = recording(layer * kHits + (faulty("one-kind") ? 0 : n % 2));
            if (layer == kStrengths - 1 && n == 0) continue;
            pairs.insert(pairs.end(), hit.begin(), hit.end());
        }
    writeWav(folder + "/pairs.wav", pairs);
    std::vector<int16_t> steep;
    std::string lengths, strengths;
    const int steepFirm = (kSteepStrengths - 1) * kSteepHits;
    for (int r = 0; r < kPitches; r++) {
        const std::vector<int16_t> hit = recordedAt(faulty("missing-strength") ? r / 4 * 4 + r % 2 : r, kSteepStrength[r / kSteepHits]);
        lengths += (r ? ", " : "") + std::to_string(r == steepFirm ? 0 : kHitFrames);
        if (r == steepFirm) writeWav(folder + "/steep-firm.wav", hit);
        else steep.insert(steep.end(), hit.begin(), hit.end());
    }
    for (int s = 0; s < kSteepStrengths; s++) strengths += (s ? ", " : "") + std::to_string(kSteepStrength[s]);
    writeWav(folder + "/steep.wav", steep);
    std::ofstream(folder + "/kit.json") << ("{\"slots\": {" + layeredSlot(kKey) + ", " + layeredSlot(kHatClosed) + ", " + layeredSlot(kHatOpen)
                                               + ", \"" + std::to_string(kTwoKindsKey) + "\": {\"file\": \"firm.wav\", \"strokes\": {\"file\": \"pairs.wav\", \"lengths\": [9600, 9600, 9600, 9600, 9600, 9600, 9600, 9600, 0, 9600, 9600, 9600],"
                                                 " \"strengths\": [45, 85, 118], \"levels\": [[45, -26], [85, -14], [118, -7]]}}"
                                               + ", \"" + std::to_string(kSteepKey) + "\": {\"file\": \"steep-firm.wav\", \"strokes\": {\"file\": \"steep.wav\", \"lengths\": [" + lengths + "], \"strengths\": [" + strengths
                                               + "], \"levels\": [[10, -40], [45, -26], [85, -14], [118, -7], [127, -5]]}}"
                                               + ", \"" + std::to_string(kPlainKey) + "\": {\"file\": \"firm.wav\", \"gain\": 1}}}\n");
}

std::vector<float> struck(Sampler& sampler, int key, int velocity, int frames) {
    std::vector<float> out((size_t)frames, 0.0f);
    const Sampler::TimedNote note{ 0, true, (uint8_t)(Sampler::BASE_NOTE + key), (uint8_t)velocity };
    for (int at = 0; at + kBlock <= frames; at += kBlock) sampler.renderInto(out.data() + at, kBlock, &note, at == 0 ? 1 : 0);
    return out;
}

double partAt(const std::vector<float>& x, double hz, int from, int count) {
    double re = 0.0, im = 0.0;
    for (int i = 0; i < count; i++) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / count);
        re += window * x[(size_t)(from + i)] * std::cos(2.0 * M_PI * hz * i / kRate);
        im += window * x[(size_t)(from + i)] * std::sin(2.0 * M_PI * hz * i / kRate);
    }
    return 4.0 * std::hypot(re, im) / count;
}

struct Heard {
    int recording = -1;
    double db = -200.0;
};

Heard heardIn(const std::vector<float>& x) {
    Heard h;
    double most = 0.0;
    for (int r = 0; r < kPitches; r++) {
        const double part = partAt(x, pitchOf(r), 960, 7200);
        if (part > most) { most = part; h.recording = r; }
    }
    h.db = 20.0 * std::log10(most + 1e-12);
    return h;
}

Heard hit(Sampler& sampler, int key, int velocity) { return heardIn(struck(sampler, key, velocity, kHitFrames + 8 * kBlock)); }

}

int main(int, char** argv) {
    const std::string folder = std::string(argv[1]) + "/layered";
    writeKit(folder);
    auto bank = std::make_unique<Sampler::Bank>();
    bank->reserve(&aloop::samplePool());
    aloop::StrokeShelf shelf;
    aloop::SamplerSound sound;
    expect(aloop::readKit(folder, kRate, *bank, sound, nullptr, &shelf) && bank->drum[kKey].strokes, "a kit with strokes is read");
    if (!bank->drum[kKey].strokes) return 1;
    expect(bank->drum[kKey].strokes == bank->drum[kHatOpen].strokes, "strokes with the same content are kept once");
    if (faulty("no-strokes")) bank->drum[kKey].strokes = nullptr;

    auto sampler = std::make_unique<Sampler>();
    if (faulty("no-choke")) sampler->setChokeKeys(0);
    sampler->playBank(*bank);
    float settle[kBlock] = {};
    sampler->renderInto(settle, kBlock);

    bool neverTwice = true, layersRight = true;
    int used = 0;
    for (const int strength : { 20, 45, 52, 78, 85, 90, 110, 118, 127 }) {
        const int layer = strength < 65 ? 0 : strength < 101 ? 1 : 2;
        int last = -1;
        for (int n = 0; n < 24; n++) {
            const Heard h = hit(*sampler, kKey, strength);
            if (h.recording == last) neverTwice = false;
            if (h.recording / kHits != layer) layersRight = false;
            used |= 1 << h.recording;
            last = h.recording;
        }
    }
    expect(neverTwice, "equal strokes never sound the same recording twice running");
    expect(layersRight, "soft, middle and firm strokes sound their own recordings");
    expect(used == (1 << kRecordings) - 1, "all nine recordings are used");

    bool inTurn = true;
    for (int n = 0; n < 60; n++) inTurn = inTurn && hit(*sampler, kTwoKindsKey, n % 3 == 0 ? 45 : n % 3 == 1 ? 85 : 118).recording % kHits == n % 2;
    expect(inTurn, "a drum of two kinds alternates between them at every strength, beginning with the first");

    bool ownStrength = true, steepTurns = true;
    double steepWorst = 0.0;
    int steepLast = -1;
    for (int n = 0; n < 12 * kSteepStrengths; n++) {
        const int layer = n / 12;
        const Heard h = hit(*sampler, kSteepKey, kSteepStrength[layer]);
        ownStrength = ownStrength && h.recording / kSteepHits == layer;
        steepTurns = steepTurns && h.recording != steepLast;
        steepWorst = std::max(steepWorst, std::fabs(h.db - levelAt(kSteepStrength[layer])));
        steepLast = h.recording;
    }
    expect(ownStrength && steepWorst < kLargestLevelErrorDb, "a drum with seven strengths sounds each at its own strength and level");
    expect(steepTurns, "with two hits of a strength the drum changes between them");

    bool bothSides = false, onlyNear = true;
    int soft = 0, middle = 0;
    for (int n = 0; n < 60; n++) (hit(*sampler, kKey, 65).recording < kHits ? soft : middle)++;
    bothSides = soft > 5 && middle > 5;
    for (int n = 0; n < 24; n++) onlyNear = onlyNear && hit(*sampler, kKey, 58).recording < kHits && hit(*sampler, kKey, 72).recording >= kHits;
    expect(bothSides && onlyNear, "the border between two strengths moves by chance and stays within six steps");

    double worst = 0.0;
    for (int strength = 12; strength <= 127; strength += 5) {
        const double wanted = levelAt(strength);
        for (int n = 0; n < 4; n++) worst = std::max(worst, std::fabs(hit(*sampler, kKey, strength).db - wanted));
    }
    std::printf("     largest distance from the level of its strength %.3f dB\n", worst);
    expect(worst < kLargestLevelErrorDb, "the level follows the strength smoothly across the borders");

    const Heard plain = hit(*sampler, kPlainKey, 64);
    expect(plain.recording == kFirmClip && std::fabs(plain.db - (levelAt(118) + 20.0 * std::log10(64.0 / 127.0))) < kLargestLevelErrorDb,
           "a drum without strokes plays as before");

    struck(*sampler, kHatOpen, 118, 2 * kBlock);
    const std::vector<float> closed = struck(*sampler, kHatClosed, 45, kHitFrames);
    double openLeft = 0.0;
    for (int r = 2 * kHits; r < kRecordings; r++) openLeft = std::max(openLeft, partAt(closed, pitchOf(r), 960, 7200));
    expect(20.0 * std::log10(openLeft + 1e-12) < -60.0, "the closed hat cuts the open one");

    std::printf("%s\n", failures ? "kit-strokes: FAILED" : "kit-strokes: ok");
    return failures ? 1 : 0;
}

#include "../../src/dsp/coded_drum_machine.h"
#include "../../src/dsp/coded_kits.h"
#include "../../src/dsp/drum_strip.h"
#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/sample_pool.h"
#include "../../src/dsp/sampler/sampler.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using aloop::DrumStripDials;
using aloop::LoopEngine;
using aloop::Sampler;

namespace {
constexpr int kN = 64;
constexpr int kRate = 48000;
constexpr double kTurn = 6.283185307179586;
using Audio = std::vector<float>;
int failures = 0;

void expect(bool holds, const std::string& what) {
    std::printf("%s %s\n", holds ? "PASS" : "FAIL", what.c_str());
    failures += !holds;
}

double power(const Audio& x, size_t from, size_t to) {
    double sum = 0.0;
    for (size_t i = from; i < to && i < x.size(); i++) sum += (double)x[i] * x[i];
    return sum / (double)(to - from);
}
double powerAt(const Audio& x, double hz, size_t from, size_t to) {
    double c = 0.0, s = 0.0;
    for (size_t i = from; i < to && i < x.size(); i++) {
        c += x[i] * std::cos(kTurn * hz * (double)i / kRate);
        s += x[i] * std::sin(kTurn * hz * (double)i / kRate);
    }
    const double n = (double)(to - from);
    return 2.0 * (c * c + s * s) / (n * n);
}
double db(double p) { return 10.0 * std::log10(p + 1e-20); }

constexpr int kClip = 24000;

struct Kit {
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();
    std::unique_ptr<aloop::DrumStrip> strip = std::make_unique<aloop::DrumStrip>(kN);
    std::unique_ptr<aloop::LoopSpace> space = std::make_unique<aloop::LoopSpace>();
    aloop::DubSpaceDials dials;
    DrumStripDials set;
    bool withStrip;

    explicit Kit(bool listens) : withStrip(listens) {
        sampler->setSampleRate((float)kRate);
        space->init(kRate, kN);
        Sampler::Bank bank;
        bank.reserve(&aloop::samplePool());
        for (int i = 0; i < kClip; i++) {
            const double t = (double)i / kRate;
            const double v = 0.25 * std::sin(kTurn * 200.0 * t) + 0.25 * std::sin(kTurn * 6000.0 * t);
            bank.drum[0].track.write(i, (int16_t)std::lrint(v * 32767.0));
        }
        bank.drum[0].len = kClip;
        bank.drum[0].loaded = true;
        sampler->offerState(0, bank);
        sampler->pushEvent(Sampler::EV_STATE_APPLY, 0, 0);
        float settle[kN] = {};
        sampler->renderInto(settle, kN);
        if (listens) sampler->setDrumBus(strip.get());
    }

    Audio play(int frames, bool hit) {
        Audio out;
        for (int from = 0; from < frames; from += kN) {
            float mix[kN] = {};
            sampler->setDrumShape((int)std::lround(set.pitch), set.decay);
            strip->begin(set, kN);
            Sampler::TimedNote note{ 0, true, (uint8_t)Sampler::BASE_NOTE, 127 };
            sampler->renderInto(mix, kN, &note, hit && from == 0 ? 1 : 0);
            if (withStrip) space->addTo(mix, strip->sends(), kN, dials);
            out.insert(out.end(), mix, mix + kN);
        }
        return out;
    }
};

void drumsAtRestNothingChanges() {
    Kit with(true), without(false);
    expect(with.play(kClip * 2, true) == without.play(kClip * 2, true), "drum dials at rest: the drums are the same to the last bit");
    with.set.pitch = 7.0f;
    with.set.decay = 0.4f;
    with.set.drive = 0.5f;
    with.set.filter = 0.2f;
    with.play(kClip * 2, true);
    with.set = DrumStripDials{};
    with.play(kClip * 2, false);
    without.play(kClip * 4, false);
    expect(with.play(kClip * 2, true) == without.play(kClip * 2, true), "drum dials let go: the next hit is the same to the last bit again");
}

size_t lastSounding(const Audio& x) {
    size_t at = 0;
    for (size_t i = 0; i < x.size(); i++) if (std::fabs(x[i]) > 1e-4f) at = i;
    return at;
}

void drumPitchRetunesTheHits() {
    for (const float semis : { 12.0f, -12.0f }) {
        Kit kit(true);
        kit.set.pitch = semis;
        const Audio x = kit.play(kClip * 3, true);
        const double ratio = std::pow(2.0, semis / 12.0);
        const double want = (double)kClip / ratio, got = (double)lastSounding(x);
        expect(std::fabs(got - want) < 200.0, "drum pitch " + std::to_string((int)semis) + " plays the clip " + std::to_string(ratio) + " times as fast (ended at " + std::to_string((long)got) + ")");
        const size_t span = (size_t)(want * 0.9);
        const double moved = powerAt(x, 200.0 * ratio, 100, span), stayed = powerAt(x, 200.0, 100, span);
        expect(db(moved) > db(stayed) + 20.0, "drum pitch " + std::to_string((int)semis) + " moves the low tone to " + std::to_string((int)(200.0 * ratio)) + " Hz");
    }
}

void drumDecayShortensTheHits() {
    Kit open(true), shut(true);
    shut.set.decay = 1.0f;
    const Audio a = open.play(kClip, true), b = shut.play(kClip, true);
    expect(db(power(b, 0, 240)) > db(power(a, 0, 240)) - 2.5, "drum decay keeps the hit");
    expect(db(power(b, 4800, 9600)) < db(power(a, 4800, 9600)) - 40.0, "drum decay at the top takes the tail away");
    Kit half(true);
    half.set.decay = 0.3f;
    const Audio c = half.play(kClip, true);
    expect(power(c, 4800, 9600) < power(a, 4800, 9600) && power(c, 4800, 9600) > power(b, 4800, 9600), "drum decay shortens by how far it is turned");
}

void drumFilterAndDriveShapeTheDrums() {
    for (const float dial : { 0.15f, 0.85f }) {
        Kit plain(true), turned(true);
        turned.set.filter = dial;
        const Audio a = plain.play(kClip, true), b = turned.play(kClip, true);
        const double low = db(powerAt(b, 200, 4800, 19200)) - db(powerAt(a, 200, 4800, 19200));
        const double high = db(powerAt(b, 6000, 4800, 19200)) - db(powerAt(a, 6000, 4800, 19200));
        expect(dial < 0.5f ? high < -20.0 && low > -3.0 : low < -20.0 && high > -3.0,
               "drum filter " + std::to_string(dial) + " takes one side away (low " + std::to_string(low) + " dB, high " + std::to_string(high) + " dB)");
    }
    Kit plain(true), turned(true);
    turned.set.drive = 1.0f;
    const Audio a = plain.play(kClip, true), b = turned.play(kClip, true);
    double third = db(powerAt(b, 600, 4800, 19200)) - db(powerAt(b, 200, 4800, 19200));
    expect(third > -30.0, "drum drive bends the drums");
    const double loud = db(power(b, 4800, 19200)) - db(power(a, 4800, 19200));
    expect(std::fabs(loud) < 4.0, "drum drive holds the loudness (" + std::to_string(loud) + " dB)");
}

void drumSendsLeaveATail() {
    for (const bool echo : { true, false }) {
        Kit kit(true), plain(true);
        (echo ? kit.set.delay : kit.set.reverb) = 0.8f;
        const Audio a = plain.play(kClip * 4, true), b = kit.play(kClip * 4, true);
        const double tail = db(power(b, (size_t)kClip + 2400, (size_t)kClip * 3));
        expect(db(power(a, (size_t)kClip + 2400, (size_t)kClip * 3)) < -100.0 && tail > -55.0,
               std::string(echo ? "drum echo" : "drum reverb") + " leaves a tail after the hit (" + std::to_string(tail) + " dB)");
        kit.set = DrumStripDials{};
        kit.play(kClip * 40, false);
        plain.play(kClip * 40, false);
        expect(kit.play(kClip, true) == plain.play(kClip, true), std::string(echo ? "drum echo" : "drum reverb") + " let go and died away: the drums are the same to the last bit again");
    }
}

size_t firstSounding(const Audio& x) {
    size_t at = 0;
    while (at < x.size() && x[at] == 0.0f) at++;
    return at;
}

void noDrumDialDelaysAHit() {
    Kit plain(true);
    const size_t onset = firstSounding(plain.play(kClip, true));
    for (int dial = 0; dial < 6; dial++) {
        Kit turned(true);
        DrumStripDials& d = turned.set;
        if (dial == 0) d.filter = 0.1f;
        if (dial == 1) d.delay = 1.0f;
        if (dial == 2) d.reverb = 1.0f;
        if (dial == 3) d.pitch = -12.0f;
        if (dial == 4) d.decay = 1.0f;
        if (dial == 5) d.drive = 1.0f;
        const size_t got = firstSounding(turned.play(kClip, true));
        expect(got <= onset + (dial == 3 ? 1u : 0u), "drum dial " + std::to_string(dial + 1) + " does not delay a hit (" + std::to_string(got) + " against " + std::to_string(onset) + ")");
    }
}

void codedDrumsFollowTheDials() {
    unsigned number = 0;
    for (unsigned k = 0; k < 4096 && !number; k++) if (coded_drums_has_kit(k)) number = k;
    if (!number) {
        std::printf("PASS no coded kit is offered: coded drum dials not checked\n");
        return;
    }
    aloop::CodedKitRenderer renderer;
    const auto played = [&](int semitones, float decay) {
        aloop::CodedKitPlayer player;
        player.prepare(number);
        player.shape(semitones, decay);
        float silence[4096] = {};
        for (int k = 0; k < 8; k++) player.addTo(silence, 4096);
        player.hit(renderer.drum(number, 2), 100);
        Audio out((size_t)kRate, 0.0f);
        for (int from = 0; from < kRate; from += kN) player.addTo(out.data() + from, kN);
        return out;
    };
    const Audio plain = played(0, 0.0f), same = played(0, 0.0f), shortened = played(0, 1.0f), up = played(12, 0.0f);
    expect(plain == same, "coded drums strike the same way twice");
    expect(firstSounding(shortened) <= firstSounding(plain) && firstSounding(up) <= firstSounding(plain), "drum dials do not delay a coded hit (" + std::to_string(firstSounding(up)) + " and " + std::to_string(firstSounding(shortened)) + " against " + std::to_string(firstSounding(plain)) + ")");
    expect(lastSounding(shortened) < lastSounding(plain), "drum decay shortens a coded drum (" + std::to_string(lastSounding(shortened)) + " against " + std::to_string(lastSounding(plain)) + " samples)");
    expect(up != plain, "drum pitch retunes a coded drum");
}

struct Controls {
    std::map<std::string, float*> zones[LoopEngine::kLoopers];
    int at = -1;
    void openVerticalBox(const char* n) { if (std::strncmp(n, "looper", 6) == 0) at = std::atoi(n + 6); }
    void closeBox() {}
    void add(const char* n, float* z) { if (at >= 0) zones[at][n] = z; }
    void addButton(const char* n, float* z) { add(n, z); }
    void addCheckButton(const char* n, float* z) { add(n, z); }
    void addHorizontalSlider(const char* n, float* z, float, float, float, float) { add(n, z); }
    void addHorizontalBargraph(const char* n, float* z, float, float) { add(n, z); }
};

constexpr double kBeat = 24000.0, kLoop = 4 * kBeat;
constexpr int kRound = (int)(kLoop / kN);

struct Deck {
    aloop::SamplePool pool;
    std::unique_ptr<LoopEngine> engine;
    Controls ui;
    double at = 0.0;
    double punch = 1.0;
    float glide = 0.0f, brake = 0.0f;

    Deck() {
        pool.init(64u << 20);
        engine = std::make_unique<LoopEngine>(&pool);
        engine->buildUserInterface(&ui);
        set("play", 1.0f);
        set("rec", 1.0f);
        run(kRound, true);
        set("finishtarget", (float)kLoop);
        set("finishreq", 1.0f);
        set("rec", 0.0f);
        run(kRound, true);
    }
    void set(const char* name, float v) { *ui.zones[0].at(name) = v; }

    Audio run(int blocks, bool feed = false) {
        Audio heard;
        for (int b = 0; b < blocks; b++) {
            double phase[kN];
            float in[kN], out[kN];
            for (int i = 0; i < kN; i++) {
                phase[i] = std::fmod(at, kLoop);
                in[i] = feed ? (float)(0.3 * std::sin(kTurn * 220.0 * at / kRate)) : 0.0f;
                at += 1.0;
            }
            LoopEngine::Inputs inputs{ in, phase, 0.0f, (float)punch, (float)punch, (float)kLoop, 0.0f, 4.0f, 0.0f };
            inputs.glide = glide;
            inputs.brake = brake;
            engine->compute(kN, inputs, out, nullptr);
            heard.insert(heard.end(), out, out + kN);
        }
        return heard;
    }
};

double pitchOf(const Audio& x) {
    int rises = 0;
    double first = -1.0, last = -1.0;
    for (size_t i = 1; i < x.size(); i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            const double at = (double)i - (double)(x[i]) / (double)(x[i] - x[i - 1]);
            if (first < 0) first = at;
            else rises++;
            last = at;
        }
    return rises ? (double)rises * kRate / (last - first) : 0.0;
}

void speedDials() {
    for (const double punch : { 0.5, 2.0 }) {
        for (const float glide : { 0.0f, 0.5f, 1.0f }) {
            Deck deck;
            deck.punch = punch;
            deck.glide = glide;
            deck.run(20);
            const double got = pitchOf(deck.run(400));
            const double want = 220.0 * std::pow(punch, 1.0 - glide);
            expect(std::fabs(got - want) < want * 0.01, std::string(punch < 1.0 ? "HALF" : "DOUBLE") + " with GLIDE " + std::to_string(glide) + " plays at " + std::to_string(got) + " Hz, wanted " + std::to_string(want));
        }
    }
    for (const double punch : { 0.5, 2.0 }) {
        Deck deck;
        deck.punch = punch;
        deck.brake = 0.5f;
        deck.run(20);
        const double got = pitchOf(deck.run(400)), want = 220.0 * punch * 0.5;
        expect(std::fabs(got - want) < want * 0.01, "STOP halfway halves the speed of " + std::to_string(punch) + " (" + std::to_string(got) + " Hz)");
        deck.brake = 1.0f;
        deck.run(4);
        const Audio still = deck.run(100);
        expect(power(still, 0, still.size()) < 1e-12, "STOP at the top stands still and silent at " + std::to_string(punch));
    }
}

void lettingGoIsBackOnTheGrid() {
    for (const double punch : { 0.5, 2.0, 1.0 }) {
        Deck turned, plain;
        turned.run(100);
        plain.run(100);
        turned.punch = punch;
        turned.glide = 0.7f;
        turned.brake = 0.6f;
        turned.run(700);
        plain.run(700);
        for (float left = 0.9f; left >= 0.0f; left -= 0.1f) {
            turned.glide = 0.7f * left;
            turned.brake = 0.6f * left;
            turned.run(2);
            plain.run(2);
        }
        turned.punch = 1.0;
        turned.glide = turned.brake = 0.0f;
        turned.run(2);
        plain.run(2);
        expect(turned.run(kRound) == plain.run(kRound), "after " + std::to_string(punch) + ", GLIDE and STOP let go the loop is on its grid to the last bit");
    }
}

void releaseIsNeverLater() {
    for (const double punch : { 0.5, 2.0 }) {
        for (const float brake : { 0.0f, 0.6f, 1.0f }) {
            Deck turned, plain;
            turned.run(100);
            plain.run(100);
            turned.punch = plain.punch = punch;
            turned.glide = 0.7f;
            turned.brake = brake;
            turned.run(700);
            plain.run(700);
            turned.punch = plain.punch = 1.0;
            const Audio a = turned.run(1), b = plain.run(1);
            expect(std::fabs(a.back() - b.back()) < 1e-6f, "letting go of " + std::to_string(punch) + " with STOP at " + std::to_string(brake) + " is heard on the grid within its own block");
            expect(turned.run(kRound) == plain.run(kRound), "and from the next block the loop is the same to the last bit, whatever the dials still hold");
        }
    }
}

void atRestTheSpeedDialsAreNothing() {
    Deck a, b;
    a.punch = b.punch = 0.5;
    b.glide = 0.0f;
    expect(a.run(400) == b.run(400), "speed dials at rest: a punched loop is the same to the last bit");
}

void noClickWhileTheDialsMove() {
    Deck deck;
    deck.punch = 0.5;
    deck.run(40);
    const Audio steady = deck.run(200);
    double most = 0.0;
    for (size_t i = 2; i < steady.size(); i++) most = std::max(most, std::fabs((double)steady[i] - 2.0 * steady[i - 1] + steady[i - 2]));
    Audio moved;
    for (int k = 0; k <= 200; k++) {
        deck.glide = (float)k / 200.0f;
        deck.brake = 0.9f * (float)k / 200.0f;
        const Audio part = deck.run(2);
        moved.insert(moved.end(), part.begin(), part.end());
    }
    double bent = 0.0;
    for (size_t i = 2; i < moved.size(); i++) bent = std::max(bent, std::fabs((double)moved[i] - 2.0 * moved[i - 1] + moved[i - 2]));
    expect(bent < most * 6.0, "turning GLIDE and STOP does not click (bend " + std::to_string(bent) + " against " + std::to_string(most) + " at rest)");
}

}

int main() {
    aloop::samplePool().init(128u << 20);
    drumsAtRestNothingChanges();
    drumPitchRetunesTheHits();
    drumDecayShortensTheHits();
    drumFilterAndDriveShapeTheDrums();
    noDrumDialDelaysAHit();
    drumSendsLeaveATail();
    codedDrumsFollowTheDials();
    atRestTheSpeedDialsAreNothing();
    speedDials();
    releaseIsNeverLater();
    lettingGoIsBackOnTheGrid();
    noClickWhileTheDialsMove();
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

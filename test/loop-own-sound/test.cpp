#include "../../src/dsp/loop_engine.h"
#include "../../src/dsp/loop_space.h"
#include "../../src/dsp/sample_pool.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using aloop::LoopEngine;
using aloop::LoopStrip;
using aloop::LoopValue;

namespace {
constexpr int kN = 64;
constexpr double kBeat = 24000.0, kLoop = 4 * kBeat, kTurn = 6.283185307179586;
using Audio = std::vector<float>;
int failures = 0;

void expect(bool holds, const std::string& what) {
    std::printf("%s %s\n", holds ? "PASS" : "FAIL", what.c_str());
    failures += !holds;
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

using Tone = std::function<float(double)>;
float tone(double t, double hz) { return (float)(0.3 * std::sin(kTurn * hz * t / 48000.0)); }
Tone sine(double hz) { return [hz](double t) { return tone(t, hz); }; }

struct Desk {
    aloop::SamplePool pool;
    std::unique_ptr<LoopEngine> engine;
    Controls ui;
    LoopStrip strip;
    aloop::LoopSends sends{ kN };
    aloop::LoopSpace space;
    aloop::DubSpaceDials dials;
    bool withStrip;
    double length;
    double at = 0.0;
    float clearAll = 0.0f;
    double speed = 1.0;

    explicit Desk(const Tone& material, bool listensToTheStrip = true, double samples = kLoop) : withStrip(listensToTheStrip), length(samples) {
        pool.init(64u << 20);
        engine = std::make_unique<LoopEngine>(&pool);
        engine->buildUserInterface(&ui);
        space.init(48000, kN);
        set("play", 1.0f);
        set("rec", 1.0f);
        run((int)(length / kN), material);
        set("finishtarget", (float)length);
        set("finishreq", 1.0f);
        set("rec", 0.0f);
        run((int)std::ceil(length / kN), material);
    }
    void set(const char* name, float v) { *ui.zones[0].at(name) = v; }

    Audio run(int blocks, const Tone& material = [](double) { return 0.0f; }, const std::function<void(int)>& before = [](int) {}, Audio* wet = nullptr) {
        Audio heard;
        for (int b = 0; b < blocks; b++) {
            before(b);
            double phase[kN];
            float in[kN], out[kN];
            for (int i = 0; i < kN; i++) {
                phase[i] = std::fmod(at, length);
                in[i] = material(at);
                at += speed;
            }
            LoopEngine::Inputs inputs{ in, phase, clearAll, (float)speed, (float)speed, (float)length, 0.0f, 4.0f, 0.0f, nullptr, withStrip ? &strip : nullptr, withStrip ? &sends : nullptr };
            engine->compute(kN, inputs, out, nullptr);
            heard.insert(heard.end(), out, out + kN);
            if (!wet) continue;
            float only[kN] = {};
            space.addTo(only, sends, kN, dials);
            wet->insert(wet->end(), only, only + kN);
        }
        return heard;
    }
};

double db(double power) { return 10.0 * std::log10(power + 1e-20); }
double power(const Audio& x, size_t from = 0, size_t to = 0) {
    if (to == 0) to = x.size();
    double sum = 0.0;
    for (size_t i = from; i < to; i++) sum += (double)x[i] * x[i];
    return sum / (double)(to - from);
}
double powerAt(const Audio& x, double hz) {
    double c = 0.0, s = 0.0;
    for (size_t i = 0; i < x.size(); i++) {
        c += x[i] * std::cos(kTurn * hz * (double)i / 48000.0);
        s += x[i] * std::sin(kTurn * hz * (double)i / 48000.0);
    }
    return 2.0 * (c * c + s * s) / ((double)x.size() * (double)x.size());
}
double bend(const Audio& x) {
    double most = 0.0;
    for (size_t i = 2; i < x.size(); i++) most = std::max(most, std::fabs((double)x[i] - 2.0 * x[i - 1] + x[i - 2]));
    return most;
}
constexpr int kRound = (int)(kLoop / kN);

void atRestNothingChanges() {
    const Tone mix = [](double t) { return tone(t, 110) + tone(t, 1000); };
    Desk with(mix), without(mix, false);
    expect(with.run(kRound * 2) == without.run(kRound * 2), "a loop at rest is the same to the last bit");
    for (const LoopValue v : { LoopValue::Filter, LoopValue::Pitch, LoopValue::Decay, LoopValue::Drive, LoopValue::Start, LoopValue::Delay, LoopValue::Reverb }) {
        with.strip.set(0, v, 0.7f);
        with.run(400);
        without.run(400);
        with.strip.set(0, v, aloop::kLoopValueRests[(size_t)v]);
        with.run(400);
        without.run(400);
        expect(with.run(kRound) == without.run(kRound), std::string(aloop::kLoopValueNames[(int)v]) + " back at rest is the same to the last bit again");
    }
}

void everyPassOfAPitchedLoopSoundsAlike() {
    constexpr double kOdd = 194901.0, kNote = 523.25;
    double loudness = 1.0;
    double rise = 960.0;
    const Tone soft = [&loudness, &rise](double t) {
        const double since = std::fmod(t, kOdd / 2) - 7000.0;
        if (since < 0.0) return 0.0f;
        return (float)(loudness * 0.04 * std::min(1.0, since / rise) * std::exp(-since / 12000.0)) * (tone(t, kNote) + tone(t, kNote * 1.0047) + 0.3f * tone(t, kNote * 2.996));
    };
    const Tone struck = [](double t) {
        const double since = std::fmod(t, kOdd / 2) - 7000.0;
        return since < 0.0 ? 0.0f : (float)std::exp(-since / 9000.0) * (tone(since, 2000) + tone(since, 310));
    };
    const Tone held = [](double t) { return 0.5f * (tone(t, 220) + tone(t, 331)); };
    const struct { const char* name; Tone of; double hz; } materials[] = { { "soft notes", soft, kNote }, { "struck notes", struck, 310 }, { "a held chord", held, 220 } };
    for (const auto& [level, onset] : { std::pair{ 1.0, 960.0 }, std::pair{ 3.0, 960.0 }, std::pair{ 8.0, 960.0 }, std::pair{ 1.0, 96.0 }, std::pair{ 4.0, 96.0 }, std::pair{ 5.0, 96.0 } }) {
        loudness = level;
        rise = onset;
        for (const auto& m : materials) {
            if ((level != 1.0 || onset != 960.0) && m.hz != kNote) continue;
            for (const float dial : { 1.0f, 0.75f, 0.25f }) {
                Desk d(m.of, true, kOdd);
                d.strip.set(0, LoopValue::Pitch, dial);
                const Audio x = d.run((int)(14 * kOdd / kN) + 1);
                const double hz = m.hz * aloop::LoopReader::ratioOf(dial);
                double worst = 0.0;
                for (const double place : { 9000.0, 15000.0, 107000.0, 113000.0 }) {
                    double least = 1.0e9, most = -1.0e9;
                    for (int pass = 2; pass < 13; pass++) {
                        const size_t from = (size_t)(pass * kOdd + place);
                        const double level = db(powerAt(Audio(x.begin() + from, x.begin() + from + 9600), hz) + 1.0e-12);
                        least = std::min(least, level);
                        most = std::max(most, level);
                    }
                    worst = std::max(worst, most - least);
                }
                expect(worst < 0.3, std::string("pitched ") + m.name + " sound the same on every pass, dial " + std::to_string(dial) + " level " + std::to_string(level) + " rising over " + std::to_string((int)onset) + " samples" +", apart by " + std::to_string(worst) + " dB");
            }
        }
    }
}

void aPitchSwitchedOnATimerSoundsAlikeOnEveryPass() {
    constexpr double kOdd = 194901.0, kNote = 523.25, kUp = 81840.0, kDown = 159840.0;
    for (const double level : { 0.5, 1.0, 2.0, 4.0, 8.0 }) {
        const Tone notes = [level](double t) {
            const double since = std::fmod(t, kOdd / 2) - 31200.0;
            if (since < 0.0) return 0.0f;
            return (float)(level * 0.04 * std::min(1.0, since / 480.0) * std::exp(-since / 4000.0)) * (tone(t, kNote) + tone(t, kNote * 1.0047) + 0.3f * tone(t, kNote * 2.996));
        };
        Desk d(notes, true, kOdd);
        double nextTick = 0.0;
        unsigned seed = 1;
        const Audio x = d.run((int)(15 * kOdd / kN) + 1, [](double) { return 0.0f; }, [&](int) {
            if (d.at < nextTick) return;
            seed = seed * 1103515245u + 12345u;
            nextTick = d.at + 480.0 + (double)((seed >> 16) % 96u);
            const double place = std::fmod(d.at, kOdd);
            d.strip.set(0, LoopValue::Pitch, place > kUp && place < kDown ? 1.0f : 0.5f);
        });
        const double start = std::ceil(2 * kOdd / kOdd) * kOdd - std::fmod(d.at - (double)x.size(), kOdd);
        double least = 1.0e9, most = -1.0e9;
        for (int pass = 0; pass < 11; pass++) {
            const size_t from = (size_t)(start + pass * kOdd + kOdd / 2 + 31200.0 + 1920.0);
            const double heard = db(powerAt(Audio(x.begin() + from, x.begin() + from + 9600), 2 * kNote) + 1.0e-12);
            least = std::min(least, heard);
            most = std::max(most, heard);
        }
        expect(most - least < 0.3, "a note an octave up by a timer's switch sounds the same on every pass, level " + std::to_string(level) + ", apart by " + std::to_string(most - least) + " dB");
    }
}

void filterTakesOneSideAway() {
    for (const float dial : { 0.2f, 0.8f }) {
        Desk d([](double t) { return tone(t, 60) + tone(t, 6000); });
        d.strip.set(0, LoopValue::Filter, dial);
        d.run(200);
        const Audio x = d.run(kRound);
        const double low = db(powerAt(x, 60) / 0.045), high = db(powerAt(x, 6000) / 0.045);
        std::printf("     filter %.1f: 60 Hz %+.1f dB, 6 kHz %+.1f dB\n", (double)dial, low, high);
        expect(dial < 0.5f ? low > -1.5 && high < -40.0 : low < -20.0 && high > -1.5, "the filter takes one side away and leaves the other");
    }
}

void startMovesTheMaterialNotTheClock() {
    const Tone mix = [](double t) { return tone(t, 110) * (float)(0.2 + std::fmod(t, kLoop) / kLoop); };
    Desk moved(mix), plain(mix);
    moved.strip.set(0, LoopValue::Start, 4.0f / 15.0f);
    moved.run(kRound);
    plain.run(kRound);
    expect(moved.engine->readPosition(0) == plain.engine->readPosition(0), "START leaves the loop's own place alone");
    plain.run((int)(kBeat / kN));
    const Audio a = moved.run(kRound / 2), b = plain.run(kRound / 2);
    double apart = 0.0;
    for (size_t i = 0; i < a.size(); i++) apart += ((double)a[i] - b[i]) * ((double)a[i] - b[i]);
    std::printf("     START by four sixteenths against the loop one beat on: %.0f dB\n", db(apart / (double)a.size() / power(b)));
    expect(db(apart / (double)a.size() / power(b)) < -100.0, "START begins the loop a beat further in");
}

void pitchMovesTheToneOnly() {
    for (const int semitones : { -12, -5, 3, 7, 12 }) {
        const double hz = 220.0, wanted = hz * std::exp2(semitones / 12.0);
        Desk d(sine(hz));
        d.strip.set(0, LoopValue::Pitch, 0.5f + (float)semitones / 24.0f);
        d.run(100);
        const Audio x = d.run(kRound);
        const double share = powerAt(x, wanted) / power(x), rough = bend(x) / (0.3 * std::pow(kTurn * wanted / 48000.0, 2));
        std::printf("     pitch %+d: %.1f %% of the power at %.1f Hz, level %+.1f dB, sharpest bend %.1f times a sine's\n", semitones, 100.0 * share, wanted, db(power(x) / 0.045), rough);
        expect(share > 0.8, "the tone sits where the dial says");
        expect(std::fabs(db(power(x) / 0.045)) < 1.0 && rough < 4.0, "as loud as before, without clicks");
    }
}

void pitchKeepsEveryStrokeOnTime() {
    constexpr int kStroke = 6000, kStrokes = (int)(kLoop / kStroke);
    const Tone strokes = [](double t) {
        const double since = std::fmod(t, kStroke);
        const bool loud = (int)(t / kStroke) % 4 == 0;
        return (float)((loud ? 1.0 : 0.3) * std::exp(-since / (loud ? 1200.0 : 500.0)) * std::sin(kTurn * 3000.0 * since / 48000.0)) * 0.5f;
    };
    for (const int semitones : { -12, -5, 3, 7, 12 }) {
        Desk d(strokes);
        d.strip.set(0, LoopValue::Pitch, 0.5f + (float)semitones / 24.0f);
        d.run(kRound);
        const Audio x = d.run(kRound);
        double worst = 0.0;
        int heard = 0;
        for (int s = 1; s < kStrokes; s++) {
            const double most = s % 4 == 0 ? 0.5 : 0.15;
            for (int i = s * kStroke - kStroke / 2; i < s * kStroke + kStroke / 2; i++) {
                double before = 0.0;
                for (int k = 24; k <= 240; k++) before = std::max(before, std::fabs((double)x[(size_t)(i - k)]));
                if (std::fabs(x[(size_t)i]) < 0.5 * most || before > 0.3 * most) continue;
                heard++;
                worst = std::max(worst, std::fabs((double)(i - s * kStroke)));
                if (std::fabs((double)(i - s * kStroke)) > 24.0) std::printf("     stroke %d %+d frames\n", s, i - s * kStroke);
                i += 240;
            }
        }
        std::printf("     pitch %+d: %d strokes of %d, at most %.2f ms off\n", semitones, heard, kStrokes - 1, worst / 48.0);
        expect(heard == kStrokes - 1 && worst < 48.0, "every stroke sounds once and on time");
    }
}

void decayShortensHitsAndKeepsAttacks() {
    const Tone hits = [](double t) {
        const double since = std::fmod(t, kBeat);
        return (float)(std::exp(-since / 9600.0)) * tone(since, 200);
    };
    Desk plain(hits), shorter(hits);
    shorter.strip.set(0, LoopValue::Decay, 0.15f);
    plain.run(kRound);
    shorter.run(kRound);
    const Audio a = plain.run(kRound), b = shorter.run(kRound);
    double attack = 0.0, tail = 0.0;
    for (int beat = 0; beat < 4; beat++) {
        const size_t from = (size_t)(beat * kBeat);
        attack += db(power(b, from, from + 480) / power(a, from, from + 480)) / 4.0;
        tail += db(power(b, from + 9600, from + 14400) / power(a, from + 9600, from + 14400)) / 4.0;
    }
    std::printf("     decay 0.15: first 10 ms %+.1f dB, from 200 to 300 ms %+.1f dB\n", attack, tail);
    expect(attack > -2.0 && tail < -15.0, "DECAY keeps the attack and takes the tail");
}

void driveBendsAtTheSameLoudness() {
    const auto third = [](const Audio& x) { return db(powerAt(x, 300) / powerAt(x, 100)); };
    for (const float dial : { 0.3f, 0.6f, 1.0f }) {
        Desk d(sine(100)), quiet(sine(100));
        quiet.set("vol", 0.2f);
        quiet.run(40);
        const Audio turned = d.run(kRound / 4, sine(0), [&](int) { d.strip.set(0, LoopValue::Drive, dial); });
        quiet.strip.set(0, LoopValue::Drive, dial);
        d.run(kRound);
        quiet.run(kRound + kRound / 4);
        const Audio x = d.run(kRound), y = quiet.run(kRound);
        double most = 0.0;
        for (size_t from = 0; from + 960 <= turned.size(); from += 480) most = std::max(most, power(turned, from, from + 960));
        std::printf("     drive %.1f: third harmonic %.0f dB, level %+.2f dB, while turning at most %+.1f dB; quiet loop: %.0f dB\n", (double)dial, third(x), db(power(x) / 0.045), db(most / 0.045), third(y));
        expect(std::fabs(db(power(x) / 0.045)) < 0.3 && db(most / 0.045) < 1.0, "DRIVE keeps the loudness, also while it is turned");
        expect(std::fabs(third(x) - third(y)) < 1.0, "a quiet loop is driven like a loud one");
    }
}

void sendsReachTheirOwnRoom() {
    Desk d([](double t) { return std::fmod(t, kLoop) < 2400.0 ? tone(t, 400) : 0.0f; });
    d.dials.time = 0.25f;
    Audio wet;
    const Audio dry = d.run(kRound, sine(0), [](int) {}, &wet);
    expect(power(wet) == 0.0 && d.space.resting(), "without a send the loops' room rests");
    d.strip.set(0, LoopValue::Delay, 0.6f);
    wet.clear();
    const Audio still = d.run(kRound, sine(0), [](int) {}, &wet);
    expect(still == dry, "a send leaves the loop itself as it is");
    expect(power(wet, 13000, 14000) > 1.0e-4 && power(wet, 6000, 11000) < 1.0e-8, "the echo comes after its time");
    d.strip.set(0, LoopValue::Delay, 0.0f);
    d.strip.set(0, LoopValue::Reverb, 0.6f);
    d.run(kRound * 8, sine(0), [](int) {}, &wet);
    wet.clear();
    d.run(kRound, sine(0), [](int) {}, &wet);
    expect(power(wet, 6000, 9000) > 1.0e-8, "the room rings on after the sound");
    d.strip.set(0, LoopValue::Reverb, 0.0f);
    d.run(kRound * 12, sine(0), [](int) {}, &wet);
    expect(d.space.resting(), "with the sends closed the loops' room comes to rest");
}

void nothingClicks() {
    for (int v = 1; v < aloop::kLoopValues; v++) {
        for (const bool jumps : { false, true }) {
            Desk d(sine(100));
            const Audio x = d.run(kRound * 2, sine(0), [&](int b) {
                const float turned = 0.5f + 0.5f * (float)std::sin(b * 0.02), jumped = b / 60 % 2 ? 0.9f : 0.1f;
                d.strip.set(0, (LoopValue)v, jumps ? jumped : turned);
            });
            const double most = bend(x) / 0.3;
            std::printf("     %s %s: sharpest bend %.4f\n", aloop::kLoopValueNames[v], jumps ? "jumping" : "turning", most);
            expect(most < (v == (int)LoopValue::Start || v == (int)LoopValue::Pitch ? 0.01 : 0.02), std::string(aloop::kLoopValueNames[v]) + " does not click");
        }
    }
    Desk d(sine(100));
    for (int v = 1; v < aloop::kLoopValues; v++) d.strip.set(0, (LoopValue)v, 0.7f);
    Audio x = d.run(kRound + 137);
    d.clearAll = 1.0f;
    const Audio gone = d.run(40);
    x.insert(x.end(), gone.begin(), gone.end());
    std::printf("     CLEAR ALL: sharpest bend %.4f, left after 20 ms %.0f dB, before it %.4f\n", bend(x) / 0.3, db(power(gone, 1000, 2000)), bend(Audio(x.begin(), x.end() - 40 * kN)) / 0.3);
    expect(bend(x) < 0.3 * 0.02 && power(gone, 1000, 2000) == 0.0, "CLEAR ALL with every dial turned is quiet and does not click");
}

void clearedWhileItsDialsGoBack() {
    const struct { LoopValue dial; float at; } turned[] = { { LoopValue::Decay, 0.1f }, { LoopValue::Filter, 0.1f }, { LoopValue::Drive, 1.0f }, { LoopValue::Delay, 0.8f } };
    for (const auto& t : turned) {
        const auto name = std::string(aloop::kLoopValueNames[(int)t.dial]);
        Desk d([](double at) { return tone(at, 220) + tone(at, 5000); });
        d.strip.set(0, t.dial, t.at);
        d.run(kRound + kRound / 2);
        const Audio before = d.run(16);
        d.strip.set(0, t.dial, aloop::kLoopValueRests[(size_t)t.dial]);
        d.clearAll = 1.0f;
        const Audio after = d.run(1);
        double loudest = 0.0;
        for (size_t from = 0; from + kN <= after.size(); from += kN) loudest = std::max(loudest, power(after, from, from + kN));
        double was = 0.0;
        for (size_t from = 0; from + kN <= before.size(); from += kN) was = std::max(was, power(before, from, from + kN));
        std::printf("     %s emptied with CLEAR ALL: the fade starts %+.1f dB against the loop before it\n", name.c_str(), db(loudest) - db(was));
        expect(db(loudest) - db(was) < 1.0, name + " stays as it was while the loop fades out");
    }
}

void halfSpeedAndTheTopOfTheLoop() {
    Desk d(sine(100));
    d.strip.set(0, LoopValue::Pitch, 0.5f + 7.0f / 24.0f);
    d.strip.set(0, LoopValue::Start, 0.4f);
    d.speed = 0.5;
    const Audio x = d.run(kRound * 4);
    std::printf("     half speed: sharpest bend %.4f\n", bend(x) / 0.3);
    expect(bend(x) / 0.3 < 0.01 && db(power(x, x.size() / 2) / 0.045) > -1.5, "START and PITCH hold at half speed and over the top");
}
}

int main() {
    atRestNothingChanges();
    everyPassOfAPitchedLoopSoundsAlike();
    aPitchSwitchedOnATimerSoundsAlikeOnEveryPass();
    filterTakesOneSideAway();
    startMovesTheMaterialNotTheClock();
    pitchMovesTheToneOnly();
    pitchKeepsEveryStrokeOnTime();
    decayShortensHitsAndKeepsAttacks();
    driveBendsAtTheSameLoudness();
    sendsReachTheirOwnRoom();
    nothingClicks();
    clearedWhileItsDialsGoBack();
    halfSpeedAndTheTopOfTheLoop();
    std::printf("loop-own-sound: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}

#include "counters.h"
#include "self_test.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

using namespace aloop;

namespace {
int failures = 0;
std::string planted;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}

struct Bench {
    SelfTest test;
    SelfTestFacts now;
    std::vector<int> lights, beats;
    int beatsLetGo = 0;
    bool silent = false;
    double soundRunsAt = 1.0;

    Bench() {
        now.poolLocked = now.linkRuns = now.drumsLoaded = now.controllerIsThere = now.controllerHasTheFullGrid = true;
        now.poolChunks = now.poolFreeChunks = 100;
        now.linkPeers = 1;
    }
    void pass(unsigned ms) {
        for (unsigned t = 0; t < ms; t += 10) {
            now.nowMs += 10;
            now.rawMicros += 10000;
            now.samplesPlayed += (uint64_t)(480 * soundRunsAt);
            test.poll(now, [&](int note, uint8_t colour) { if (note == 7) lights.push_back(colour); },
                [&](int note, bool down) { if (down) beats.push_back(note); else beatsLetGo++; now.outPeak = down && !silent ? 0.2f : 0.0f; });
        }
    }
    bool says(const std::string& words) const { return test.says().find(words) != std::string::npos; }
    bool found(const char* part, const char* result, const std::string& words = "") const { return says(std::string("{\"name\":\"") + part + "\",\"result\":\"" + result + "\",\"found\":\"" + words); }
    bool press(uint8_t channel, uint8_t note) { return test.takes({ kNoteOn, channel, note, 100 }); }
    bool letGo(uint8_t channel, uint8_t note) { return test.takes({ kNoteOff, channel, note, 0 }); }
    void touch(uint8_t channel, uint8_t note) { press(channel, note); pass(20); letGo(channel, note); pass(20); }
    void toTheLights() { test.askToStart(); pass(5100); }
    void toThePads() { toTheLights(); pass(2500); test.answer(true); pass(20); }
    void everyPad(int but = -1) { for (int n = 0; n < 40; n++) if (n != but) touch(0, (uint8_t)n); }
    void theRest() {
        for (const int n : { 64, 65, 66, 67, 68, 69, 70, 71, 81, 82, 83, 84, 85, 86, 91, 93, 98 }) touch(0, (uint8_t)n);
        for (int n = 48; n < 73; n++) touch(1, (uint8_t)n);
        for (int k = 0; k < 8; k++) { test.takes({ kControlChange, 0, (uint8_t)(48 + k), 64 }); pass(20); }
    }
    void hear(bool yes) { pass(3000); test.answer(yes); pass(20); }
};

void aWholeTestIsGood() {
    Bench b;
    b.pass(1000);
    check(!b.test.runs() && b.says("\"state\":\"idle\"") && !b.press(0, 5) && b.lights.empty(), "nobody asked: nothing is taken, lit or played");
    b.toTheLights();
    check(b.test.ownsTheLights() && b.says("\"state\":\"asks\"") && b.found("clock", "good") && b.found("memory", "good") && b.found("link", "good"), "clock, memory and Link are found good by themselves");
    b.pass(2500);
    check(b.lights.size() >= 3 && b.lights[0] == 1 && b.lights[1] == 3 && b.lights[2] == 5, "every light turns green, red and yellow");
    b.test.answer(true);
    b.pass(20);
    check(!b.test.ownsTheLights() && b.test.gaveTheLightsBack() && !b.test.gaveTheLightsBack(), "the lights are given back once");
    b.everyPad();
    check(b.found("pads", "good", "40 of 40"), "every pad answered");
    b.theRest();
    check(b.found("buttons", "good", "17 of 17") && b.found("keys", "good", "25 of 25") && b.found("knobs", "good", "8 of 8"), "every button, key and knob answered");
    b.hear(true);
    check(b.beats.size() == 4 && b.beatsLetGo == 4 && b.found("sound", "good") && b.says("\"state\":\"done\"") && !b.test.runs(), "four beats play, are let go and are heard, and the test ends");
    check(!b.press(0, 5), "after the end the pads play again");
}

void whatIsBrokenIsFound() {
    {
        Bench b;
        b.soundRunsAt = planted == "clock" ? 1.0 : 44100.0 / 48000.0;
        b.toTheLights();
        check(b.found("clock", "bad"), "sound that runs too slow is found");
    }
    {
        Bench b;
        b.now.poolLocked = false;
        b.toTheLights();
        check(b.found("memory", "bad"), "loops that are not held in memory are found");
    }
    {
        Bench b;
        b.toThePads();
        b.everyPad(planted == "pad" ? -1 : 13);
        b.pass(10100);
        check(b.found("pads", "bad", "39 of 40 answered: missing row 4 pad 6"), "a dead pad is found and named");
    }
    {
        Bench b;
        b.toThePads();
        b.press(0, 13);
        b.pass(10100);
        check(b.found("pads", "bad", "0 of 40 answered, 1 never let go"), "a pad that never lets go is found");
    }
    {
        Bench b;
        b.silent = planted != "sound";
        b.toThePads();
        b.everyPad();
        b.theRest();
        b.hear(true);
        check(b.found("sound", "bad", "the output stayed silent"), "an output without sound is found, whatever is answered");
    }
}

void itNeverStandsInTheWay() {
    {
        Bench b;
        b.now.somethingPlays = true;
        b.test.askToStart();
        b.pass(100);
        check(!b.test.runs() && b.found("clock", "not tested", "loops are there") && b.lights.empty() && b.beats.empty(), "while loops are there it does not begin");
    }
    {
        Bench b;
        b.toTheLights();
        check(!b.press(0, 5) && !b.test.runs(), "a pad pressed while no touch is asked for plays, and ends the test");
    }
    {
        Bench b;
        b.toThePads();
        check(b.press(0, 5) && !b.press(1, 60) && !b.test.runs(), "a key pressed while pads are asked for plays, and ends the test");
    }
    {
        Bench b;
        b.toTheLights();
        b.pass(SelfTest::kAnswerWithinMs + 4 * SelfTest::kTouchWithinMs + SelfTest::kAnswerWithinMs + 5000);
        check(!b.test.runs() && b.found("lights", "not tested") && b.found("pads", "not tested") && b.found("sound", "not tested") && b.beats.size() == 4 && b.beatsLetGo == 4, "left alone it ends by itself and calls nothing good");
    }
    {
        Bench b;
        b.toThePads();
        b.test.askToStop();
        b.pass(20);
        check(!b.test.runs() && b.found("pads", "not tested", "stopped"), "it can be stopped");
    }
}

void itNeverStartsByItself() {
    Bench b;
    for (int minute = 0; minute < 60; minute++) {
        b.touch(0, (uint8_t)(minute % 40));
        b.touch(1, 60);
        b.test.answer(minute % 2);
        b.test.askToStop();
        b.pass(60000);
        if (b.test.runs()) break;
    }
    check(!b.test.runs() && b.says("\"state\":\"idle\"") && b.lights.empty() && b.beats.empty(), "an hour of touches, answers and stops never starts it");
}

void theCountersKeepTheirNames() {
    const std::string said = countersSay({});
    std::string names;
    for (size_t at = 0; (at = said.find("\"name\":\"", at)) != std::string::npos;) {
        at += 8;
        names += said.substr(at, said.find('"', at) - at) + ";";
    }
    check(names == "missed blocks;lost samples;blocks that took too long;longest block;longest block;latest start of a block;loops without room;takes that began after the press;dropped notes;late synth blocks;clock pulses held up;lost blocks of a recording;samples over full level;slowest answer to a press;", "the counters keep the names the bench reads");
}

void theCountersAreWhole() {
    CounterFacts f;
    f.missedBlocks = 3;
    f.blockMicros = 1333;
    f.longestBlockMicros = 900;
    const std::string said = countersSay(f);
    check(said.rfind("{\"counters\":[{\"name\":\"missed blocks\",\"value\":3,\"unit\":\"\",\"limit\":0,\"since\":\"start\"},", 0) == 0 && said.substr(said.size() - 3) == "}]}", "missed blocks stand first, with their limit");
    check(said.find("{\"name\":\"longest block\",\"value\":900,\"unit\":\"us\",\"limit\":1333,\"since\":\"start\"}") != std::string::npos && said.find("\"limit\":null") != std::string::npos, "a time has the block as its limit, and what has no limit says so");
}
}

int main(int argc, char** argv) {
    planted = argc > 1 ? argv[1] : "";
    aWholeTestIsGood();
    whatIsBrokenIsFound();
    itNeverStandsInTheWay();
    itNeverStartsByItself();
    theCountersKeepTheirNames();
    theCountersAreWhole();
    std::printf("self-test: %s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}

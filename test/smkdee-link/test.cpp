#include "controller_registry.h"
#include "own_sequencer_guard.h"
#include "smk_dee_link.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace aloop;

namespace {

int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    g_failures++;
    std::printf("FAIL %s\n", what.c_str());
}

std::string hex(const uint8_t* bytes, size_t n) {
    std::string text;
    char one[4];
    for (size_t i = 0; i < n; i++) {
        std::snprintf(one, sizeof one, i ? " %02X" : "%02X", bytes[i]);
        text += one;
    }
    return text;
}

std::vector<uint8_t> bytesOf(std::istringstream& in) {
    std::vector<uint8_t> bytes;
    for (std::string word; in >> word;) bytes.push_back((uint8_t)std::stoi(word, nullptr, 16));
    return bytes;
}

struct Replay {
    static constexpr unsigned kSession = 149;
    const ControllerProfile& profile = *[] {
        for (const auto& p : kProfiles) if (p.hasItsOwnSynthMode) return &p;
        return (const ControllerProfile*)nullptr;
    }();
    SmkDeeLink link;
    OwnSequencerGuard guard{ profile };
    int64_t now = 1000000;
    unsigned sessions = kSession;
    int page = kSmkDeePerform;
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    std::vector<std::string> sent;

    void hear(const std::vector<uint8_t>& frame) {
        if (!link.receive(frame.data(), frame.size(), now, sessions)) return;
        sessions = kSession + 1;
        if (link.open()) guard.keyboardTells(link.controlsAreOurs());
        else guard.keyboardLeavesForItsSynth();
    }
    void serve() {
        if (link.wentSilent(now)) {
            link.end();
            guard.keyboardStopsTelling();
        }
        link.sendWhatChanged(smkDeeColours(page, shadow, valid, false), 4096, [&](const uint8_t* m, size_t n) { sent.push_back(hex(m, n)); });
    }
    bool takes(const std::vector<uint8_t>& m) {
        bool taken = false;
        guard.take({ (uint8_t)(m[0] & 0xF0), (uint8_t)(m[0] & 15), m[1], m[2] }, now, [] {}, [&](const MidiMsg&, int64_t) { taken = true; });
        return taken;
    }
};

void replay(const char* path, bool record, bool wrongExpectation) {
    std::ifstream file(path);
    check(file.good(), "the recording opens");
    Replay r;
    size_t matched = 0;
    int lines = 0;
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        std::string kind;
        in >> kind;
        if (kind == "d") {
            const std::string expected = line.substr(2);
            if (record) continue;
            check(matched < r.sent.size() && r.sent[matched] == (wrongExpectation && matched == 1 ? "F7" : expected), "sent " + expected + ", got " + (matched < r.sent.size() ? r.sent[matched] : "nothing"));
            matched++;
            lines++;
            continue;
        }
        if (!record && kind.size() == 1 && kind != "#") {
            check(matched == r.sent.size(), "nothing else was sent before: " + line);
            matched = r.sent.size();
        }
        if (record) std::cout << line << "\n";
        if (kind == "u") {
            r.hear(bytesOf(in));
            r.serve();
        } else if (kind == "s") {
            std::string what;
            int a = 0, b = 0;
            in >> what >> a >> b;
            if (what == "page") r.page = a;
            if (what == "light") {
                r.shadow[a] = (uint8_t)b;
                r.valid[a] = true;
            }
            r.serve();
        } else if (kind == "t") {
            int64_t ms = 0;
            in >> ms;
            r.now += ms * 1000;
            r.serve();
        } else if (kind == "y" || kind == "n") {
            check(r.takes(bytesOf(in)) == (kind == "y"), line);
        } else if (kind == "x") {
            r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
            r.guard.keyboardStopsTelling();
        }
        if (record) for (; matched < r.sent.size(); matched++) std::cout << "d " << r.sent[matched] << "\n";
    }
    if (!record) check(lines > 20 && matched == r.sent.size(), "every message was compared");
}

void aStockKeyboardGetsNothing() {
    Replay r;
    r.shadow[kApcBtnShift] = 1;
    r.valid[kApcBtnShift] = true;
    for (int step = 0; step < 200; step++) {
        r.now += 50000;
        r.takes({ (uint8_t)(step & 1 ? 0x99 : 0xB0), (uint8_t)(20 + step % 16), 64 });
        r.serve();
    }
    r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
    check(r.sent.empty(), "a stock SMK-dee is sent nothing");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 1, 0, 0, 0, 0xF7 });
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 0, 0, 0, 0, 0xF7 });
    r.serve();
    check(r.sent.empty(), "nor is a keyboard that is no SMK-dee");
}

void aFullRadioLosesNoColour() {
    Replay r;
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 0, 0xF7 });
    const SmkDeeColours colours = smkDeeColours(r.page, r.shadow, r.valid, false);
    int turns = 0, frames = 0;
    while (!r.link.sendWhatChanged(colours, turns % 3 ? 0 : SmkDeeLink::kLargestFrame, [&](const uint8_t* m, size_t n) { check(n <= SmkDeeLink::kLargestFrame && m[n - 1] == 0xF7, "a whole frame"); frames++; }) && turns < 100) turns++;
    check(frames == 9, "a crowded radio still gets the greeting and all eight frames, one at a time");
}

void everyFunctionHasAColour() {
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    for (int page = kSmkDeePerform; page < kSmkDeePageEnd; page++) {
        for (const PadColour& c : smkDeeColours(page, shadow, valid, false)) check(c.red + c.green + c.blue > 0 && c.red < 64 && c.green < 64 && c.blue < 64, "every pad is lit");
        for (int other = kSmkDeePerform; other < page; other++) check(!(smkDeePageColour(page) == smkDeePageColour(other)), "the SHIFT pad tells the pages apart");
    }
    const uint8_t states[] = { kLedOff, kLedGreen, kLedGreenBlink, kLedRed, kLedRedBlink, kLedYellow, kLedYellowBlink };
    std::fill(std::begin(valid), std::end(valid), true);
    std::vector<PadColour> seen;
    for (const uint8_t state : states) {
        shadow[apcLooper(0)] = state;
        const PadColour c = smkDeeColours(1, shadow, valid, false)[8];
        for (const PadColour& before : seen) check(!(before == c), "every loop state has its own colour");
        seen.push_back(c);
    }
}

void onlyALoneTapTurnsThePage() {
    LoneTap tap;
    tap.pressed(true, 0);
    check(tap.released(true, 100000), "a tap on SHIFT turns the page");
    tap.pressed(true, 0);
    check(!tap.released(true, 900000), "holding it does not");
    tap.pressed(true, 0);
    tap.pressed(false, 50000);
    check(!tap.released(false, 80000) && !tap.released(true, 100000), "nor does SHIFT with another pad");
}

void controlsComeBackWithoutAJump() {
    ControllerSurface s(*[] { for (const auto& p : kProfiles) if (p.hasItsOwnSynthMode) return &p; return (const ControllerProfile*)nullptr; }());
    MidiMsg out[ControllerSurface::kMaxOut];
    s.map({ kControlChange, 0, 73, 10 }, out);
    s.map({ kControlChange, 0, 20, 30 }, out);
    s.turnPage();
    s.map({ kControlChange, 0, 73, 12 }, out);
    check(s.page() == 2, "a small move of fader 4 keeps the page the pad chose");
    s.controlsMovedElsewhere();
    check(s.map({ kControlChange, 0, 20, 90 }, out) == 0, "a dial that was turned for the SMK does not jump");
    check(s.map({ kControlChange, 0, 20, 92 }, out) == 1 && out[0].d2 == kDialTurnCentre + 2, "and turns on from there");
    s.map({ kControlChange, 0, 73, 120 }, out);
    check(s.page() == 2, "fader 4 coming back is only a place");
    s.map({ kControlChange, 0, 73, 60 }, out);
    s.map({ kControlChange, 0, 73, 10 }, out);
    check(s.page() == 1, "moved across, it picks the page again");
}

}

int main(int argc, char** argv) {
    const std::string option = argc > 2 ? argv[2] : "";
    if (argc < 2) return 2;
    replay(argv[1], option == "--record", option == "--wrong-expectation");
    if (option == "--record") return g_failures ? 1 : 0;
    aStockKeyboardGetsNothing();
    aFullRadioLosesNoColour();
    everyFunctionHasAColour();
    onlyALoneTapTurnsThePage();
    controlsComeBackWithoutAJump();
    std::printf(g_failures ? "%d failed\n" : "ok   SMK-dee pad colours, sides and pick-up\n", g_failures);
    return g_failures ? 1 : 0;
}

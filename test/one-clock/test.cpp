#include "../../src/control/clock_routing.h"
#include "../../src/control/controller_registry.h"
#include "../../src/control/keyboard_screen.h"
#include "../../src/control/own_sequencer_guard.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace aloop;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

struct Card { const char* id; const char* name; const char* usbId; };

class Sounds {
public:
    explicit Sounds(const std::vector<Card>& cards) {
        char made[] = "/tmp/one-clock-XXXXXX";
        root = mkdtemp(made);
        std::ofstream list(root + "/cards");
        std::ofstream devices(root + "/devices");
        for (size_t k = 0; k < cards.size(); k++) {
            const std::string dir = root + "/card" + std::to_string(k);
            std::filesystem::create_directory(dir);
            char line[256];
            std::snprintf(line, sizeof line, "%2d [%-15s]: %s\n                      %s\n", (int)k, cards[k].id, cards[k].name, cards[k].name);
            list << line;
            std::snprintf(line, sizeof line, "%3d: [%2d- 0]: raw midi\n", 8 + (int)k, (int)k);
            devices << line;
            std::ofstream(dir + "/id") << cards[k].id << "\n";
            std::ofstream(dir + "/usbid") << cards[k].usbId << "\n";
            std::ofstream(dir + "/midi0") << cards[k].name << "\n\nType: Legacy\nOutput 0\n  Tx bytes     : 0\nInput 0\n  Rx bytes     : 0\n";
        }
    }
    ~Sounds() { std::filesystem::remove_all(root); }
    std::vector<ClockPort> clockPorts(int surface) const {
        return clockOutputPorts(clockOutputCards(cardIndexNamed("KO2", root), surface, 8, [this](int card) { return cardIsKnownControllerIn(root, card); }, root), root);
    }
    std::string root;
};

constexpr Card kApc{ "Key25", "USB-Audio - APC Key 25", "09e8:0027" };
constexpr Card kKo{ "KO2", "USB-Audio - KO2 Audio Interface", "2367:0102" };
constexpr Card kSmk{ "FM1", "USB-Audio - Melodee FM-1", "1209:0001" };

int portsOf(const std::vector<ClockPort>& ports, int card) {
    return (int)std::count_if(ports.begin(), ports.end(), [card](const ClockPort& p) { return p.card == card; });
}

void theKoHasOneClockHoweverTheyArePluggedIn() {
    std::vector<int> order{ 0, 1, 2 };
    const Card cards[] = { kApc, kKo, kSmk };
    bool one = true, neverTheKeyboard = true, neverRead = true;
    do {
        std::vector<Card> plugged;
        for (int k : order) plugged.push_back(cards[k]);
        const Sounds s(plugged);
        const int ko = cardIndexNamed("KO2", s.root);
        for (int surface = -1; surface < 3; surface++) {
            const auto ports = s.clockPorts(surface);
            one = one && portsOf(ports, ko) == 1;
            for (int card = 0; card < 3; card++) neverTheKeyboard = neverTheKeyboard && (card == ko || portsOf(ports, card) == 0);
        }
        const auto read = controlCardsToBind("KO2", s.root);
        neverRead = neverRead && read.size() == 2 && std::find(read.begin(), read.end(), ko) == read.end();
    } while (std::next_permutation(order.begin(), order.end()));
    check(one, "APC, KO and SMK-37 in any order, whichever leads: the KO gets our clock on one port");
    check(neverTheKeyboard, "the SMK-37 and the APC are never sent the KO's clock, so nothing comes out of the jack a second time");
    check(neverRead, "the KO is never read as a controller, what it echoes presses nothing");
}

bool screenSaysKoHasClock(bool has) {
    KeyboardScreen screen;
    KeyboardView view;
    view.flags = KeyboardView::kTempoValid | (has ? KeyboardView::kKoHasOurClock : 0);
    view.bpm = 120.0;
    int said = -1;
    for (int64_t at = 1000000; at < 3000000 && said < 0; at += 10000)
        screen.serve(view, false, at, 1000, [&](const uint8_t* bytes, size_t) { if (bytes[5] == 0x10) said = bytes[6]; });
    return said >= 0 && (said & 16) != 0;
}

struct Keyboard {
    OwnSequencerGuard guard{ bleProfileFor("SMK-dee") };
    int64_t now = 1000000;
    size_t passes(uint8_t type, int channel, int d1, int d2) {
        size_t heard = 0;
        guard.take(MidiMsg{ type, (uint8_t)channel, (uint8_t)d1, (uint8_t)d2 }, now += 1000, [] {}, [&](const MidiMsg&, int64_t) { heard++; });
        return heard;
    }
};

void theKosNotesFromTheJackTouchNoLoop() {
    Keyboard k;
    k.passes(kControlChange, 0, TwoModeKeyboard::kFirstKnobCc, 64);
    k.guard.tempoByte(kTransportStart, k.now += 1000);
    size_t through = 0;
    for (int channel = 0; channel < TwoModeKeyboard::kFirstChannelOnlyKeysUse; channel++) {
        if (channel == TwoModeKeyboard::kPadsChannel) continue;
        for (int note = 0; note < 128; note++) through += k.passes(kNoteOn, channel, note, 100) + k.passes(kNoteOff, channel, note, 0);
    }
    check(through == 0, "while its patterns play the KO, their notes on every other channel stay out");
    check(k.passes(kNoteOn, TwoModeKeyboard::kPadsChannel, 36, 100) == 1 && k.passes(kNoteOn, TwoModeKeyboard::kFirstChannelOnlyKeysUse, 60, 100) == 1, "its loop pads and our keys still play beside them");
    for (uint8_t b : { kClockPulse, kTransportStop }) k.guard.tempoByte(b, k.now += 1000);
    check(k.passes(kNoteOn, TwoModeKeyboard::kPadsChannel, 38, 100) == 1, "its start, clock and stop take nothing from the pads");
}
}

int main() {
    theKoHasOneClockHoweverTheyArePluggedIn();
    check(screenSaysKoHasClock(true) && !screenSaysKoHasClock(false), "the SMK-37 is told whether the KO has our clock, so its jack stays silent then");
    theKosNotesFromTheJackTouchNoLoop();
    return failures ? 1 : 0;
}

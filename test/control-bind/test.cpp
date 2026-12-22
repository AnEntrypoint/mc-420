#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "../../src/control/controller_registry.h"

static void put(const std::string& path, const std::string& text) {
    std::ofstream f(path);
    f << text;
}

struct Card {
    int index;
    std::string cardsEntry;
    std::string usbId;
};

static std::string makeRoot(const std::string& root, const std::vector<Card>& cards, const std::string& devices) {
    mkdir(root.c_str(), 0755);
    std::string entries;
    for (const Card& c : cards) {
        entries += c.cardsEntry;
        const std::string dir = root + "/card" + std::to_string(c.index);
        mkdir(dir.c_str(), 0755);
        if (!c.usbId.empty()) put(dir + "/usbid", c.usbId + "\n");
    }
    put(root + "/cards", entries);
    put(root + "/devices", devices);
    return root;
}

static std::string show(const std::vector<int>& v) {
    if (v.empty()) return "none";
    std::string s;
    for (int c : v) s += (s.empty() ? "" : ",") + std::to_string(c);
    return s;
}

static int failures = 0;
static void expect(const char* what, const std::string& got, const std::string& want) {
    bool ok = got == want;
    printf("%s %s: got %s want %s\n", ok ? "ok  " : "FAIL", what, got.c_str(), want.c_str());
    if (!ok) failures++;
}

static const char* kKo = "EP-40";
static const Card kCodec{ 0, " 0 [Codec          ]: H3_Audio_Codec - H3 Audio Codec\n                      H3 Audio Codec\n", "" };
static const Card kEp40{ 1, " 1 [EP40           ]: USB-Audio - EP-40\n                      teenage engineering EP-40 at usb-1c1c400.usb-1, full speed\n", "2367:0028" };
static const Card kApc{ 2, " 2 [APCKey25       ]: USB-MIDI - APC Key 25\n                      Akai APC Key 25 at usb-1c1c400.usb-2, full speed\n", "09e8:0027" };
static const Card kApcIdOnly{ 2, " 2 [APCKey25       ]: USB-MIDI - Akai\n                      Akai Professional at usb-1c1c400.usb-2, full speed\n", "" };
static const Card kApcMini{ 3, " 3 [APCmini        ]: USB-MIDI - APC mini\n                      Akai APC mini at usb-1c1c400.usb-3, full speed\n", "09e8:0028" };
static const Card kPisound{ 3, " 3 [pisound        ]: pisound - pisound\n                      pisound\n", "" };
static const Card kCable{ 4, " 4 [CH345          ]: USB-Audio - USB2.0-MIDI\n                      QinHeng USB2.0-MIDI at usb-1c1c400.usb-4, full speed\n", "1a86:752d" };
static const Card kVirMidi{ 5, " 5 [VirMIDI        ]: VirMIDI - VirMIDI\n                      Virtual MIDI Card 1\n", "" };
static const Card kDrumMachine{ 6, " 6 [TR8S           ]: USB-Audio - TR-8S\n                      Roland TR-8S at usb-1c1c400.usb-5, high speed\n", "0582:0213" };

static std::string rawMidi(std::vector<int> cards) {
    std::string text = "  0: [ 0]   : control\n 16: [ 0- 0]: digital audio playback\n";
    for (int c : cards) text += " 40: [ " + std::to_string(c) + "- 0]: raw midi\n";
    return text;
}

int main() {
    char tmpl[] = "/tmp/control-bind-XXXXXX";
    std::string base = mkdtemp(tmpl);

    std::string board = makeRoot(base + "/board", { kCodec, kEp40 }, rawMidi({ 1 }));
    expect("the board as it is (EP-40 only): the clock receiver is never bound", show(aloop::controlCardsToBind(kKo, board)), "none");
    expect("the EP-40 raw port is listed", show(aloop::rawMidiCards(board)), "1");
    expect("even with no clock receiver configured the EP-40 has no profile", show(aloop::controlCardsToBind("", board)), "none");

    std::string beside = makeRoot(base + "/beside", { kCodec, kEp40, kApc }, rawMidi({ 1, 2 }));
    expect("an APC Key 25 beside the EP-40: only the APC is bound", show(aloop::controlCardsToBind(kKo, beside)), "2");

    std::string noMidi = makeRoot(base + "/no-midi", { kCodec, kEp40, kApc }, rawMidi({}));
    expect("an APC Key 25 with no rawmidi port is not bound", show(aloop::controlCardsToBind(kKo, noMidi)), "none");

    std::string byId = makeRoot(base + "/by-id", { kApcIdOnly }, rawMidi({ 2 }));
    expect("an APC Key 25 named only by its card id is bound", show(aloop::controlCardsToBind(kKo, byId)), "2");

    std::string mini = makeRoot(base + "/mini", { kCodec, kEp40, kApcMini }, rawMidi({ 1, 3 }));
    expect("an APC mini binds by its USB id beside the EP-40", show(aloop::controlCardsToBind(kKo, mini)), "3");
    expect("the APC mini is a known controller, not a MIDI interface", std::to_string(aloop::cardIsKnownControllerIn(mini, 3)) + std::to_string(aloop::cardIsMidiInterfaceIn(mini, 3)), "10");

    std::string din = makeRoot(base + "/din", { kCodec, kEp40, kApc, kPisound, kCable, kVirMidi, kDrumMachine }, rawMidi({ 1, 2, 3, 4, 5, 6, 6 }));
    expect("Pisound, a USB MIDI cable and a virtual port bind as MIDI interfaces; the KO and a drum machine do not", show(aloop::controlCardsToBind(kKo, din)), "2,3,4,5");
    expect("a MIDI interface is not a known controller, so it keeps receiving clock", std::to_string(aloop::cardIsKnownControllerIn(din, 3)) + std::to_string(aloop::cardIsMidiInterfaceIn(din, 3)), "01");
    expect("a drum machine is neither", std::to_string(aloop::cardIsKnownControllerIn(din, 6)) + std::to_string(aloop::cardIsMidiInterfaceIn(din, 6)), "00");
    const aloop::ControllerProfile* found[aloop::kMaxProfilesPerCard] = {};
    const size_t n = aloop::profilesForCard(4, found, aloop::kMaxProfilesPerCard, din);
    expect("a MIDI interface reads with the DIN keyboard profile", n == 1 ? found[0]->name : "none", aloop::midiInterfaceProfile().name);

    std::string empty = makeRoot(base + "/empty", {}, "");
    expect("no sound-card files at all: nothing is bound", show(aloop::controlCardsToBind(kKo, empty)), "none");

    std::string rm = "rm -rf " + base;
    if (system(rm.c_str()) != 0) return 2;
    printf(failures ? "control-bind: FAIL\n" : "control-bind: PASS\n");
    return failures ? 1 : 0;
}

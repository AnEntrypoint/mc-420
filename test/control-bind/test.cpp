#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "../../src/control/control_bind.h"

static void put(const std::string& path, const std::string& text) {
    std::ofstream f(path);
    f << text;
}

static std::string makeRoot(const std::string& root, const std::string& cards, const std::string& devices) {
    mkdir(root.c_str(), 0755);
    put(root + "/cards", cards);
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

static const char* kEp40 = " 1 [EP40           ]: USB-Audio - EP-40\n                      teenage engineering EP-40 at usb-1c1c400.usb-1, full speed\n";
static const char* kCodec = " 0 [Codec          ]: H3_Audio_Codec - H3 Audio Codec\n                      H3 Audio Codec\n";
static const char* kApc = " 2 [APCKey25        ]: USB-MIDI - APC Key 25\n                      Akai APC Key 25 at usb-1c1c400.usb-2, full speed\n";
static const char* kApcIdOnly = " 2 [APCKey25        ]: USB-MIDI - Akai\n                      Akai Professional at usb-1c1c400.usb-2, full speed\n";
static const char* kApcMini = " 3 [APCmini         ]: USB-MIDI - APC mini\n                      Akai APC mini at usb-1c1c400.usb-3, full speed\n";

static const char* kDevBoard = "  0: [ 0]   : control\n 16: [ 0- 0]: digital audio playback\n 24: [ 0- 0]: digital audio capture\n 32: [ 1]   : control\n 40: [ 1- 0]: raw midi\n 48: [ 1- 0]: digital audio playback\n 56: [ 1- 0]: digital audio capture\n";
static const char* kDevBoardApc = "  0: [ 0]   : control\n 16: [ 0- 0]: digital audio playback\n 24: [ 0- 0]: digital audio capture\n 32: [ 1]   : control\n 40: [ 1- 0]: raw midi\n 48: [ 1- 0]: digital audio playback\n 56: [ 1- 0]: digital audio capture\n 64: [ 2]   : control\n 72: [ 2- 0]: raw midi\n";
static const char* kDevNoMidi = "  0: [ 0]   : control\n 16: [ 0- 0]: digital audio playback\n 24: [ 0- 0]: digital audio capture\n 32: [ 1]   : control\n 48: [ 1- 0]: digital audio playback\n 56: [ 1- 0]: digital audio capture\n 64: [ 2]   : control\n 72: [ 2- 0]: digital audio playback\n";
static const char* kDevApcMini = "  0: [ 0]   : control\n 24: [ 0- 0]: digital audio capture\n 40: [ 1- 0]: raw midi\n 64: [ 2]   : control\n 72: [ 2- 0]: raw midi\n 80: [ 3]   : control\n 88: [ 3- 0]: raw midi\n";

int main() {
    char tmpl[] = "/tmp/control-bind-XXXXXX";
    std::string base = mkdtemp(tmpl);

    std::string board = makeRoot(base + "/board", kCodec + std::string(kEp40), kDevBoard);
    expect("the board as it is (EP-40 only, no APC Key 25): nothing is bound", show(aloop::apcKey25Cards(board)), "none");
    expect("the EP-40 raw port is listed but is not a controller", show(aloop::rawMidiCards(board)), "1");

    std::string beside = makeRoot(base + "/beside", kCodec + std::string(kEp40) + kApc, kDevBoardApc);
    expect("an APC Key 25 beside the EP-40: only the APC is bound", show(aloop::apcKey25Cards(beside)), "2");

    std::string noMidi = makeRoot(base + "/no-midi", kCodec + std::string(kEp40) + kApc, kDevNoMidi);
    expect("an APC Key 25 with no rawmidi port is not bound", show(aloop::apcKey25Cards(noMidi)), "none");

    std::string byId = makeRoot(base + "/by-id", kApcIdOnly, kDevBoardApc);
    expect("an APC Key 25 named only by its card id is bound", show(aloop::apcKey25Cards(byId)), "2");

    std::string mini = makeRoot(base + "/mini", kApcMini, kDevApcMini);
    expect("an APC mini is not an APC Key 25 and is not bound", show(aloop::apcKey25Cards(mini)), "none");

    std::string empty = makeRoot(base + "/empty", "", "");
    expect("no sound-card files at all: nothing is bound", show(aloop::apcKey25Cards(empty)), "none");

    std::string rm = "rm -rf " + base;
    if (system(rm.c_str()) != 0) return 2;
    printf(failures ? "control-bind: FAIL\n" : "control-bind: PASS\n");
    return failures ? 1 : 0;
}

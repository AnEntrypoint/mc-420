#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "../../src/control/clock_routing.h"
#include "../../src/control/controller_registry.h"

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

struct Card { int index; const char* id; const char* name; bool midi; const char* usbId = ""; int outputs = 1; };

static std::string makeTree(const std::string& root, const Card* cards, int n) {
    mk(root);
    std::string list;
    for (int i = 0; i < n; i++) {
        const Card& c = cards[i];
        char line[256];
        snprintf(line, sizeof line, "%2d [%-15s]: %s\n                      %s\n", c.index, c.id, c.name, c.name);
        list += line;
        std::string dir = root + "/card" + std::to_string(c.index);
        mk(dir);
        put(dir + "/id", std::string(c.id) + "\n");
        if (*c.usbId) put(dir + "/usbid", std::string(c.usbId) + "\n");
        if (!c.midi) continue;
        std::string listing = std::string(c.name) + "\n\nType: Legacy\n";
        for (int o = 0; o < c.outputs; o++) listing += "Output " + std::to_string(o) + "\n  Tx bytes     : 0\n";
        listing += "Input 0\n  Rx bytes     : 0\n";
        put(dir + "/midi0", listing);
    }
    put(root + "/cards", list);
    return root;
}

static int failures = 0;
static void expect(const char* what, const std::string& got, const std::string& want) {
    bool ok = got == want;
    printf("%s %s: got %s want %s\n", ok ? "ok  " : "FAIL", what, got.c_str(), want.c_str());
    if (!ok) failures++;
}

static std::string join(const std::vector<int>& v) {
    if (v.empty()) return "none";
    std::string s;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) s += ",";
        s += std::to_string(v[i]);
    }
    return s;
}

static std::string joinPorts(const std::vector<aloop::ClockPort>& v) {
    if (v.empty()) return "none";
    std::string s;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) s += ",";
        s += std::to_string(v[i].card) + ":" + std::to_string(v[i].subdevice);
    }
    return s;
}

static bool noController(int) { return false; }
static bool isKo2Card(int card) { return card == 2; }

int main() {
    char tmpl[] = "/tmp/clock-routing-XXXXXX";
    std::string base = mkdtemp(tmpl);

    const Card ko2Alone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false },
        { 1, "UAC2Gadget", "UAC2_Gadget", false },
        { 2, "KO2", "KO2 Audio Interface", true },
    };
    const Card ko2WithAir[] = {
        { 0, "Headphones", "bcm2835 Headphones", false },
        { 1, "UAC2Gadget", "UAC2_Gadget", false },
        { 2, "KO2", "KO2 Audio Interface", true },
        { 3, "AIR192", "M-Audio AIR 192|4", true },
    };
    const Card airAlone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false },
        { 1, "UAC2Gadget", "UAC2_Gadget", false },
        { 2, "AIR192", "M-Audio AIR 192|4", true },
    };
    const std::string rKo2 = makeTree(base + "/ko2-alone", ko2Alone, 3);
    const std::string rKo2Air = makeTree(base + "/ko2-air", ko2WithAir, 4);
    const std::string rAir = makeTree(base + "/air-alone", airAlone, 3);

    expect("KO2 alone: the KO2 gets MIDI clock",
           join(aloop::clockOutputCards(aloop::cardIndexNamed("KO2", rKo2), -1, 8, noController, rKo2)), "2");
    expect("KO2 with AIR 192: the KO2 gets MIDI clock, listed first, and so does the AIR 192",
           join(aloop::clockOutputCards(aloop::cardIndexNamed("KO2", rKo2Air), -1, 8, noController, rKo2Air)), "2,3");
    expect("KO2 with AIR 192, KO2 is the control surface and a known controller: the KO2 still gets clock",
           join(aloop::clockOutputCards(aloop::cardIndexNamed("KO2", rKo2Air), 2, 8, isKo2Card, rKo2Air)), "2,3");
    expect("KO2 with AIR 192, AIR 192 is the control surface: the KO2 still gets clock",
           join(aloop::clockOutputCards(aloop::cardIndexNamed("KO2", rKo2Air), 3, 8, noController, rKo2Air)), "2");
    expect("AIR 192 alone: no KO2 route, the AIR 192 gets clock as before",
           join(aloop::clockOutputCards(aloop::cardIndexNamed("KO2", rAir), -1, 8, noController, rAir)), "2");

    const Card stage[] = {
        { 0, "Headphones", "bcm2835 Headphones", false },
        { 1, "pisound", "pisound - pisound", true },
        { 2, "Key25", "USB-Audio - APC Key 25", true, "09e8:0027" },
        { 3, "MIDISPORT", "USB-Audio - MIDISPORT 4x4 Anniversary", true, "0763:1001", 4 },
        { 4, "VirMIDI", "VirMIDI - VirMIDI", true, "", 16 },
        { 5, "Pedal", "USB-Audio - USB MIDI Pedal", true, "1234:5678", 0 },
        { 6, "KO2", "USB-Audio - KO2 Audio Interface", true, "2367:0102" },
    };
    const std::string rStage = makeTree(base + "/stage", stage, 7);
    const auto knownController = [&rStage](int card) { return aloop::cardIsKnownControllerIn(rStage, card); };
    const int ko2 = aloop::cardIndexNamed("KO2", rStage);
    const int surface = 2;
    expect("Pisound, MIDISPORT and VirMIDI read as MIDI interfaces, the APC as a controller",
           std::string(aloop::cardIsMidiInterfaceIn(rStage, 1) && aloop::cardIsMidiInterfaceIn(rStage, 3) && aloop::cardIsMidiInterfaceIn(rStage, 4) ? "interfaces" : "not") +
           (aloop::cardIsKnownControllerIn(rStage, 2) ? ",controller" : ",not"), "interfaces,controller");
    expect("MIDI interfaces get clock beside the KO2 while the APC is the control surface",
           join(aloop::clockOutputCards(ko2, surface, 8, knownController, rStage)), "6,1,3,4,5");
    expect("each DIN out of a USB MIDI interface gets clock, the Pisound and VirMIDI one port each, an input-only device none",
           joinPorts(aloop::clockOutputPorts(aloop::clockOutputCards(ko2, surface, 8, knownController, rStage), rStage)), "6:0,1:0,3:0,3:1,3:2,3:3,4:0");
    expect("with no control surface yet the APC, a known controller, still gets no clock",
           join(aloop::clockOutputCards(ko2, -1, 8, knownController, rStage)), "6,1,3,4,5");

    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "clock-routing: FAIL\n" : "clock-routing: PASS\n");
    return failures ? 1 : 0;
}

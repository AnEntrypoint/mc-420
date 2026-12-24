#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#include "../../src/control/input_routing.h"
#include "../../src/dsp/capture_route.h"

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

struct Card { int index; const char* id; const char* name; bool capture; bool playback; bool usb; };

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
        if (c.capture) { mk(dir + "/pcm0c"); put(dir + "/pcm0c/info", "x\n"); }
        if (c.playback) { mk(dir + "/pcm0p"); put(dir + "/pcm0p/info", "x\n"); }
        if (c.usb) put(dir + "/usbid", "0000:0000\n");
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

static std::string bits(const bool* v, int n) {
    std::string s;
    for (int i = 0; i < n; i++) s += v[i] ? '1' : '0';
    return s;
}

static bool near(float a, float b) { return a - b < 1e-6f && b - a < 1e-6f; }
static void expectFloat(const char* what, float got, float want) {
    bool ok = near(got, want);
    printf("%s %s: got %.4f want %.4f\n", ok ? "ok  " : "FAIL", what, got, want);
    if (!ok) failures++;
}

static std::string pressed(bool current, bool forced) {
    const bool v[1] = { aloop::toggledInputRecordable(current, forced) };
    return bits(v, 1);
}

int main() {
    char tmpl[] = "/tmp/input-routing-XXXXXX";
    std::string base = mkdtemp(tmpl);
    const std::string modes = base + "/input_modes";
    const std::string missing = base + "/no-such-modes";
    const std::string gadget = "hw:UAC2Gadget,0";
    const bool processed[2] = { true, true };
    bool out[2] = { false, false };

    const Card ko2Alone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "KO2", "KO2 Audio Interface", true, true, true },
    };
    const Card ko2WithAir[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "KO2", "KO2 Audio Interface", true, true, true },
        { 3, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    const Card airAlone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    const std::string rKo2 = makeTree(base + "/ko2-alone", ko2Alone, 3);
    const std::string rKo2Air = makeTree(base + "/ko2-air", ko2WithAir, 4);
    const std::string rAir = makeTree(base + "/air-alone", airAlone, 3);

    put(modes, "00\n");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, modes.c_str(), rKo2);
    expect("KO2 alone: both inputs forced processed-looped over a stored passthrough", bits(out, 2), "11");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, modes.c_str(), rKo2);
    expect("KO2 alone: the forced modes hold on a second load, as after a restart", bits(out, 2), "11");
    expect("KO2 alone: a pad press on a forced input stays processed-looped", pressed(true, true), "1");
    expect("KO2 alone: a pad press on a forced passthrough input restores processed-looped", pressed(false, true), "1");
    aloop::loadInputModes(out, 2, processed, "", gadget, modes.c_str(), rKo2);
    expect("KO2 alone with no KO2 match configured: nothing is forced", bits(out, 2), "00");

    put(modes, "00\n");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, modes.c_str(), rKo2Air);
    expect("KO2 with AIR 192: the stored passthrough modes apply, nothing is forced", bits(out, 2), "00");
    put(modes, "10\n");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, modes.c_str(), rKo2Air);
    expect("KO2 with AIR 192: the stored mixed mode applies as the owner set it", bits(out, 2), "10");
    expect("KO2 with AIR 192: a pad press still toggles processed-looped to passthrough", pressed(true, false), "0");

    put(modes, "00\n");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, modes.c_str(), rAir);
    expect("AIR 192 alone: the stored passthrough modes apply", bits(out, 2), "00");
    expect("AIR 192 alone: a pad press passthrough returns to processed-looped", pressed(false, false), "1");
    aloop::loadInputModes(out, 2, processed, "KO2", gadget, missing.c_str(), rAir);
    expect("AIR 192 alone with no stored file: the boot defaults apply", bits(out, 2), "11");

    expect("KO2 card is recognised as the KO2 instrument device", aloop::deviceIsKo2("hw:2,0", "KO2", rKo2Air) ? "1" : "0", "1");
    expect("AIR 192 is the instrument while the KO2 is also present: not the KO2", aloop::deviceIsKo2("hw:3,0", "KO2", rKo2Air) ? "1" : "0", "0");
    expect("no KO2 match configured: no device is the KO2", aloop::deviceIsKo2("hw:2,0", "", rKo2Air) ? "1" : "0", "0");
    expect("AIR 192 alone: its card is not the KO2", aloop::deviceIsKo2("hw:2,0", "KO2", rAir) ? "1" : "0", "0");

    const float kFrame2[2] = { 0.8f, 0.6f };
    const float kFrame3[3] = { 0.8f, 0.6f, 0.4f };
    const float bothRec[2] = { 1.0f, 1.0f };
    const float oneRec[2] = { 1.0f, 0.0f };
    const float noRec[2] = { 0.0f, 0.0f };
    float toFin = -1.0f;
    float toMix = -1.0f;
    float toRec = -1.0f;
    aloop::splitCaptureFrame(kFrame2, 2, 2, bothRec, true, toFin, toMix, toRec);
    expectFloat("KO2 instrument, both inputs recordable: the KO2 capture does not reach the chain", toFin, 0.0f);
    expectFloat("KO2 instrument, both inputs recordable: the KO2 capture does not reach master or cue", toMix, 0.0f);
    expectFloat("KO2 instrument, both inputs recordable: the KO2 capture is recorded", toRec, 0.7f);
    aloop::splitCaptureFrame(kFrame2, 2, 2, oneRec, true, toFin, toMix, toRec);
    expectFloat("KO2 instrument, input 1 recordable: only input 1 is recorded", toRec, 0.4f);
    expectFloat("KO2 instrument, input 1 recordable: nothing reaches master or cue", toFin + toMix, 0.0f);
    aloop::splitCaptureFrame(kFrame3, 3, 2, noRec, true, toFin, toMix, toRec);
    expectFloat("KO2 instrument, passthrough inputs and a third channel: the third channel is recorded", toRec, 0.4f / 3.0f);
    expectFloat("KO2 instrument, passthrough inputs and a third channel: nothing reaches the chain", toFin, 0.0f);
    expectFloat("KO2 instrument, passthrough inputs and a third channel: nothing reaches the mix", toMix, 0.0f);
    expectFloat("KO2 instrument: the output mix is the synth alone, the KO2 capture is absent", 0.5f + toFin + toMix, 0.5f);
    aloop::splitCaptureFrame(kFrame2, 2, 2, oneRec, false, toFin, toMix, toRec);
    expectFloat("AIR 192 instrument, input 1 recordable: half of input 1 feeds the chain", toFin, 0.4f);
    expectFloat("AIR 192 instrument, input 2 passthrough: half of input 2 feeds the mix", toMix, 0.3f);
    expectFloat("AIR 192 instrument, input 1 recordable: the record tap gets nothing extra", toRec, 0.0f);
    aloop::splitCaptureFrame(kFrame2, 2, 2, bothRec, false, toFin, toMix, toRec);
    expectFloat("AIR 192 instrument, both recordable: the chain carries both inputs", toFin, 0.7f);
    expectFloat("AIR 192 instrument, both recordable: the mix stays silent", toMix, 0.0f);
    expectFloat("AIR 192 instrument, both recordable: the record tap gets nothing extra", toRec, 0.0f);

    const float chainTap[2] = { 0.25f, -0.5f };
    const float ko2Rec[2] = { 0.125f, 0.5f };
    float recTap[2] = { -1.0f, -1.0f };
    aloop::sumRecordTap(chainTap, ko2Rec, 2, recTap);
    expectFloat("record tap: the KO2 record term is added to the chain tap", recTap[0], 0.375f);
    expectFloat("record tap: both terms sum on the second sample", recTap[1], 0.0f);

    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "input-routing: FAIL\n" : "input-routing: PASS\n");
    return failures ? 1 : 0;
}

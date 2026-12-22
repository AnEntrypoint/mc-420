#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#include "../../src/dsp/alsa_device_select.h"
#include "../../src/dsp/usb_irq.h"

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

struct Card { int index; const char* id; const char* name; bool capture; bool playback; bool usb; const char* longname = nullptr; };

static std::string makeTree(const std::string& root, const Card* cards, int n) {
    mk(root);
    std::string list;
    for (int i = 0; i < n; i++) {
        const Card& c = cards[i];
        char line[256];
        snprintf(line, sizeof line, "%2d [%-15s]: %s\n                      %s\n", c.index, c.id, c.name, c.longname ? c.longname : c.name);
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

int main() {
    char tmpl[] = "/tmp/alsa-select-XXXXXX";
    std::string base = mkdtemp(tmpl);

    const Card pi[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "Key25", "APC Key 25", false, false, true },
        { 3, "Interface", "Some USB Audio Interface", true, true, true },
    };
    std::string r1 = makeTree(base + "/pi", pi, 4);
    expect("auto picks the full-duplex USB interface, not the gadget or headphones",
           aloop::resolveInstrumentDevice("hw:0,0", "", "hw:UAC2Gadget,0", false, r1), "hw:3,0");
    expect("a named match wins over auto",
           aloop::resolveInstrumentDevice("hw:0,0", "bcm2835", "hw:UAC2Gadget,0", false, r1), "hw:0,0");
    expect("an unmatched name falls back to auto",
           aloop::resolveInstrumentDevice("hw:0,0", "AIR 192", "hw:UAC2Gadget,0", false, r1), "hw:3,0");

    const Card onboard[] = {
        { 0, "Codec", "Onboard Codec", true, true, false },
    };
    std::string r2 = makeTree(base + "/onboard", onboard, 1);
    expect("a non-USB full-duplex codec is used when it is the only one",
           aloop::resolveInstrumentDevice("hw:5,0", "", "hw:UAC2Gadget,0", false, r2), "hw:0,0");

    const Card none[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
    };
    std::string r3 = makeTree(base + "/none", none, 1);
    expect("no full-duplex card keeps the configured device",
           aloop::resolveInstrumentDevice("hw:0,0", "", "hw:UAC2Gadget,0", false, r3), "hw:0,0");

    const Card usb[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "CODEC", "USB-Audio - USB Audio CODEC", true, true, true,
          "Burr-Brown from TI USB Audio CODEC at usb-3f980000.usb-1.3, full speed" },
        { 2, "USB", "USB-Audio - Scarlett 2i2 USB", true, true, true,
          "Focusrite Scarlett 2i2 USB at usb-0000:01:00.0-1.2, high speed" },
    };
    std::string r4 = makeTree(base + "/usb", usb, 3);
    expect("a full-speed USB 1.1 card (UCA222) is detected by number",
           aloop::isFullSpeedUsbDevice("hw:1,0", r4) ? "yes" : "no", "yes");
    expect("a full-speed USB 1.1 card is detected by id through plughw",
           aloop::isFullSpeedUsbDevice("plughw:CODEC,0", r4) ? "yes" : "no", "yes");
    expect("a high-speed USB card is not full speed",
           aloop::isFullSpeedUsbDevice("hw:2,0", r4) ? "yes" : "no", "no");
    expect("full-speed USB gets a three-period buffer",
           std::to_string(aloop::instrumentBufferPeriods("hw:1,0", r4)), "3");
    expect("high-speed USB keeps the two-period buffer",
           std::to_string(aloop::instrumentBufferPeriods("hw:2,0", r4)), "2");
    expect("an onboard card keeps the two-period buffer",
           std::to_string(aloop::instrumentBufferPeriods("hw:0,0", r4)), "2");
    expect("an unknown card keeps the two-period buffer",
           std::to_string(aloop::instrumentBufferPeriods("hw:7,0", r4)), "2");

    const Card ko2Alone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "KO2", "KO2 Audio Interface", true, true, true },
    };
    std::string kAlone = makeTree(base + "/ko2-alone", ko2Alone, 3);
    expect("KO2 alone: the KO2 is the audio interface",
           aloop::selectAudioInterface("hw:0,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, kAlone), "hw:2,0");
    expect("KO2 alone: the KO2 is the sole audio interface",
           aloop::ko2IsSoleAudioInterface("KO2", "hw:UAC2Gadget,0", kAlone) ? "yes" : "no", "yes");

    const Card ko2WithAir[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "KO2", "KO2 Audio Interface", true, true, true },
        { 3, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    std::string kAir = makeTree(base + "/ko2-air", ko2WithAir, 4);
    expect("KO2 with AIR 192: the AIR 192 is the audio interface",
           aloop::selectAudioInterface("hw:0,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:3,0");
    expect("KO2 with AIR 192 and no match name: auto skips the KO2 card",
           aloop::selectAudioInterface("hw:0,0", "", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:3,0");
    expect("KO2 with AIR 192: the KO2 is not the sole audio interface",
           aloop::ko2IsSoleAudioInterface("KO2", "hw:UAC2Gadget,0", kAir) ? "yes" : "no", "no");

    const Card airAlone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    std::string rAir = makeTree(base + "/air-alone", airAlone, 3);
    expect("AIR 192 alone: the AIR 192 is the audio interface",
           aloop::selectAudioInterface("hw:0,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, rAir), "hw:2,0");
    expect("AIR 192 alone: the KO2 is not present, so it is not sole",
           aloop::ko2IsSoleAudioInterface("KO2", "hw:UAC2Gadget,0", rAir) ? "yes" : "no", "no");

    expect("named AIR 192 with the KO2 present: the named AIR 192 is the audio interface",
           aloop::selectAudioInterface("hw:AIR192,0", "", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:AIR192,0");
    expect("named KO2 with the AIR 192 present: the KO2 is not the audio interface",
           aloop::selectAudioInterface("hw:KO2,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:3,0");
    expect("named KO2 with the AIR 192 present and no match name: still the AIR 192",
           aloop::selectAudioInterface("hw:KO2,0", "", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:3,0");
    expect("named device absent: falls back to auto selection",
           aloop::selectAudioInterface("hw:Gone,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, rAir), "hw:2,0");
    expect("named device absent with the KO2 alone: the KO2 is the audio interface",
           aloop::selectAudioInterface("hw:AIR192,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, kAlone), "hw:2,0");
    expect("named device absent with the KO2 and AIR 192: auto skips the KO2",
           aloop::selectAudioInterface("hw:Gone,0", "", "KO2", "hw:UAC2Gadget,0", false, kAir), "hw:3,0");

    const Card onboardKo2[] = {
        { 0, "Codec", "H3 Audio Codec", true, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "EP40", "USB-Audio - EP-40", true, true, true, "teenage engineering EP-40 at usb-1c1c400.usb-1, full speed" },
    };
    std::string rOnboard = makeTree(base + "/onboard-ko2", onboardKo2, 3);
    expect("the KO2 alone beside the onboard codec is the instrument",
           aloop::selectAudioInterface("hw:Unset,0", "AIR 192", "EP40", "hw:UAC2Gadget,0", false, rOnboard), "hw:2,0");
    expect("the KO2 alone beside the onboard codec is the sole audio interface",
           aloop::ko2IsSoleAudioInterface("EP40", "hw:UAC2Gadget,0", rOnboard) ? "yes" : "no", "yes");
    expect("the KO2 alone beside the onboard codec, no match name: still the KO2",
           aloop::selectAudioInterface("hw:Unset,0", "", "EP40", "hw:UAC2Gadget,0", false, rOnboard), "hw:2,0");
    expect("a named KO2 beside the onboard codec alone is used",
           aloop::selectAudioInterface("hw:EP40,0", "AIR 192", "EP40", "hw:UAC2Gadget,0", false, rOnboard), "hw:EP40,0");
    expect("only plugged-in interfaces count for the KO2 rule",
           std::to_string(aloop::pluggedAudioInterfaceCards("hw:UAC2Gadget,0", rOnboard).size()), "1");
    const Card onboardKo2Air[] = {
        { 0, "Codec", "H3 Audio Codec", true, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "EP40", "USB-Audio - EP-40", true, true, true },
        { 3, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    std::string rOnboardAir = makeTree(base + "/onboard-ko2-air", onboardKo2Air, 4);
    expect("the KO2 beside the onboard codec and an AIR 192: the AIR 192 is the audio interface",
           aloop::selectAudioInterface("hw:Unset,0", "AIR 192", "EP40", "hw:UAC2Gadget,0", false, rOnboardAir), "hw:3,0");
    const Card ko133Air[] = {
        { 2, "EP133", "USB-Audio - EP-133", true, true, true },
        { 3, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    std::string r133 = makeTree(base + "/ko133-air", ko133Air, 2);
    expect("an EP-133 is a KO2 when the match lists both names",
           std::to_string(aloop::cardIndexNamed("EP40,EP133", r133)), "2");
    expect("an EP-133 beside an AIR 192: the AIR 192 is the audio interface",
           aloop::selectAudioInterface("hw:Unset,0", "", "EP40,EP133", "hw:UAC2Gadget,0", false, r133), "hw:3,0");
    expect("the KO2 beside an AIR 192 is not the sole audio interface",
           aloop::ko2IsSoleAudioInterface("EP40", "hw:UAC2Gadget,0", rOnboardAir) ? "yes" : "no", "no");

    const Card codec[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "AIR192", "M-Audio AIR 192|4", true, true, true },
        { 3, "Codec", "Onboard Codec", true, true, false },
    };
    std::string rCodec = makeTree(base + "/named-codec", codec, 4);
    expect("a named interface overrides the match name",
           aloop::selectAudioInterface("hw:Codec,0", "AIR 192", "KO2", "hw:UAC2Gadget,0", false, rCodec), "hw:Codec,0");
    expect("a named interface overrides auto selection",
           aloop::selectAudioInterface("hw:Codec,0", "", "KO2", "hw:UAC2Gadget,0", false, rCodec), "hw:Codec,0");
    expect("a named gadget is excluded from the instrument choice",
           aloop::selectAudioInterface("hw:UAC2Gadget,0", "", "KO2", "hw:UAC2Gadget,0", false, rCodec), "hw:2,0");

    expect("KO2 is detected by its card name",
           aloop::ko2Present("KO2", kAlone) ? "yes" : "no", "yes");
    expect("an absent KO2 is not detected",
           aloop::ko2Present("KO3", kAlone) ? "yes" : "no", "no");
    expect("a KO2 match drops its trailing comment", aloop::cleanMatchValue("KO2   # the owner's card"), "KO2");
    expect("an AIR 192 match keeps its inner space", aloop::cleanMatchValue("AIR 192"), "AIR 192");

    expect("the KO2 sysfs path names bus 6", std::to_string(aloop::usbBusOfSysfsPath("/sys/devices/platform/soc/1c1c400.usb/usb6/6-1/6-1:1.0")), "6");
    expect("a card path with no USB bus has none", std::to_string(aloop::usbBusOfSysfsPath("/sys/devices/platform/sound/card0")), "-1");
    expect("a two-digit USB bus is read whole", std::to_string(aloop::usbBusOfSysfsPath("/sys/devices/usb12/12-1")), "12");
    expect("an over-long bus number is refused", std::to_string(aloop::usbBusOfSysfsPath("/sys/devices/usb1234567/x")), "-1");

    const std::string irqText =
        "  0:          0          0  GICv2  29 Edge      arch_timer\n"
        "167:          0          0          0          0    GICv2 105 Level     ohci_hcd:usb8\n"
        "170:   15260527          0          0          0    GICv2 109 Level     ohci_hcd:usb6\n"
        "172:          0          0          0          0    GICv2 111 Level     ohci_hcd:usb10\n";
    expect("the usb6 host controller is IRQ 170", std::to_string(aloop::irqOfAction(irqText, "ohci_hcd:usb6")), "170");
    expect("usb1 does not match usb10", std::to_string(aloop::irqOfAction(irqText, "ohci_hcd:usb1")), "-1");
    expect("usb10 is IRQ 172", std::to_string(aloop::irqOfAction(irqText, "ohci_hcd:usb10")), "172");
    expect("another driver's name is not an OHCI IRQ", std::to_string(aloop::irqOfAction(irqText, "ehci_hcd:usb6")), "-1");

    const std::string fproc = base + "/fproc";
    mk(fproc);
    const char* pids[] = { "9", "131", "132" };
    const char* comms[] = { "irq/17-serial\n", "irq/168-ohci_hcd:usb5\n", "irq/170-ohci_hcd:usb6\n" };
    for (int i = 0; i < 3; i++) {
        mk(fproc + "/" + pids[i]);
        put(fproc + "/" + pids[i] + "/comm", comms[i]);
    }
    expect("the usb6 IRQ thread is found by its IRQ number", std::to_string(aloop::tidOfIrqThread(170, fproc)), "132");
    expect("IRQ 17 is not confused with IRQ 170", std::to_string(aloop::tidOfIrqThread(17, fproc)), "9");
    expect("a missing IRQ thread is reported as not found", std::to_string(aloop::tidOfIrqThread(171, fproc)), "-1");

    expect("KO2 with a 256-frame period: the period is 256", std::to_string(aloop::instrumentPeriodFrames(true, 256, 64)), "256");
    expect("KO2 without the key: the period is the block size", std::to_string(aloop::instrumentPeriodFrames(true, 0, 64)), "64");
    expect("another instrument ignores the KO2 period", std::to_string(aloop::instrumentPeriodFrames(false, 256, 64)), "64");
    expect("KO2 with the key: four periods", std::to_string(aloop::instrumentFirstPeriods(true, 256, "hw:1,0", r4)), "4");
    expect("KO2 with a 64-frame period: sixteen periods over the 1024-frame ring", std::to_string(aloop::instrumentFirstPeriods(true, 64, "hw:1,0", r4)), "16");
    expect("KO2 without the key: full-speed USB keeps three periods", std::to_string(aloop::instrumentFirstPeriods(true, 0, "hw:1,0", r4)), "3");
    expect("another full-speed instrument keeps three periods with the key", std::to_string(aloop::instrumentFirstPeriods(false, 256, "hw:1,0", r4)), "3");

    expect("a two-period instrument captures into a deep ring", std::to_string(aloop::instrumentCapturePeriods(2, 64)), "16");
    expect("a KO2 captures into the ring it plays from", std::to_string(aloop::instrumentCapturePeriods(16, 64)), "16");
    expect("a longer playback ring is never above the capture ring", std::to_string(aloop::instrumentCapturePeriods(32, 64)), "32");
    expect("a large period keeps at least the playback periods", std::to_string(aloop::instrumentCapturePeriods(3, 512)), "3");

    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "alsa-device-select: FAIL\n" : "alsa-device-select: PASS\n");
    return failures ? 1 : 0;
}

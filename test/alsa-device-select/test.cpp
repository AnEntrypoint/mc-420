#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#include "../../src/dsp/alsa_device_select.h"
#include "../../src/dsp/audio_setup.h"
#include "../../src/dsp/usb_irq.h"

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

struct Card { int index; const char* id; const char* name; bool capture; bool playback; bool usb; const char* longname = nullptr; int captureDevice = 0; int playbackDevice = 0; };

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
        const std::string capturePcm = dir + "/pcm" + std::to_string(c.captureDevice) + "c";
        const std::string playbackPcm = dir + "/pcm" + std::to_string(c.playbackDevice) + "p";
        if (c.capture) { mk(capturePcm); put(capturePcm + "/info", "x\n"); }
        if (c.playback) { mk(playbackPcm); put(playbackPcm + "/info", "x\n"); }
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


static std::string shapeOf(const aloop::AudioSetup& s) {
    return std::string(aloop::shapeName(s.shape)) + " capture=" + s.captureDev + " playback=" + s.playbackDev;
}

static void audioSetupCases(const std::string& base) {
    const std::string gadget = "hw:UAC2Gadget,0";

    const Card dac[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "Key25", "APC Key 25", false, false, true },
        { 3, "vc4hdmi0", "vc4-hdmi - vc4-hdmi-0", false, true, false },
        { 4, "sndrpihifiberry", "snd_rpi_hifiberry_dac - snd_rpi_hifiberry_dac", false, true, false,
          "snd_rpi_hifiberry_dac" },
    };
    const std::string rDac = makeTree(base + "/pcm5102", dac, 5);
    expect("a PCM5102 alone is a playback-only instrument, not the headphones, HDMI or gadget",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rDac)),
           "playback capture= playback=hw:sndrpihifiberry,0");
    expect("the PCM5102 card has playback on device 0 and no capture",
           std::string(aloop::cardStreamsOf(4, rDac).playback ? "p" : "") + (aloop::cardStreamsOf(4, rDac).capture ? "c" : ""), "p");
    const std::string dacKey = aloop::desiredAudioSetupKey("", "", "", gadget, rDac);
    expect("the route key of a playback-only setup is capture|playback with an empty capture", dacKey, "|hw:sndrpihifiberry,0");
    expect("a route key reads back as the setup it names", shapeOf(aloop::audioSetupOfRouteKey(dacKey)),
           "playback capture= playback=hw:sndrpihifiberry,0");
    expect("a route key is present while its cards are", aloop::routeKeyPresent(dacKey, rDac) ? "present" : "gone", "present");
    expect("a route key is gone once a card in it is", aloop::routeKeyPresent("hw:adau7002,0|hw:sndrpihifiberry,0", rDac) ? "present" : "gone", "gone");
    expect("no setup has an empty route key, so the audio thread keeps waiting",
           aloop::desiredAudioSetupKey("", "", "", gadget, makeTree(base + "/bare", dac, 1)), "");
    expect("a capture|playback key on one card reads back as duplex",
           shapeOf(aloop::audioSetupOfRouteKey("hw:USB,0|hw:USB,0")), "duplex capture=hw:USB,0 playback=hw:USB,0");
    expect("a capture|playback key on two cards reads back as split",
           aloop::shapeName(aloop::audioSetupOfRouteKey("plughw:Mic,0|hw:DAC,0").shape), std::string("split"));

    const Card dacMic[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 3, "sndrpihifiberry", "snd_rpi_hifiberry_dac - snd_rpi_hifiberry_dac", false, true, false },
        { 4, "adau7002", "adau7002-simple - adau7002-simple", true, false, false },
    };
    const std::string rSplit = makeTree(base + "/pcm5102-mic", dacMic, 4);
    expect("an I2S mic beside the PCM5102 pairs into a split setup",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rSplit)),
           "split capture=hw:adau7002,0 playback=hw:sndrpihifiberry,0");
    expect("a named I2S mic alone picks the PCM5102 as its playback partner",
           shapeOf(aloop::chooseAudioSetup("hw:adau7002,0", "", "EP40,EP133", gadget, rSplit)),
           "split capture=hw:adau7002,0 playback=hw:sndrpihifiberry,0");

    const Card micAlone[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 4, "adau7002", "adau7002-simple - adau7002-simple", true, false, false },
    };
    const std::string rMic = makeTree(base + "/mic-alone", micAlone, 2);
    expect("an I2S mic alone is a capture-only instrument; the headphone jack is never its partner",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "", gadget, rMic)), "capture capture=hw:adau7002,0 playback=");

    const Card dacUsb[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "sndrpihifiberry", "snd_rpi_hifiberry_dac - snd_rpi_hifiberry_dac", false, true, false },
        { 3, "USB", "USB-Audio - Scarlett 2i2 USB", true, true, true },
    };
    const std::string rDacUsb = makeTree(base + "/pcm5102-usb", dacUsb, 4);
    expect("a full-duplex USB interface beside a PCM5102 is the instrument",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rDacUsb)),
           "duplex capture=hw:USB,0 playback=hw:USB,0");
    expect("a named PCM5102 wins over the USB interface",
           shapeOf(aloop::chooseAudioSetup("hw:sndrpihifiberry,0", "", "EP40,EP133", gadget, rDacUsb)),
           "playback capture= playback=hw:sndrpihifiberry,0");
    expect("a PCM5102 named by instrument_device_match wins over the USB interface",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "snd_rpi_hifiberry_dac", "EP40,EP133", gadget, rDacUsb)),
           "playback capture= playback=hw:sndrpihifiberry,0");

    const Card hdmiOnly[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "vc4hdmi0", "vc4-hdmi - vc4-hdmi-0", false, true, false },
        { 3, "vc4hdmi1", "vc4-hdmi - vc4-hdmi-1", false, true, false },
    };
    const std::string rHdmi = makeTree(base + "/hdmi-only", hdmiOnly, 4);
    expect("HDMI and the headphone jack are never chosen automatically: aloop waits for an interface",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rHdmi)), "none capture= playback=");
    expect("a named HDMI output is a playback-only instrument opened through the hdmi plugin, which turns linear samples into the IEC958 subframes vc4-hdmi takes",
           shapeOf(aloop::chooseAudioSetup("hw:vc4hdmi1,0", "", "EP40,EP133", gadget, rHdmi)),
           "playback capture= playback=hdmi:CARD=vc4hdmi1,DEV=0");
    expect("HDMI named by instrument_device_match is a playback-only instrument through the hdmi plugin",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "vc4-hdmi-0", "EP40,EP133", gadget, rHdmi)),
           "playback capture= playback=hdmi:CARD=vc4hdmi0,DEV=0");
    expect("HDMI named as the hdmi plugin opens the same output",
           shapeOf(aloop::chooseAudioSetup("hdmi:CARD=vc4hdmi1,DEV=0", "", "EP40,EP133", gadget, rHdmi)),
           "playback capture= playback=hdmi:CARD=vc4hdmi1,DEV=0");
    expect("an hdmi plugin route key names its card", aloop::cardIdOfDevice("hdmi:CARD=vc4hdmi1,DEV=0"), "vc4hdmi1");
    expect("an hdmi plugin route key is present while its card is",
           aloop::routeKeyPresent("|hdmi:CARD=vc4hdmi1,DEV=0", rHdmi) ? "present" : "absent", "present");
    expect("an hdmi plugin route key is a playback-only setup",
           aloop::shapeName(aloop::audioSetupOfRouteKey("|hdmi:CARD=vc4hdmi1,DEV=0").shape), "playback");
    expect("an output named by card index is ignored, as instrument_device = hw:N is",
           shapeOf(aloop::chooseAudioSetup("hw:2,0", "", "EP40,EP133", gadget, rHdmi)), "none capture= playback=");
    expect("a pair naming a card by index is ignored",
           shapeOf(aloop::chooseAudioSetup("hw:Headphones,0|hw:2,0", "", "EP40,EP133", gadget, rHdmi)), "none capture= playback=");
    expect("a named headphone jack is a playback-only instrument",
           shapeOf(aloop::chooseAudioSetup("hw:Headphones,0", "", "EP40,EP133", gadget, rHdmi)),
           "playback capture= playback=hw:Headphones,0");

    const Card opi[] = {
        { 0, "Codec", "H3 Audio Codec", true, true, false },
        { 1, "allwinnerhdmi", "allwinner-hdmi - allwinner,hdmi", false, true, false },
        { 2, "UAC2Gadget", "UAC2_Gadget", true, true, false },
    };
    const std::string rOpi = makeTree(base + "/orange-pi", opi, 3);
    expect("the Orange Pi codec is a duplex instrument, its HDMI output is left alone",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rOpi)),
           "duplex capture=hw:Codec,0 playback=hw:Codec,0");

    const Card ko2Dac[] = {
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "EP40", "USB-Audio - EP-40", true, true, true },
        { 3, "sndrpihifiberry", "snd_rpi_hifiberry_dac - snd_rpi_hifiberry_dac", false, true, false },
    };
    const std::string rKo2Dac = makeTree(base + "/ko2-pcm5102", ko2Dac, 3);
    expect("the KO2 as the sole plugged-in duplex interface stays the instrument beside a PCM5102 (ADR-070)",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rKo2Dac)),
           "duplex capture=hw:EP40,0 playback=hw:EP40,0");
    const Card ko2Air[] = {
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "EP40", "USB-Audio - EP-40", true, true, true },
        { 3, "AIR192", "M-Audio AIR 192|4", true, true, true },
    };
    const std::string rKo2Air = makeTree(base + "/ko2-air-setup", ko2Air, 3);
    expect("the KO2 beside an AIR 192: the AIR 192 is the instrument (ADR-070)",
           shapeOf(aloop::chooseAudioSetup("hw:EP40,0", "", "EP40,EP133", gadget, rKo2Air)),
           "duplex capture=hw:AIR192,0 playback=hw:AIR192,0");

    const Card twoUsb[] = {
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "Mic", "USB-Audio - Yeti Stereo Microphone", true, false, true },
        { 3, "DAC", "USB-Audio - USB Audio DAC", false, true, true },
        { 4, "Scarlett", "USB-Audio - Scarlett Solo USB", true, true, true },
        { 5, "Mixer", "USB-Audio - Behringer UMC204HD", true, true, true },
    };
    const std::string rTwoUsb = makeTree(base + "/two-usb", twoUsb, 5);
    expect("two named USB devices pair as capture|playback",
           shapeOf(aloop::chooseAudioSetup("hw:Mic,0|hw:DAC,0", "", "EP40,EP133", gadget, rTwoUsb)),
           "split capture=hw:Mic,0 playback=hw:DAC,0");
    expect("two named full-duplex USB interfaces pair as capture|playback",
           shapeOf(aloop::chooseAudioSetup("hw:Scarlett,0|hw:Mixer,0", "", "EP40,EP133", gadget, rTwoUsb)),
           "split capture=hw:Scarlett,0 playback=hw:Mixer,0");
    expect("capture|playback naming one card twice is duplex",
           shapeOf(aloop::chooseAudioSetup("hw:Mixer,0|hw:Mixer,0", "", "EP40,EP133", gadget, rTwoUsb)),
           "duplex capture=hw:Mixer,0 playback=hw:Mixer,0");
    expect("a split naming a card without that direction falls back to auto",
           shapeOf(aloop::chooseAudioSetup("hw:DAC,0|hw:Mic,0", "", "EP40,EP133", gadget, rTwoUsb)),
           "duplex capture=hw:Scarlett,0 playback=hw:Scarlett,0");
    const Card usbMicDac[] = {
        { 2, "Mic", "USB-Audio - Yeti Stereo Microphone", true, false, true },
        { 3, "DAC", "USB-Audio - USB Audio DAC", false, true, true },
    };
    const std::string rUsbMicDac = makeTree(base + "/usb-mic-dac", usbMicDac, 2);
    expect("a USB mic and a USB DAC are not paired unless both are named",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rUsbMicDac)),
           "playback capture= playback=hw:DAC,0");

    Card spdif[] = {
        { 0, "sndrpihifiberry", "snd_rpi_hifiberry_digi - snd_rpi_hifiberry_digi", false, true, false },
        { 1, "Device", "USB-Audio - USB Audio Device", false, true, true },
    };
    spdif[0].playbackDevice = 1;
    const std::string rSpdif = makeTree(base + "/spdif", spdif, 2);
    expect("a playback device that is not device 0 is opened by its own number",
           shapeOf(aloop::chooseAudioSetup("hw:sndrpihifiberry,0", "", "", gadget, rSpdif)),
           "playback capture= playback=hw:sndrpihifiberry,1");
    expect("a USB playback-only card is preferred over an onboard one when nothing is named",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "", gadget, rSpdif)),
           "playback capture= playback=hw:Device,0");
    mk(rSpdif + "/card1/pcm1p");
    put(rSpdif + "/card1/pcm1p/info", "x\n");
    expect("a configured device number that exists is opened",
           shapeOf(aloop::chooseAudioSetup("hw:Device,1", "", "", gadget, rSpdif)), "playback capture= playback=hw:Device,1");
    expect("a configured device number that does not exist falls back to the card's first device",
           shapeOf(aloop::chooseAudioSetup("hw:Device,7", "", "", gadget, rSpdif)), "playback capture= playback=hw:Device,0");

    Card captureOnOne[] = {
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "Codec", "USB-Audio - Codec With Capture On Device 1", true, true, true },
    };
    captureOnOne[1].captureDevice = 1;
    const std::string rCaptureOnOne = makeTree(base + "/capture-on-1", captureOnOne, 2);
    expect("a card whose capture is device 1 is still duplex, each direction on its own device",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rCaptureOnOne)),
           "duplex capture=hw:Codec,1 playback=hw:Codec,0");
    expect("cardStreamsOf reports the device number of a direction device 0 lacks",
           std::to_string(aloop::cardStreamsOf(2, rCaptureOnOne).captureDevice) + "/" + std::to_string(aloop::cardStreamsOf(2, rCaptureOnOne).playbackDevice), "1/0");

    const Card legacy[] = {
        { 0, "Headphones", "bcm2835 Headphones", false, true, false },
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "Key25", "APC Key 25", false, false, true },
        { 3, "Interface", "Some USB Audio Interface", true, true, true },
    };
    const std::string rLegacy = makeTree(base + "/legacy", legacy, 4);
    expect("the duplex choice is the card selectAudioInterface picks, named by id",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40,EP133", gadget, rLegacy)),
           "duplex capture=hw:Interface,0 playback=hw:Interface,0");
    expect("a named gadget is never the instrument",
           shapeOf(aloop::chooseAudioSetup("hw:UAC2Gadget,0", "", "EP40,EP133", gadget, rLegacy)),
           "duplex capture=hw:Interface,0 playback=hw:Interface,0");
    expect("a MIDI-only card is never the instrument",
           shapeOf(aloop::chooseAudioSetup("hw:Key25,0", "", "", gadget, makeTree(base + "/midi-only", legacy + 2, 1))),
           "none capture= playback=");
}

int main() {
    char tmpl[] = "/tmp/alsa-select-XXXXXX";
    std::string base = mkdtemp(tmpl);
    setenv("ALOOP_PROC_ROOT", (base + "/env-root").c_str(), 1);
    expect("ALOOP_PROC_ROOT points every /proc/asound read at a fake tree", aloop::procAsoundRoot(), base + "/env-root");
    unsetenv("ALOOP_PROC_ROOT");
    expect("the proc root is read once, at the first call", aloop::procAsoundRoot(), base + "/env-root");
    audioSetupCases(base);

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

    const Card ko2WithKeyboard[] = {
        { 1, "UAC2Gadget", "UAC2_Gadget", true, true, false },
        { 2, "PRO", "USB-Audio - SMK-37 PRO", true, true, true },
        { 3, "EP40", "USB-Audio - EP-40", true, true, true },
    };
    const std::string kKeyboard = makeTree(base + "/ko2-keyboard", ko2WithKeyboard, 3);
    const std::string gadgetDevice = "hw:UAC2Gadget,0";
    expect("an SMK-37 keyboard beside the KO2: the KO2 stays the sole audio interface",
           aloop::ko2IsSoleAudioInterface("EP40", gadgetDevice, kKeyboard) ? "yes" : "no", "yes");
    expect("an SMK-37 keyboard beside the KO2: the KO2 is the instrument",
           aloop::selectAudioInterface("hw:Unset,0", "AIR 192", "EP40", gadgetDevice, false, kKeyboard), "hw:3,0");
    expect("an SMK-37 keyboard beside the KO2: the setup opens the KO2",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40", gadgetDevice, kKeyboard)), "duplex capture=hw:EP40,0 playback=hw:EP40,0");
    expect("a keyboard named by instrument_device is opened beside the KO2",
           shapeOf(aloop::chooseAudioSetup("hw:PRO,0", "", "EP40", gadgetDevice, kKeyboard)), "duplex capture=hw:PRO,0 playback=hw:PRO,0");
    expect("a keyboard named by instrument_device_match is opened beside the KO2",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "SMK-37", "EP40", gadgetDevice, kKeyboard)), "duplex capture=hw:PRO,0 playback=hw:PRO,0");
    expect("a keyboard named in a split pair is opened",
           shapeOf(aloop::chooseAudioSetup("hw:PRO,0|hw:EP40,0", "", "EP40", gadgetDevice, kKeyboard)), "split capture=hw:PRO,0 playback=hw:EP40,0");
    aloop::instrumentNamesConfig() = { "", "SMK-37" };
    expect("with the keyboard named, the KO2 beside it is not the sole audio interface",
           aloop::ko2IsSoleAudioInterface("EP40", gadgetDevice, kKeyboard) ? "yes" : "no", "no");
    aloop::instrumentNamesConfig() = {};
    const std::string rKeyboard = makeTree(base + "/keyboard-alone", ko2WithKeyboard, 2);
    expect("an unnamed keyboard alone is not an audio interface",
           shapeOf(aloop::chooseAudioSetup("hw:Unset,0", "", "EP40", gadgetDevice, rKeyboard)), "none capture= playback=");
    expect("an unnamed keyboard alone keeps the configured device",
           aloop::resolveInstrumentDevice("hw:Unset,0", "", gadgetDevice, false, rKeyboard), "hw:Unset,0");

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

    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "alsa-device-select: FAIL\n" : "alsa-device-select: PASS\n");
    return failures ? 1 : 0;
}

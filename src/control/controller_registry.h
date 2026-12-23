#ifndef ALOOP_CONTROLLER_REGISTRY_H
#define ALOOP_CONTROLLER_REGISTRY_H

#include "controller_tables.h"
#include "ble_midi_status.h"
#include "control_bind.h"
#include "../dsp/alsa_device_select.h"

#include <string>
#include <vector>

namespace aloop {

constexpr size_t kMaxProfilesPerCard = 4;

constexpr ControllerProfile makeProfile(const char* name, const char* usbIds, const char* cardNames, uint8_t subdevice,
                                        const ProfileRow* rows, size_t rowCount, LedStyle led,
                                        const uint8_t* init, size_t initLen, const uint8_t* exit, size_t exitLen,
                                        bool passthrough, bool witnessed, const char* layout,
                                        size_t (*sysexReply)(const uint8_t*, size_t, uint8_t*, size_t) = nullptr) {
    return ControllerProfile{ name, usbIds, cardNames, subdevice, rows, rowCount, led, init, initLen, exit, exitLen, passthrough, witnessed, layout, sysexReply };
}

constexpr ControllerProfile withItsOwnSequencer(ControllerProfile p) {
    p.playsItsOwnSequence = true;
    for (const int8_t channel : kSmk37OpenPadChannels) p.pressureProvesPadsOn = (uint16_t)(p.pressureProvesPadsOn | 1u << channel);
    return p;
}

constexpr ControllerProfile withItsOwnSynthMode(ControllerProfile p) {
    p.hasItsOwnSynthMode = true;
    return p;
}

constexpr ControllerProfile withTheLink(ControllerProfile p) {
    p.followsTheMap = true;
    return p;
}

constexpr const char* kSmk420Names = "SMK-420|SMK420|SMK37 Instrument";
constexpr const char* kSmk37OpenNames = "SMK37 Open|SMK37 Pro Open|SMK37 Elite Open";

#define ALOOP_ROWS(t) (t).rows, (t).n
#define ALOOP_ARR(a) (a), sizeof(a) / sizeof((a)[0])
#define ALOOP_NONE nullptr, 0

inline constexpr ControllerProfile kProfiles[] = {
    makeProfile("APC Key 25", "09e8:0027", "APC Key 25|APCKey25", 0, nullptr, 0, apcRawStyle(), ALOOP_NONE, ALOOP_NONE, true, true,
        "native APC message set"),
    makeProfile("APC Key 25 mk2 control", "09e8:004e", "APC Key 25 mk2", 1, ALOOP_ROWS(kApcKey25Mk2ControlRows), akaiMk2Style(6), ALOOP_NONE, ALOOP_NONE, false, false,
        "APC layout, RGB grid, relative knobs"),
    makeProfile("APC Key 25 mk2 keys", "09e8:004e", "APC Key 25 mk2", 0, ALOOP_ARR(kApcKey25Mk2KeysRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed + sustain"),
    makeProfile("APC mini", "09e8:0028", "APC MINI|APC mini", 0, ALOOP_ROWS(kApcMiniRows), akaiMk1Style(), ALOOP_NONE, ALOOP_NONE, false, false,
        "8x8: APC grid rows 1-5, perform row 6, keys rows 7-8; track/scene buttons as APC"),
    makeProfile("APC mini mk2", "09e8:004f", "APC mini mk2", 0, ALOOP_ROWS(kApcMiniMk2Rows), akaiMk2Style(6), ALOOP_ARR(kApcMiniMk2Init), ALOOP_NONE, false, false,
        "8x8: APC grid rows 1-5, perform row 6, keys rows 7-8; track/scene buttons as APC"),
    makeProfile("APC40 mkII", "09e8:0029", "APC40 mkII", 0, ALOOP_ROWS(kApc40Mk2Rows), apc40Mk2Style(), ALOOP_ARR(kApc40Mk2Init), ALOOP_ARR(kApc40Mk2Exit), false, false,
        "APC 5x8 grid + scenes + track select as APC; clip stop = perform row; arm/solo/activator/A-B = keys in fourths; faders = FX slots"),
    makeProfile("MPK Mini mk3", "09e8:0049 09e8:1049", "MPK mini 3", 0, ALOOP_ROWS(kMpkMiniMk3Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "bank A loopers 1-8, bank B functions, knobs = FX slots"),
    makeProfile("MPK Mini Play mk3", "09e8:0050", "MPK mini Play mk3", 0, ALOOP_ROWS(kMpkMiniPlayRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion: keys, knobs, joystick bend"),
    makeProfile("MPK Mini mk2", "09e8:0045 09e8:0026", "MPKmini2", 0, ALOOP_ROWS(kMpkMiniMk2Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion: keys, knobs, joystick"),
    makeProfile("MPD218", "09e8:0034", "MPD218", 0, ALOOP_ROWS(kMpd218Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "bank A loopers 1-16, bank B loopers 17-20 + functions, bank C presets"),
    makeProfile("M-VAVE SMK-37 PRO", "4353:b64b", "SMK-37|SMK37", 0, ALOOP_ROWS(kSmk37Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "SMK-37 PRO and ELITE over USB and Bluetooth, factory preset: keys, knobs = FX slots, fader 4 picks what the pads do (drums, loopers 1-16, perform, arrange, sound)"),
    withTheLink(makeProfile("SMK-420", "", kSmk420Names, 0, ALOOP_ROWS(kLinkedKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "our own firmware on the SMK-37, over USB and Bluetooth: pads loopers 1-16; every other control as in docs/SMK-37.md; lights and screen follow the MC-420")),
    withItsOwnSequencer(makeProfile("M-VAVE SMK37 OPEN", "3654:7756", kSmk37OpenNames, 0, ALOOP_ROWS(kSmk37OpenRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "SMK-37 PRO and ELITE on M-VAVE's open firmware, over USB and Bluetooth: tracks 1 to 4 stay the keyboard's own; track 5 keys, wheels and pedal; the pads on track 8 loopers 1-16, 7 perform, 6 arrange, OCT + twice sound; faders of tracks 5-8 = FX slots 1-4")),
    makeProfile("M-VAVE SMK-37 SMKSYNTH", "", "SMKSYNTH|Felucca", 0, ALOOP_ROWS(kSmkSynthRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "SMK-37 PRO and ELITE on the SMKSYNTH firmware in its MIDI MODE, over USB and Bluetooth, any unedited MAP: pads loopers 1-16; hold REPEAT perform, SEQ arrange, FX sound; CHORD = SHIFT; knobs = FX slots; keys, wheels, pedal"),
    withItsOwnSynthMode(makeProfile("M-VAVE SMK-37 SMK-dee", "", "SMK-dee|Melodee", 0, ALOOP_ROWS(kSmkDeeRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "SMK-37 PRO and ELITE on the SMK-dee firmware in its MIDI controller mode (hold PATCH + PARA), over USB and Bluetooth: pad bank A loopers 1-16; pad bank B perform, arrange or sound, picked by fader 4 or a tap on SHIFT; knobs = FX slots; keys and wheels; its patterns follow our clock")),
    makeProfile("LPD8", "09e8:0075", "LPD8|LPD8 MIDI", 0, ALOOP_ROWS(kLpd8Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "pads loopers 1-8, knobs FX slots"),
    makeProfile("LPD8 mk2", "09e8:004c", "LPD8 mk2", 0, ALOOP_ROWS(kLpd8Mk2Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "NOTE mode loopers 1-8, CC mode functions, knobs FX slots"),
    makeProfile("Fire", "09e8:0043", "FL STUDIO FIRE|FIRE", 0, ALOOP_ROWS(kFireRows), fireStyle(), ALOOP_NONE, ALOOP_ARR(kFireExit), false, false,
        "4x16 RGB pads: left half APC grid rows 1-4, right half row 5, perform row and keys"),
    makeProfile("APC64", "09e8:0053", "APC64", 0, ALOOP_ROWS(kApc64Rows), akaiMk2Style(6), ALOOP_ARR(kApc64Init), ALOOP_NONE, false, false,
        "8x8 layout, track/scene buttons as APC, touch strips = FX slots"),
    makeProfile("MPK249 / MPK261", "09e8:0024 09e8:0025", "MPK249|MPK261", 0, ALOOP_ROWS(kMpk249Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "Ableton Live preset: 16 pads loopers, knobs APC knobs, faders FX slots, switches functions, transport"),
    makeProfile("MPK225", "09e8:0023", "MPK225", 0, ALOOP_ROWS(kMpk225Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "Ableton Live preset: 8 pads loopers, knobs APC knobs, transport"),
    makeProfile("MPD232", "09e8:0036", "MPD232", 0, ALOOP_ROWS(kMpd232Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "Ableton Live preset: 16 pads loopers, knobs, faders FX slots, switches functions"),
    makeProfile("MPD226", "09e8:0035", "MPD226", 0, ALOOP_ROWS(kMpd226Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "Ableton Live preset: 16 pads loopers, 4 knobs, 4 faders, 4 switches"),
    makeProfile("MPK mini Plus / IV", "09e8:0054 09e8:005d", "MPK mini Plus|MPK mini IV", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion until the pad and knob numbers are captured"),
    makeProfile("Push 1", "09e8:0015", "Ableton Push", 1, ALOOP_ROWS(kPush1Rows), push1Style(), ALOOP_NONE, ALOOP_NONE, false, false,
        "8x8 layout, encoders relative"),
    makeProfile("Launchpad", "1235:000e 1235:0020 1235:0036 1235:0037", "Launchpad S|Launchpad Mini|Launchpad", 0, ALOOP_ROWS(kLaunchpadMk1Rows), novationBicolourStyle(0),
        ALOOP_ARR(kLaunchpadMk1Reset), ALOOP_ARR(kLaunchpadMk1Reset), false, false,
        "8x8 layout, top row = track buttons, right column = scene/stop/clear/rec"),
    makeProfile("Launchpad MK2", "1235:0069", "Launchpad MK2", 0, ALOOP_ROWS(kLaunchpadMk2Rows), novationRgbStyle(),
        ALOOP_ARR(kLaunchpadMk2Init), ALOOP_ARR(kLaunchpadMk2Exit), false, false,
        "8x8 layout, top row = track buttons, right column = scene/stop/clear/rec"),
    makeProfile("Launchpad Pro", "1235:0051", "Launchpad Pro", 1, ALOOP_ROWS(kLaunchpadProRows), novationSoftBlinkStyle(),
        ALOOP_ARR(kLaunchpadProInit), ALOOP_ARR(kLaunchpadProExit), false, false,
        "8x8 layout, top = track, right = scene, left = perform column"),
    makeProfile("Launchpad X", "1235:0103", "Launchpad X|LPX", 1, ALOOP_ROWS(kLaunchpadXRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchpadXInit), ALOOP_ARR(kLaunchpadXExit), false, false,
        "8x8 layout, top row = track buttons, right column = scene/stop/clear/rec"),
    makeProfile("Launchpad Mini MK3", "1235:0113", "Launchpad Mini MK3|LPMiniMK3", 1, ALOOP_ROWS(kLaunchpadXRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchpadMiniMk3Init), ALOOP_ARR(kLaunchpadMiniMk3Exit), false, false,
        "8x8 layout, top row = track buttons, right column = scene/stop/clear/rec"),
    makeProfile("Launchpad Pro MK3", "1235:0123", "Launchpad Pro MK3|LPProMK3", 0, ALOOP_ROWS(kLaunchpadProMk3Rows), novationRgbStyle(),
        ALOOP_ARR(kLaunchpadProMk3Init), ALOOP_ARR(kLaunchpadProMk3Exit), false, false,
        "8x8 layout, shift = SHIFT, top = track, right = scene, left = perform column"),
    makeProfile("Launchkey Mini MK3 DAW", "1235:0102", "Launchkey Mini MK3", 1, ALOOP_ROWS(kLaunchkeyMiniMk3DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "16 pads, page 1 loopers 1-16, page 2 loopers 17-20 + functions; > toggles page"),
    makeProfile("Launchkey Mini MK3 keys", "1235:0102", "Launchkey Mini MK3", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch strip, sustain"),
    makeProfile("Launchkey Mini MK4 DAW", "1235:0141 1235:0142", "Launchkey Mini MK4", 1, ALOOP_ROWS(kLaunchkeyMiniMk4DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "16 pads paged (> toggles, up/down pick), encoders = APC knobs, Shift = SHIFT"),
    makeProfile("Launchkey Mini MK4 keys", "1235:0141 1235:0142", "Launchkey Mini MK4", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch strip, sustain"),
    makeProfile("Launchkey MK4 DAW", "1235:0143 1235:0144 1235:0145 1235:0146 1235:0147", "Launchkey MK4", 1, ALOOP_ROWS(kLaunchkeyMk4DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "16 pads paged, encoders = APC knobs, faders = FX slots, transport"),
    makeProfile("Launchkey MK4 keys", "1235:0143 1235:0144 1235:0145 1235:0146 1235:0147", "Launchkey MK4", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch wheel, sustain"),
    makeProfile("Launchkey MK2 InControl", "1235:007b 1235:007c 1235:007d", "Launchkey MK2", 1, ALOOP_ROWS(kLaunchkeyMk2Rows), launchkeyMk2Style(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "16 pads x 3 pages (loopers, perform, presets/inputs/shuffle); pots = APC knobs, faders = FX slots, fader buttons = APC track buttons, transport"),
    makeProfile("Launchkey MK2 keys", "1235:007b 1235:007c 1235:007d", "Launchkey MK2", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch wheel, sustain"),
    makeProfile("Launchkey Mini mk1/mk2 InControl", "1235:0035", "Launchkey Mini", 1, ALOOP_ROWS(kLaunchkeyMiniMk1Rows), novationBicolourStyle(0),
        ALOOP_ARR(kLaunchkeyMiniMk1On), ALOOP_ARR(kLaunchkeyMiniMk1Off), false, false,
        "16 bi-colour pads paged, lower round button = SHIFT, knobs = APC knobs"),
    makeProfile("Launchkey Mini mk1/mk2 keys", "1235:0035", "Launchkey Mini", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch wheel, sustain"),
    makeProfile("FLkey Mini DAW", "1235:013b", "FLkey Mini", 1, ALOOP_ROWS(kLaunchkeyMiniMk3DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "assumed Launchkey Mini MK3 protocol: 16 pads paged"),
    makeProfile("FLkey Mini keys", "1235:013b", "FLkey Mini", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch strip, sustain"),
    makeProfile("FLkey DAW", "1235:013d 1235:013e 1235:013f", "FLkey 37|FLkey 49|FLkey 61", 1, ALOOP_ROWS(kLaunchkeyMk3DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "assumed Launchkey MK3 protocol: 16 pads paged, pots, faders"),
    makeProfile("FLkey keys", "1235:013d 1235:013e 1235:013f", "FLkey 37|FLkey 49|FLkey 61", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch wheel, sustain"),
    makeProfile("Launch Control XL 3 DAW", "1235:0148 1235:0149 1235:014a 1235:014b 1235:014c 1235:014d 1235:014e 1235:014f", "LCXL3|Launch Control XL 3", 1, ALOOP_ROWS(kLaunchControlXl3Rows), novationSoftBlinkStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "DAW mode; button rows loopers (page up/down), faders FX slots, encoders APC knobs"),
    makeProfile("Launch Control 3 DAW", "1235:0157 1235:0158 1235:0159 1235:015a 1235:015b 1235:015c 1235:015d 1235:015e", "LC3|Launch Control 3", 1, ALOOP_ROWS(kLaunchControl3Rows), novationSoftBlinkStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "DAW mode; 8 buttons loopers 1-8 / page 2 functions, encoders FX slots"),
    makeProfile("Launchkey MK3 DAW", "1235:0134 1235:0135 1235:0136 1235:0137 1235:0140", "Launchkey MK3|LKMK3", 1, ALOOP_ROWS(kLaunchkeyMk3DawRows), novationRgbStyle(),
        ALOOP_ARR(kLaunchkeyDawOn), ALOOP_ARR(kLaunchkeyDawOff), false, false,
        "16 pads paged like Launchkey Mini, pots = APC knobs, faders = FX slots, transport"),
    makeProfile("Launchkey MK3 keys", "1235:0134 1235:0135 1235:0136 1235:0137 1235:0140", "Launchkey MK3|LKMK3", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, pitch wheel, sustain"),
    makeProfile("Launch Control XL", "1235:0061", "Launch Control XL", 0, ALOOP_ROWS(kLaunchControlXlRows), novationBicolourStyle(8),
        ALOOP_ARR(kLaunchControlXlInit), ALOOP_ARR(kLaunchControlXlExit), false, false,
        "factory template 1; faders = FX slots, buttons loopers (up/down = page)"),
    makeProfile("Launch Control", "1235:0034", "Launch Control", 0, ALOOP_ROWS(kLaunchControlRows), novationBicolourStyle(8),
        ALOOP_ARR(kLaunchControlInit), ALOOP_ARR(kLaunchControlXlExit), false, false,
        "factory template 1; pads loopers 1-8, knobs, arrows = shift/sustain/stop/clear"),
    makeProfile("nanoKONTROL2", "0944:0117", "nanoKONTROL2", 0, ALOOP_ROWS(kNanoKontrol2Rows), singleCcStyle(127), ALOOP_ARR(kNanoKontrol2DumpRequest), ALOOP_NONE, false, false,
        "S/M/R buttons loopers 1-20 + functions, faders FX slots, transport; LED mode set to External in RAM at open", nanoKontrol2ExternalLeds),
    makeProfile("nanoPAD2", "0944:0116", "nanoPAD2", 0, ALOOP_ROWS(kNanoPad2Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "scene 1 loopers 1-16, scene 2 loopers 17-20 + functions, scene 3 presets"),
    makeProfile("Korg keyboard", "0944:0115 0944:0121 0944:0111 0944:0122 0944:0135 0944:0136 0944:0137 0944:0133", "nanoKEY2|microKEY|nanoKEY Studio", 0, ALOOP_ARR(kKeyboardRows), noLeds(),
        ALOOP_NONE, ALOOP_NONE, false, false, "keyboard companion"),
    makeProfile("MiniLab mkII", "1c75:0289", "MiniLab mkII", 0, ALOOP_ROWS(kMiniLabMk2Rows), arturiaSysexStyle(), ALOOP_NONE, ALOOP_NONE, false, false,
        "pads 1-8 loopers, pads 9-16 functions, keys"),
    makeProfile("MiniLab 3", "1c75:020b 1c75:220b", "Minilab3|MiniLab 3", 0, ALOOP_ROWS(kMiniLab3Rows), arturiaRgbStyle(kMiniLab3LedPrefix, sizeof kMiniLab3LedPrefix),
        ALOOP_ARR(kMiniLab3Init), ALOOP_ARR(kMiniLab3Exit), false, false,
        "DAW mode; bank A loopers 1-8, bank B functions, encoders FX slots, RGB pads"),
    makeProfile("BeatStep", "1c75:0206", "Arturia BeatStep|BeatStep", 0, ALOOP_ROWS(kBeatStepRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "bottom pads loopers 1-8, top pads functions, top knobs FX slots"),
    makeProfile("KeyLab Essential mk3", "1c75:024c 1c75:028c 1c75:02cc", "KeyLab Essential 49 mk3|KeyLab Essential 61 mk3|KeyLab Essential 88 mk3|KeyLab Essential mk3", 0,
        ALOOP_ROWS(kKeyLabEssentialMk3Rows), arturiaRgbStyle(kKeyLabEssentialMk3LedPrefix, sizeof kKeyLabEssentialMk3LedPrefix),
        ALOOP_ARR(kKeyLabEssentialMk3Init), ALOOP_ARR(kKeyLabEssentialMk3Exit), false, false,
        "DAW mode; pad bank A loopers 1-8, bank B functions, faders FX slots, encoders APC knobs, transport"),
    makeProfile("KeyLab mkII DAW", "1c75:024b 1c75:028b 1c75:02cb", "KeyLab mkII", 1, ALOOP_ROWS(kKeyLabMk2DawRows), noLeds(),
        ALOOP_ARR(kKeyLabLiveOn), ALOOP_ARR(kKeyLabLiveOff), false, false,
        "DAW mode; 16 pads loopers, mute row loopers 17-20 + FX, select row SHIFT/sustain/clear/microrepeat, faders FX slots"),
    makeProfile("KeyLab mkII keys", "1c75:024b 1c75:028b 1c75:02cb", "KeyLab mkII", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, wheels, sustain"),
    makeProfile("KeyLab Essential mk1 DAW", "1c75:024a 1c75:028a 1c75:02ca", "KeyLab Essential", 1, ALOOP_ROWS(kKeyLabEssentialMk1DawRows), noLeds(),
        ALOOP_ARR(kKeyLabLiveOn), ALOOP_ARR(kKeyLabLiveOff), false, false,
        "DAW mode; 8 pads loopers 1-8, faders FX slots, encoders APC knobs, transport"),
    makeProfile("KeyLab Essential mk1 keys", "1c75:024a 1c75:028a 1c75:02ca", "KeyLab Essential", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, wheels, sustain"),
    makeProfile("KeyStep 37", "", "KeyStep 37", 0, ALOOP_ROWS(kKeyStep37Rows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion; white and blue knob banks = FX slots"),
    makeProfile("Arturia keyboard", "1c75:0288 1c75:0204 1c75:0218 1c75:0287", "KeyStep 32|KeyStep Pro|BeatStep Pro|MiniLab", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion"),
    makeProfile("X-TOUCH MINI", "1397:00b3", "X-TOUCH MINI", 0, ALOOP_ROWS(kXTouchMiniRows), xTouchStyle(), ALOOP_ARR(kXTouchMiniInit), ALOOP_NONE, false, false,
        "layer A: top buttons loopers 1-8, bottom functions; layer B more loopers; encoders FX"),
    makeProfile("Push 2", "2982:1967", "Ableton Push 2|Push 2", 0, ALOOP_ROWS(kPush2Rows), push2Style(), ALOOP_ARR(kPush2Init), ALOOP_NONE, false, false,
        "8x8 layout, upper row = track buttons, scene column, encoders relative"),
    makeProfile("Alesis VI", "13b2:0083 13b2:0084 13b2:0085", "VI25|VI49|VI61", 0, ALOOP_ROWS(kAlesisViRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keys, 16 pads loopers 1-16, knobs FX slots, transport"),
    makeProfile("Alesis V", "13b2:0086 13b2:0087 13b2:0088 13b2:00b0 13b2:00b1 13b2:00a2", "V25|V49|V61|VMini", 0, ALOOP_ROWS(kAlesisVRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keys, pads loopers 1-8, knobs FX slots"),
    makeProfile("Komplete Kontrol A/M", "17cc:1730 17cc:1740 17cc:1750 17cc:1860", "KOMPLETE KONTROL", 0, ALOOP_ARR(kKeyboardKeysOnlyRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion: keys, wheels, sustain (knobs need NI software)"),
    makeProfile("Nektar Impact / GX / SE", "2467:2016 2467:2015 2467:2017 2467:2018 2467:2012 2467:2019 2467:2033 2467:2034 2467:2006 2467:2035", "Impact LX|Impact GX|Nektar SE|Impact", 0,
        ALOOP_ARR(kKeyboardKeysOnlyRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false, "keyboard companion: keys, wheels, sustain"),
    makeProfile("Roland A-PRO", "0582:010f 0582:0110", "A-PRO", 1, ALOOP_ROWS(kRolandAProRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keys, knobs APC knobs, sliders FX slots, transport, S1 SHIFT, S2 sustain"),
    makeProfile("Oxygen Pro DAW", "0763:0038 0763:0039 0763:003a 0763:003c", "Oxygen Pro 25|Oxygen Pro 49|Oxygen Pro 61|Hammer 88 Pro", 2, ALOOP_ROWS(kOxygenProDawRows), oxygenStyle(),
        ALOOP_ARR(kOxygenProInit), ALOOP_ARR(kOxygenProExit), false, false,
        "DAW mode on port 3: 16 pads loopers, fader buttons loopers 17-20 + FX, faders FX slots, knobs APC knobs"),
    makeProfile("Oxygen Pro keys", "0763:0038 0763:0039 0763:003a 0763:003c", "Oxygen Pro 25|Oxygen Pro 49|Oxygen Pro 61|Hammer 88 Pro", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, wheels, sustain"),
    makeProfile("Oxygen Pro Mini DAW", "0763:103b", "Oxygen Pro Mini", 2, ALOOP_ROWS(kOxygenProMiniDawRows), oxygenStyle(),
        ALOOP_ARR(kOxygenProInit), ALOOP_ARR(kOxygenProExit), false, false,
        "DAW mode on port 3: 8 pads loopers 1-8, knobs APC knobs"),
    makeProfile("Oxygen Pro Mini keys", "0763:103b", "Oxygen Pro Mini", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, wheels, sustain"),
    makeProfile("Code series DAW", "0763:3104 0763:3105 0763:3106", "Code 25|Code 49|Code 61", 2, ALOOP_ROWS(kMackieRows), singleCcStyle(127), ALOOP_NONE, ALOOP_NONE, false, false,
        "Mackie mode on port 3: arm/mute/solo/select rows = loopers and functions, faders FX slots"),
    makeProfile("Code series keys", "0763:3104 0763:3105 0763:3106", "Code 25|Code 49|Code 61", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keybed, wheels, sustain"),
    makeProfile("M-Audio keyboard", "0763:3111 0763:3110", "Keystation Mini 32|Keystation 49", 0, ALOOP_ARR(kKeyboardRows), noLeds(), ALOOP_NONE, ALOOP_NONE, false, false,
        "keyboard companion"),
};
constexpr size_t kProfileCount = sizeof kProfiles / sizeof kProfiles[0];

#undef ALOOP_ROWS
#undef ALOOP_ARR
#undef ALOOP_NONE

inline const ControllerProfile& genericProfile() {
    static const ControllerProfile p = makeProfile("unrecognised", "", "", 0, nullptr, 0, apcRawStyle(), nullptr, 0, nullptr, 0, true, true,
        "raw APC message set + control map");
    return p;
}

inline bool usbIdListed(const char* list, const char* id) {
    const size_t n = strlen(id);
    if (!n) return false;
    for (const char* p = list; *p; ) {
        while (*p == ' ') p++;
        const char* e = p;
        while (*e && *e != ' ') e++;
        if ((size_t)(e - p) == n && strncmp(p, id, n) == 0) return true;
        p = e;
    }
    return false;
}

inline size_t nameMatchLength(const char* list, const char* name) {
    size_t best = 0;
    if (!name || !*name) return 0;
    for (const char* p = list; *p; ) {
        const char* e = strchr(p, '|');
        const size_t len = e ? (size_t)(e - p) : strlen(p);
        char needle[64];
        if (len > 0 && len < sizeof needle) {
            memcpy(needle, p, len);
            needle[len] = 0;
            if (strstr(name, needle) && len > best) best = len;
        }
        if (!e) break;
        p = e + 1;
    }
    return best;
}

inline size_t profilesForIdentity(const char* usbId, const char* cardName, const ControllerProfile** out, size_t max) {
    size_t n = 0;
    for (const ControllerProfile& p : kProfiles) if (n < max && usbIdListed(p.usbIds, usbId)) out[n++] = &p;
    if (n) return n;
    const ControllerProfile* best = nullptr;
    size_t bestLen = 0;
    for (const ControllerProfile& p : kProfiles) {
        const size_t len = nameMatchLength(p.cardNames, cardName);
        if (len > bestLen) { best = &p; bestLen = len; }
    }
    if (!best) return 0;
    for (const ControllerProfile& p : kProfiles) if (n < max && strcmp(p.usbIds, best->usbIds) == 0 && strcmp(p.cardNames, best->cardNames) == 0) out[n++] = &p;
    return n;
}

struct MidiInterface {
    const char* name;
    const char* usbIds;
    const char* cardNames;
};

inline constexpr MidiInterface kMidiInterfaces[] = {
    { "Blokas Pisound", "", "pisound" },
    { "Roland UM-ONE", "0582:012a", "UM-ONE" },
    { "CH345 USB MIDI cable", "1a86:752d", "USB2.0-MIDI|CH345" },
    { "M-Audio MIDISPORT and Uno", "", "MIDISPORT|USB Uno MIDI" },
    { "iConnectivity mio", "", "iConnectivity|mioXM|mioXL|mio10" },
    { "ESI M4U", "", "M4U eX|M4U XL" },
    { "Yamaha UX16", "", "UX16" },
    { "MOTU micro lite and MIDI Express", "", "micro lite|MIDI Express|FastLane" },
    { "Class-compliant MIDI interface", "", "MIDI Interface" },
    { "Focusrite Scarlett with DIN MIDI", "", "Scarlett 4i4|Scarlett 8i6|Scarlett 18i8|Scarlett 18i20|Scarlett 2i4" },
    { "Behringer UMC with DIN MIDI", "", "UMC204HD|UMC404HD|UMC1820" },
    { "Steinberg UR with DIN MIDI", "", "UR22|UR44|UR242|UR24C" },
    { "ALSA virtual MIDI", "", "VirMIDI|Virtual MIDI" },
};

constexpr ProfileRow kMidiInterfaceRows[] = {
    keys(kAnyChannel),
    bendTo(kAnyChannel, kApcModWheelCc),
    ccTo(kAnyChannel, kSustainCc, kSustainCc),
};

inline const ControllerProfile& midiInterfaceProfile() {
    static const ControllerProfile p = makeProfile("MIDI interface (DIN in)", "", "", 0, kMidiInterfaceRows,
        sizeof kMidiInterfaceRows / sizeof kMidiInterfaceRows[0], noLeds(), nullptr, 0, nullptr, 0, false, false,
        "DIN in plays the keybed: notes on every channel, sustain, pitch bend as the mod wheel");
    return p;
}

constexpr ProfileRow kAnyKeyboardRows[] = {
    keys(kAnyChannel),
    bendTo(kAnyChannel, kApcAbsolutePitchCc),
    ccTo(kAnyChannel, 1, kApcSynthModulationCc),
    ccTo(kAnyChannel, kSustainCc, kSustainCc),
};

inline const ControllerProfile& bluetoothMidiProfile() {
    static const ControllerProfile p = makeProfile("Bluetooth MIDI (no profile)", "", "", 0, kAnyKeyboardRows,
        sizeof kAnyKeyboardRows / sizeof kAnyKeyboardRows[0], noLeds(), nullptr, 0, nullptr, 0, false, false,
        "any Bluetooth MIDI keyboard: keys on every channel, both wheels and the pedal play; the rest is taught on the portal page");
    return p;
}

inline const ControllerProfile& bleProfileFor(const char* advertised) {
    size_t best = 0;
    const ControllerProfile* found = nullptr;
    for (const ControllerProfile& p : kProfiles) {
        const size_t len = nameMatchLength(p.cardNames, advertised);
        if (len > best) { best = len; found = &p; }
    }
    return found ? *found : bluetoothMidiProfile();
}

inline std::string bleTaughtName(const ControllerProfile& profile, const char* advertised) { return &profile == &bluetoothMidiProfile() ? plainName(advertised) : profile.name; }

inline int blePasskeyByName(const char* advertised) {
    const bool pairsWithoutPasskey = nameMatchLength(kSmk37OpenNames, advertised) > 0;
    return !pairsWithoutPasskey && (nameMatchLength("SMK-37|SMK37", advertised) > 0 || nameMatchLength(kSmk420Names, advertised) > 0) ? 123456 : -1;
}

inline const ControllerProfile& linkedKeyboardProfile() {
    return *std::find_if(std::begin(kProfiles), std::end(kProfiles), [](const ControllerProfile& p) { return p.followsTheMap; });
}

inline bool bleNameHasProfile(const char* advertised) { return &bleProfileFor(advertised) != &bluetoothMidiProfile(); }

inline bool identityIsMidiInterface(const char* usbId, const char* cardName) {
    for (const MidiInterface& m : kMidiInterfaces)
        if (usbIdListed(m.usbIds, usbId) || nameMatchLength(m.cardNames, cardName) > 0) return true;
    return false;
}

inline bool readCardUsbId(int card, char* id, size_t len, const std::string& procRoot = "/proc/asound") {
    char path[64];
    snprintf(path, sizeof path, "/card%d/usbid", card);
    FILE* f = fopen((procRoot + path).c_str(), "r");
    if (!f) return false;
    const bool got = fgets(id, (int)len, f) != nullptr;
    fclose(f);
    if (!got) return false;
    for (char* c = id; *c; c++) if (*c == '\n' || *c == '\r') { *c = 0; break; }
    return true;
}

inline bool readCardName(int card, char* name, size_t len, const std::string& procRoot = "/proc/asound") {
    FILE* f = fopen((procRoot + "/cards").c_str(), "r");
    if (!f) return false;
    char line[256];
    bool found = false;
    name[0] = 0;
    while (fgets(line, sizeof line, f)) {
        int idx = -1;
        if (sscanf(line, " %d [", &idx) != 1 || idx != card) continue;
        const char* open = strchr(line, '[');
        const char* colon = strstr(line, "]: ");
        if (open && colon) snprintf(name, len, "%.*s %s", (int)(colon - open - 1), open + 1, colon + 3);
        if (fgets(line, sizeof line, f)) {
            size_t have = strlen(name);
            if (have + 1 < len) name[have++] = ' ';
            for (const char* c = line; *c && have + 1 < len; c++) name[have++] = *c;
            name[have] = 0;
        }
        found = true;
        break;
    }
    fclose(f);
    for (char* c = name; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    return found;
}

inline size_t profilesForCard(int card, const ControllerProfile** out, size_t max, const std::string& procRoot = "/proc/asound") {
    char id[32] = {0};
    char name[256] = {0};
    const bool haveId = readCardUsbId(card, id, sizeof id, procRoot);
    const bool haveName = readCardName(card, name, sizeof name, procRoot);
    if (!haveId && !haveName) return 0;
    const size_t n = profilesForIdentity(id, name, out, max);
    if (n || max == 0 || !identityIsMidiInterface(id, name)) return n;
    out[0] = &midiInterfaceProfile();
    return 1;
}

inline bool cardIsMidiInterfaceIn(const std::string& procRoot, int card) {
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    return profilesForCard(card, found, kMaxProfilesPerCard, procRoot) == 1 && found[0] == &midiInterfaceProfile();
}

inline bool cardIsKnownControllerIn(const std::string& procRoot, int card) {
    const ControllerProfile* found[kMaxProfilesPerCard] = {};
    return profilesForCard(card, found, kMaxProfilesPerCard, procRoot) > 0 && found[0] != &midiInterfaceProfile();
}

inline bool cardIsMidiInterface(int card) { return cardIsMidiInterfaceIn("/proc/asound", card); }
inline bool cardIsKnownController(int card) { return cardIsKnownControllerIn("/proc/asound", card); }

inline std::vector<int> controlCardsToBind(const std::string& clockReceiverMatch, const std::string& procRoot = "/proc/asound") {
    const int clockReceiver = clockReceiverMatch.empty() ? -1 : cardIndexNamed(clockReceiverMatch, procRoot);
    std::vector<int> out;
    for (int card : rawMidiCards(procRoot)) {
        if (card == clockReceiver || std::find(out.begin(), out.end(), card) != out.end()) continue;
        const ControllerProfile* found[kMaxProfilesPerCard] = {};
        if (profilesForCard(card, found, kMaxProfilesPerCard, procRoot) > 0) out.push_back(card);
    }
    return out;
}

}
#endif

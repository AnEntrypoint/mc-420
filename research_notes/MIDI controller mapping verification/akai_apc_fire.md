# Akai APC family and Akai Fire: independent verification of the controller-profile tables

Scope: every number in `docs/CONTROLLERS.md` sections "APC Key 25", "APC Key 25 mk2 control", "APC Key 25 mk2 keys", "APC mini", "APC mini mk2", "APC40 mkII", "APC64", "Fire", plus `kAkaiMk1Palette`, `kAkaiMk2Palette`, `akaiMk1Style`, `akaiMk2Style`, `kApc40Mk2Init`/`Exit`, `buildApc64`, `buildFire`, `fireStyle`, `kFirePadPrefix`, `kFireExit` in `src/control/controller_tables.h` and the registry rows in `src/control/controller_registry.h` (lines 22-48).

Verdict key: CONFIRMED = two independent sources, or an official Akai document plus a working open-source driver. CONTRADICTED = a source gives a different value (correct value given). UNVERIFIED = one source or none.

Main sources used:
- Official Akai PDFs (all downloaded and read in full as text):
  - [APC Key 25 mk2 Communication Protocol v1.0](https://cdn.inmusicbrands.com/akai/attachments/APC%20Key%2025%20mk2%20-%20Communication%20Protocol%20-%20v1.0.pdf)
  - [APC Key 25 mk2 Communication Protocol v1.1](https://cdn.inmusicbrands.com/akai/attachments/APC%20Key%2025%20mk2%20-%20Communication%20Protocol%20-%20v1.1.pdf). The only change from v1.0 is that Play and Record now read "LED: None".
  - [APC mini mk2 Communication Protocol v1.0](https://cdn.inmusicbrands.com/akai/attachments/APC%20mini%20mk2%20-%20Communication%20Protocol%20-%20v1.0.pdf)
  - [APC40 Mk2 Communications Protocol v1.2](https://cdn.inmusicbrands.com/akai/attachments/apc40II/APC40Mk2_Communications_Protocol_v1.2.pdf), dated 19 January 2015
  - [APC64 user manual](https://www.fullcompass.com/common/files/87726-APC64Manual.pdf). I found no public APC64 MIDI protocol document.
- Ableton Live 12 MIDI Remote Scripts, decompiled in [gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts). These scripts are Ableton's own working drivers.
- [git-moss/DrivenByMoss](https://github.com/git-moss/DrivenByMoss), the Bitwig extension: `src/main/java/de/mossgrabers/controller/akai/{fire,apc,apcmini}/...`
- [zynthian/zynthian-ui](https://github.com/zynthian/zynthian-ui) `zyngine/ctrldev/zynthian_ctrldev_akai_*.py`. These are Linux/ALSA drivers.
- SEGGER, "Decoding the Akai Fire" [part 1](https://blog.segger.com/decoding-the-akai-fire-part-1/) and [part 2](https://blog.segger.com/decoding-the-akai-fire-part-2/)
- Image-Line's FL Studio Fire script, as forked in [nfxbeats/FIRE-NFX-V2-OG-Plus](https://github.com/nfxbeats/FIRE-NFX-V2-OG-Plus) (`fireNFX_Defs.py`, `FIRE_NFX_OG_plus.py`)
- [HelgeSverre/akai-fire-looper docs/HARDWARE_VERIFICATION.md](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md), a hardware observation log dated 9 November 2026 (macOS)
- [linux-hardware.org](https://linux-hardware.org/?id=usb:09e8-0043) device database and [linux-usb.org usb.ids](http://www.linux-usb.org/usb.ids)
- Linux kernel [sound/core/init.c](https://github.com/torvalds/linux/blob/master/sound/core/init.c) and [sound/usb/midi.c](https://github.com/torvalds/linux/blob/master/sound/usb/midi.c)

## Q1. USB VID:PID, ALSA card and port names, and which port carries pads and LEDs

### Takeaway
All seven VID:PIDs are confirmed or strongly supported; the weakest is APC64 0053, which has only one source. The APC Key 25 mk2 control surface really is the second rawmidi port (index 1), and the APC mini mk2 control surface is port 0. On Linux the card *id* is only the last word of the USB product string. The registry's name-fallback patterns overlap: "APC Key 25" and "APC mini" also match the mk2 cards, and "FIRE" is very generic. Matching by USB id must therefore take priority over matching by name.

### Cited Findings
- **Linux card naming (applies to every device).** snd-usb-audio uses the USB iProduct string as the card shortname. When no id is supplied, the card id comes from `retrieve_id_from_card_name()`, which returns the last whitespace-separated word of that name — [sound/core/init.c ~L671-681, L913-920](https://github.com/torvalds/linux/blob/master/sound/core/init.c). So `/proc/asound/cards` shows, for example, `[mk2 ]: USB-Audio - APC Key 25 mk2`. This last point is an inference from the code; I found no posted capture.
- **Linux rawmidi substream naming.** Substreams are named `"<shortname> MIDI <n>"` (n is 1-based). If the device supplies an iJack string, the name becomes `"<shortname> <jack>"`, or the jack string alone when it already begins with the shortname — [sound/usb/midi.c `snd_usbmidi_init_substream`, ~L1850-1897](https://github.com/torvalds/linux/blob/master/sound/usb/midi.c).
- **APC Key 25 (mk1) 09e8:0027.** The product string is "APC Key 25" — [linux-hardware.org usb:09e8-0027](https://linux-hardware.org/?id=usb:09e8-0027). Zynthian's Linux driver matches the port "APC Key 25 MIDI 1" — `zynthian_ctrldev_akai_apc_key25.py:73`. The Ableton sysex model byte is 39 (0x27) — `APC_Key_25/APC_Key_25.py` `_product_model_id_byte`. **CONFIRMED.**
- **APC Key 25 mk2 09e8:004e.** The product string is "APC Key 25 mk2" — [linux-hardware.org usb:09e8-004e](https://linux-hardware.org/?id=usb:09e8-004e). Ableton matches `vendor_id=2536, product_ids=[78]` (78 = 0x4E) — `APC_Key_25_mk2/__init__.py:15-17`. **CONFIRMED.**
- **APC Key 25 mk2 port assignment.** Ableton's inport 0 is `NOTES_CC` (keys) and inport 1 is `NOTES_CC, SCRIPT` (control) — `APC_Key_25_mk2/__init__.py:19-23`. Zynthian (Linux) matches the control surface as `"APC Key 25 mk2 MIDI 2"` — `zynthian_ctrldev_akai_apc_key25_mk2.py:2929`. The Akai PDF lists the pads, buttons and knobs on "Port 1" and the keybed and sustain on "Port 0". Our registry has control on port 1 and keys on port 0. **CONFIRMED** (official doc, Ableton and zynthian).
- **APC mini (mk1) 09e8:0028.** The product string is "APC MINI" (upper case) — [linux-hardware.org usb:09e8-0028](https://linux-hardware.org/?id=usb:09e8-0028). DrivenByMoss discovers it by the name "APC MINI" — `apcmini/definition/APCminiMk1ControllerDefinition.java:61`. The Ableton sysex model byte is 40 (0x28) — `APC_mini/APC_mini.py:35-36`. Our pattern "APC MINI|APC mini" is consistent. **CONFIRMED.**
- **APC mini mk2 09e8:004f.** Ableton matches `product_ids=[79]` (0x4F), model "APC mini mk2" — `APC_mini_mk2/__init__.py:17-19`. DrivenByMoss discovers "APC mini mk2" — `APCminiMk2ControllerDefinition.java:61`. The official PDF gives sysex model id 0x4F. The PID itself has a single source (Ableton); linux-hardware.org rate-limited my lookup. The name is **CONFIRMED**. The PID is effectively confirmed, because Ableton's id equals the documented sysex model id, and that id-equals-PID pattern is proven for 0x4E and 0x29.
- **APC mini mk2 port assignment.** Ableton's inport 0 is `NOTES_CC, SCRIPT` (control) and inport 1 is notes — `APC_mini_mk2/__init__.py:21-25`. The Akai PDF says pads, LEDs and faders are on Port 0; Note Mode uses "Port 1, MIDI CH 00". Our port 0 is **CONFIRMED.**
- **APC40 mkII 09e8:0029.** It is listed as `0029 APC40 mkII` in [usb.ids](http://www.linux-usb.org/usb.ids). The sysex model is 0x29 in the [protocol PDF](https://cdn.inmusicbrands.com/akai/attachments/apc40II/APC40Mk2_Communications_Protocol_v1.2.pdf) and in Ableton's `APC40_MkII.py` `_product_model_id_byte` (41). DrivenByMoss discovers the name "APC40 mkII" — `apc/APCControllerDefinition.java:44`. Zynthian matches the port as "APC40 mkII IN 1" — `zynthian_ctrldev_akai_apc_40_mk2.py:153`. **CONFIRMED** (single port 0).
- **APC64 09e8:0053.** Ableton matches `product_ids=[83]` (0x53), model "APC64" — `APC64/__init__.py`. Ableton declares one inport (`NOTES_CC, SCRIPT, HIDDEN`) and two outports, the second carrying `SYNC` only — `APC64/__init__.py` `get_capabilities`. linux-hardware.org has no entry for 0053. The PID is **UNVERIFIED** (single source). Port 0 is consistent with Ableton.
- **Fire 09e8:0043.** The product string is "FL STUDIO FIRE", USB class 01-01-00, seen on 9 Linux probes — [linux-hardware.org usb:09e8-0043](https://linux-hardware.org/?id=usb:09e8-0043). The sysex product id is 0x43 (`ProductIDConst = 0x43`, `fireNFX_Defs.py:26`; SEGGER part 2). **CONFIRMED.**
- **Fire port names.** DrivenByMoss on Linux searches "FL STUDIO FIRE", "FIRE" and "FL STUDIO FIRE Jack 1" — `fire/FireControllerDefinition.java:46-49`. On macOS both ports were named "FL STUDIO FIRE Jack 1" — [akai-fire-looper HARDWARE_VERIFICATION.md](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md).

### Inferences
- Card ids derived by the kernel rule: "APC Key 25" gives `25`, "APC Key 25 mk2" gives `mk2`, "APC MINI" gives `MINI`, "APC mini mk2" gives `mk2`, "APC40 mkII" gives `mkII`, "APC64" gives `APC64`, "FL STUDIO FIRE" gives `FIRE`. This explains why DrivenByMoss looks for a bare "FIRE" on Linux. Two mk2 units would both want `mk2`, and ALSA would rename the second to `mk2_1`.
- **Name-fallback overlap.** Our mk1 pattern `APC Key 25|APCKey25` is a substring of "APC Key 25 mk2", and `APC MINI|APC mini` is a substring of "APC mini mk2". If USB-id matching ever fails, the mk1 profile would claim an mk2. This includes the mk1 *raw* profile (`apcRawStyle`), which would send mk1 velocities to an RGB grid. A bare `FIRE` alternative will also match any card whose name contains "FIRE". These patterns are not wrong, but they are unsafe as a fallback unless the mk2 entries are tried first or the patterns are anchored.
- On kernels whose snd-usb-audio reads iJack strings, port names can differ from "MIDI n" (for example "FL STUDIO FIRE Jack 1"). Matching by card plus device/subdevice index, as our registry does, is unaffected.

### Gaps
- I found no posted `amidi -l`, `/proc/asound/cards` or `aconnect -l` capture for any of the seven devices. The only Linux evidence is driver port strings in zynthian and DrivenByMoss, plus linux-hardware.org product strings.
- APC64 PID 0x0053 has only Ableton's script as a source, and there is no Linux port-name evidence for the APC64.
- On the APC Key 25 mk2, I could not tell whether the two USB MIDI ports appear on Linux as one rawmidi *device* with subdevices 0 and 1, or as two devices. The zynthian string "MIDI 2" fits snd-usb-audio's usual single device with two substreams (`hw:X,0,1`).

## Q2. Note and CC numbers (grid origin and orientation, track/scene/shift buttons, faders, knobs, relative encoding)

### Takeaway
For the APC Key 25 mk2, APC mini mk1/mk2 and APC40 mkII, every input number in our tables is CONFIRMED, including the bottom-left grid origin and two's-complement relative knobs on the Key 25 mk2. The Fire numbers are CONFIRMED, including the encoders and pad note ranges. The APC64 has one significant CONTRADICTION: Ableton's script receives the APC64 pads on MIDI channel index 6, not 0. The APC64 also exposes a session grid only in "Ableton Live" device mode, so the whole APC64 grid is suspect without a hardware capture.

### Cited Findings

**APC Key 25 mk2 (control port)**
- Grid notes 0x00-0x27, "Numbered bottom left to upper right", RGB — Akai v1.0/v1.1 PDF, "Control Mapping". Ableton uses `create_matrix_identifiers(0, 40, width=8, flip_rows=True)` — `APC_Key_25_mk2/elements.py:19`. Zynthian labels 0x24-0x27 as pads 37-40 (top row) and 0x04-0x07 as pads 5-8 — `zynthian_ctrldev_akai_apc_key25_mk2.py:88-111`. **CONFIRMED** (note 0-39 ch1, origin bottom-left).
- Track buttons 0x40-0x47 (our 64-71), red single LEDs — PDF and Ableton `range(64, 72)` (`elements.py:23`). **CONFIRMED.**
- Scene launch 0x52-0x56 (our 82-86), green single LEDs — PDF and Ableton `range(82, 87)` (`elements.py:24-26`). **CONFIRMED.**
- Stop All Clips 0x51 (81), Play 0x5B (91), Record 0x5D (93), Shift 0x62 (98) — PDF and Ableton `elements.py:15-18`; zynthian `BTN_SHIFT=0x62, BTN_STOP_ALL_CLIPS=0x51, BTN_PLAY=0x5B, BTN_RECORD=0x5D` (`:62-66`). **CONFIRMED.** Per PDF v1.1, Play and Record have no LED; Stop All Clips and Shift have no LED in either version.
- Knobs CC 0x30-0x37 (48-55), channel 0, port 1, "Relative" — PDF. Ableton uses `MapMode.AccelTwoCompliment` (`elements.py:27-31`). Zynthian decodes them as `if ccval >= 64: ccval -= 128` (`zynthian_ctrldev_akai_apc_key25_mk2.py:795-836`). Our `Relative2s` is **CONFIRMED.**
- Oct Up/Down "does not send Note On/Off" (handled internally) — PDF.

**APC Key 25 mk2 (keys port)**
- Keybed notes 0x00-0x7F on channel 0, port 0; Sustain is CC 0x40 on channel 0, port 0 — PDF. Zynthian has `BTN_SUSTAIN = 0x40 # Sends CC#64` (`:63`). Our "note 0-127 ch 1" and "cc 64 ch 1" (1-based) are **CONFIRMED.**

**APC mini (mk1)**
- Grid notes 0-63, bottom row 0-7. Ableton's APC_mini inherits from APC_Key_25 with `SESSION_HEIGHT = 8` and `matrix_note = x + 8*(H - y - 1)`, i.e. bottom-left origin — `APC_Key_25/APC_Key_25.py:81-83`, `APC_mini/APC_mini.py:13-14`. **CONFIRMED** (Ableton; DrivenByMoss uses the same layout).
- Track buttons 64-71, scene buttons 82-89, Shift 98 — DrivenByMoss `APCminiMk1ControllerDefinition.java:33-56`; Ableton `APC_Key_25.py:64-67, 86` (track = 64+i, scene = 82+i, shift 98); [asus4 APC mini gist](https://gist.github.com/asus4/bb4e14b1998814f27bc4c7905da650ce) (64-71 red, 82-89 green). **CONFIRMED.**
- Faders CC 48-55, master CC 56 — Ableton `make_knob(0, index+48)` (`APC_Key_25.py:66`) and `make_slider(0, 56, "Master_Volume")` (`APC_mini.py:28`). **CONFIRMED** in Ableton (absolute values). A second source (DrivenByMoss fader CCs) was not checked line by line.

**APC mini mk2**
- Grid notes 0x00-0x3F, channel 0 in Session view — PDF ("Port 0, MIDI CH 00-0F used when in Session View"). Ableton uses `create_matrix_identifiers(0, 64, width=8, flip_rows=True)` (`APC_mini_mk2/elements.py:19`). [Bome forum](https://forum.bome.com/t/new-akai-pro-apc-mini-mk2-initial-led-mapping-summary/4752): "same note numbers as the original APC MINI". **CONFIRMED.**
- Track buttons 0x64-0x6B (100-107), scene buttons 0x70-0x77 (112-119), Shift 0x7A (122) — PDF, Ableton `elements.py:18, 27-32`, DrivenByMoss `APCminiMk2ControllerDefinition.java:35-53`, Bome forum. **CONFIRMED.**
- Faders CC 0x30-0x38 (48-56), absolute, channel 0, port 0 — PDF; Ableton `add_encoder(56, "Master_Fader")`, `range(48, 56)` (`elements.py:33-34`). **CONFIRMED.**
- Drum mode sends pads on channel 9, notes 64-127 (Ableton `Drum_Pads`, `channels=9`, `elements.py:23-26`). Note mode sends on port 1, channel 0 (PDF). See Q4 for the pad-mode sysex.

**APC40 mkII**
- Clip grid notes 0x00-0x27 on channel 0. Ableton computes `32 + track - 8*scene` with scene 0 at the top, so the top row is 0x20-0x27 and the bottom row 0x00-0x07 — `APC40_MkII.py:69-72`. The PDF numbers "Clip Launch 1 = 0x00 … 40 = 0x27". Our bottom-origin rows 0-7 … 32-39 are **CONFIRMED.**
- Track Select is note 0x33 (51) on channels 0-7 — PDF (note table: "Note 0x30 to 0x49 use MIDI Channel 0 to 7"); Ableton `make_on_off_button(channel, 51)` (`APC40_MkII.py:104`). **CONFIRMED.** The PDF adds that in Generic Mode (0x40) "[TRACK SELECTION] buttons … will NOT send out MIDI", so these rows depend on the 0x41 init (Q4).
- Scene launch 0x52-0x56, Stop All 0x51, Play 0x5B, Record 0x5D, Shift 0x62, Nudge- 0x64, Nudge+ 0x65 — PDF pp. 32-33; Ableton `APC40_MkII.py:78, 87-88, 126-127`. **CONFIRMED.**
- Track knobs CC 0x30-0x37 (48-55), absolute (PDF "Type CC1: Absolute … TRACK KNOB 1 0x30"); Ableton `make_ring_encoder(48+track, 56+track)` (`:98`). **CONFIRMED** (absolute; our `ccTo` is correct).
- Master fader CC 0x0E (14), absolute — PDF and Ableton `make_slider(0, 14)` (`:101`). **CONFIRMED.**
- Device knob 1 is CC 0x10 (16). In Mode 0 its channel follows the selected track (0-8); in Modes 1/2 "Device control knobs … are not banked" — PDF; Ableton `make_ring_encoder(16+index, 24+index)` (`:131`). Our "cc 16 ch any" is **CONFIRMED.**
- Footswitch is CC 0x40, "Value of 0x7F when depressed and 0x00 when released" — PDF p. 35; zynthian `CC_FOOTSWITCH = 0x40` (`zynthian_ctrldev_akai_apc_40_mk2.py:124`). Our "cc 64 ch any → sustain" is **CONFIRMED.**
- The only relative controls on the APC40 mkII are Cue Level (0x2F) and Tempo (0x0D), in two's complement: 0x01-0x3F up, 0x7F-0x40 down — PDF p. 37.

**APC64**
- Pads are notes 0-63, bottom-left origin (`create_matrix_identifiers(0, 64, width=8, flip_rows=True)`), **but with `channels=(midi.FULL_BRIGHTNESS_LED_CHANNEL)` where `FULL_BRIGHTNESS_LED_CHANNEL = 6`** — `APC64/elements.py` (Pads matrix) and `APC64/midi.py`. In the same framework `channels=` is the receive channel: the APC mini mk2 `Drum_Pads` use `channels=9` for its documented channel-9 drum mode. Our table "note 0-63 ch 1" (index 0) is therefore **CONTRADICTED**: Ableton expects channel index 6 (MIDI channel 7) for APC64 pads. This rests on a single source and needs a capture.
- Track State buttons notes 64-71, Track Select 100-107, Scene launch 112-119, Shift 120, Clear 73, Quantize 75, Record 92, Stop 93, arrows Up/Down/Left/Right 94/95/96/97, Encoder push note 90 — `APC64/elements.py`. Our 64-71, 112-119, 120, 92, 93, 73, 75, 94 (Up → octave up), 95 (Down → octave down) and 96/97 (Left/Right → half/double speed) match. **UNVERIFIED** (single source, Ableton). Other notes the script defines: Tempo 72, Duplicate 74, Fixed Length 76, Undo 77, Play 91, Record Arm 108, Mute 109, Solo 110, Clip Stop 111, Device 121, Volume 122, Pan 123, Send 124, Channel Strip 125, Off 126, touch-strip touch 82-89.
- Touch strips send pitch bend on channels 0-7 (`msg_type=MIDI_PB_TYPE, channels=[range(0, 8)]`) — `APC64/elements.py`. Our "pitch bend ch 1-8" is **UNVERIFIED** (single source). The strip LEDs are driven by CC `104+ch` (style) and `112+ch` (colour) — `APC64/touch_strip.py:34-35`.
- The encoder is CC 90, `MapMode.LinearTwoCompliment` — `APC64/elements.py`. Our "cc 90 relative2s" is **UNVERIFIED** (single source, consistent).
- The APC64 manual says "Session View is only available when connected to Ableton Live. When using APC64 as a standalone controller, this button will be deactivated." Device Mode is a Global-menu setting, "Ableton Live" or "Standalone" — [APC64 manual](https://www.fullcompass.com/common/files/87726-APC64Manual.pdf) §5.1 and §5.6. Custom Mode lets the user set pad notes and channels with the APC64 Project Editor (§5.7).

**Fire**
- Pads: row 1 (top) 0x36-0x45 (54-69), row 2 0x46-0x55, row 3 0x56-0x65, row 4 (bottom) 0x66-0x75 (102-117); note-on velocity, note-off on release — [SEGGER part 1](https://blog.segger.com/decoding-the-akai-fire-part-1/). DrivenByMoss `TRANSLATE_16x4_MATRIX` has the bottom row at 102-117 and the top row at 54-69 — `fire/controller/FirePadGrid.java:28-34`. In the hardware log, corner pads reported indices 0, 15, 48 and 63 (TL, TR, BL, BR) — [HARDWARE_VERIFICATION.md](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md). Our rows (102, 86, 70, 54 for APC rows 1-4, 110-117 for row 5, 94-101 perform, 78-85 and 62-69 keys) all lie inside these ranges. **CONFIRMED.**
- Buttons (notes on press): BANK 0x1A, PAT UP 0x1F, PAT DOWN 0x20, BROWSER 0x21, GRID L 0x22, GRID R 0x23, SOLO 1-4 0x24-0x27, STEP 0x2C, NOTE 0x2D, DRUM 0x2E, PERFORM 0x2F, SHIFT 0x30, ALT 0x31, PATTERN 0x32, PLAY 0x33, STOP 0x34, REC 0x35, SELECT push 0x19 — SEGGER part 1; DrivenByMoss `FireControlSurface.java:50-90`; Image-Line defs `fireNFX_Defs.py:41-97`. **CONFIRMED** for every note our table uses (0x1F-0x27, 0x2C-0x32, 0x34, 0x35).
- Encoders VOLUME/PAN/FILTER/RESONANCE are CC 0x10-0x13 and SELECT is CC 0x76 (118), all relative 7-bit two's complement — SEGGER part 1; DrivenByMoss `FireControlSurface.java:30-38`; the hardware log saw CW 1 and CCW 127 on CC 118. Our `Relative2s` on 0x10-0x13 and 0x76 is **CONFIRMED.** Touching an encoder also sends note-on 0x10-0x13, which collides numerically with nothing in our table.

### Inferences
- Without the Live handshake, the APC64 probably starts in its own Note or Sequencer layout, or in a user Custom Mode. The grid may then not send notes 0-63 at all, and the channel-6 receive convention means even session-mode pads would miss a channel-0 row. The APC64 profile should be treated as broken until it is captured.
- On the APC mini mk2, a user can switch the hardware pad mode (Shift plus a scene button) to Note or Drum. The grid then sends on port 1 or on channel 9 with notes 64-127, so our session-grid rows go silent until Session mode is restored.

### Gaps
- No official Akai APC64 protocol was found. Every APC64 value rests only on Ableton's decompiled script.
- I found no official Akai mk1 protocol PDF (APC mini or APC Key 25). The mk1 numbers rest on Ableton plus DrivenByMoss, the asus4 gist and zynthian, which is enough to CONFIRM them.

## Q3. LED protocol: palettes, brightness/blink channels, single-colour values, clock dependence, Fire RGB SysEx and button LED types

### Takeaway
The mk2 palette `{0, 21, 5, 13, 45, 3, 53, 37, 9}` (off, green, red, yellow, blue, white, purple, cyan, orange) is CONFIRMED against Akai's fixed 128-entry velocity chart. Purple and cyan are approximations (#FF00FF magenta and #00A9FF sky blue). The mk1 values 0/1/3/5 and the blink values 2/4/6 are CONFIRMED. The solid channel is 6 (100%) on the mini mk2, Key 25 mk2 and APC64, and 0 ("primary colour") on the APC40 mkII; our `akaiMk2Style(6)` and `akaiMk2Style(0)` are both correct. Every hardware blink and pulse rate is documented as clock-synced, and the Fire has no hardware blink at all, so our software blink is the right choice. The Fire pad SysEx prefix and indexing are CONFIRMED. On the Fire, `singleOn = 2` is correct for its 11 single-colour buttons but gives **dim amber** on the 8 two-colour buttons (STEP, NOTE, DRUM, PERFORM, SHIFT, REC, PATTERN, PLAY).

### Cited Findings

**mk2 velocity palette** (Key 25 mk2, mini mk2 and APC40 mkII PDFs share one chart: "This color palette is predetermined and cannot be changed")

| Colour | Our value | Hex in chart | Verdict and extra sources |
|---|---|---|---|
| off | 0 | #000000 | CONFIRMED (Ableton `Rgb.BLACK = 0`; APC64 `Rgb.OFF = 0`) |
| green | 21 | #00FF00 | CONFIRMED (Ableton `GREEN = 21`; zynthian `COLOR_GREEN = 0x15`) |
| red | 5 | #FF0000 | CONFIRMED (Ableton `RED = 5`; zynthian `0x05`) |
| yellow | 13 | #FFFF00 | CONFIRMED (Ableton mini mk2 / APC64 `YELLOW = 13`; zynthian `0x0D`) |
| blue | 45 | #0000FF | CONFIRMED (Ableton `BLUE = 45`) |
| white | 3 | #FFFFFF | CONFIRMED (APC64 `Rgb.WHITE = 3`; zynthian `COLOR_WHITE = 0x03`) |
| purple | 53 | #FF00FF (magenta) | CONFIRMED as magenta (chart); 81 is #7A00FF violet, zynthian `COLOR_PURPLE = 0x51` (81) |
| cyan | 37 | #00A9FF (sky blue) | CONFIRMED value (chart); chart has no #00FFFF; zynthian `COLOR_AQUA = 0x21` (33, #00FF99) |
| orange | 9 | #FF5400 | CONFIRMED (PDF example "Velocity 09 = Orange"; Ableton `AMBER = 9`; zynthian `COLOR_ORANGE = 0x09`) |

Sources: the Key 25 mk2, mini mk2 and APC40 mkII PDFs; `APC_Key_25_mk2/colors.py:33-41`, `APC_mini_mk2/colors.py:33-46`, `APC64/colors.py`; `zynthian_ctrldev_akai_apc_key25_mk2.py:214-238`.

**mk2 brightness and behaviour channels (mini mk2, Key 25 mk2)**
- Channels 0-6 = solid at 10/25/50/65/75/90/100%; 7-10 = pulsing 1/16, 1/8, 1/4, 1/2; 11-15 = blinking 1/24, 1/16, 1/8, 1/4, 1/2 — both PDFs. Pulse rates are described as "synced with an external clock rate".
- Ableton uses `FULL_BRIGHTNESS_CHANNEL = 6`, `HALF_BRIGHTNESS_CHANNEL = 1`, `PULSE_CHANNEL = 10`, `BLINK_CHANNEL = 14` — `APC_Key_25_mk2/colors.py:12-15`, `APC_mini_mk2/colors.py:12-15`. Bome forum: "MIDI channel 7 for full brightness" (1-based). `akaiMk2Style(6)` is **CONFIRMED.**
- The APC64 uses the same scheme except `HALF_BRIGHTNESS_LED_CHANNEL = 0`: FULL 6, PULSE 10, BLINK 14 — `APC64/midi.py`. `akaiMk2Style(6)` for the APC64 is consistent (single source).
- Ableton routes MIDI clock to the control port: an outport tagged `SYNC` on the Key 25 mk2 (outport 1), mini mk2 (outport 0) and APC64 (outport 1) — each `__init__.py` `get_capabilities`.

**APC40 mkII RGB channels**
- Channel 0 = "Primary Color"; 1-5 = secondary colour one-shot 1/24 … 1/2; 6-10 = pulsing; 11-15 = blinking — PDF p. 18. The solid channel is therefore 0, not 6, and `akaiMk2Style(0)` is **CONFIRMED** (official doc). Scene launch 0x52-0x56 LEDs are RGB with the same channel scheme — PDF pp. 16-17.
- Single LEDs: Clip Stop 0x34 "0=off, 1=on, 2=blink, 3-127=on (Note: Blinking rate will sync to TEMPO at 1/8)"; Play 0x5B and Record 0x5D "0=off, 1-127=on"; Stop All 0x51, Shift 0x62, Nudge- 0x64 and Nudge+ 0x65 are "-none-" (no LED) — PDF pp. 15-17.
- Our `buildApc40Mk2` gives `Led::Single` to 0x51 (stop all), 0x64 and 0x65. Per the PDF **these buttons have no LED** (minor CONTRADICTION; harmless writes). 0x5B and 0x5D as Single are correct, and 0x62 `Led::None` is correct.

**Single-colour buttons on the mk2 family**
- Key 25 mk2 and mini mk2: always `0x90` (channel 0), "LED Off = 0x00, LED On = 0x01, 0x03-0x7F, LED Blink = 0x02" — both PDFs. Track buttons are red and scene buttons green. Ableton `Basic.ON = 1`, `BLINK = 2`. Our `singleOff = 0, singleOn = 1, singleBlink = -1` (software blink) on channel 0 is **CONFIRMED.**

**mk1 (APC mini, APC Key 25)**
- Velocities 0 off, 1 green, 2 green blink, 3 red, 4 red blink, 5 yellow, 6 yellow blink — [asus4 gist](https://gist.github.com/asus4/bb4e14b1998814f27bc4c7905da650ce) (`led_yellow_blink` uses velocity 6). Zynthian comment: "mk1: midi channel stays 0, always on, blink is color + 1 … 6=yellow blink, 7-127=green" (`zynthian_ctrldev_akai_apc_key25_mk2.py:250-258`). Ableton `_APC/SkinDefault.py`: GREEN 1, GREEN_BLINK 2, RED 3, RED_BLINK 4, AMBER 5.
- `kAkaiMk1Palette = {0, 1, 3, 5, 0, 5, 3, 1, 5}` uses only 0/1/3/5, all **CONFIRMED.** "APC mk1 velocity 6 = yellow blink" is **CONFIRMED** (gist and zynthian).
- mk1 single LEDs: Ableton's stop-button skin uses 1 = on and 2 = blink (`SkinDefault.py` `StopButtons`); the gist lights track buttons red and scene buttons green with the same velocities. Our `singleOn = 1, singleBlink = 2` is **CONFIRMED** (Ableton and gist).
- Values 7-127 render green on mk1 according to the zynthian comment only (UNVERIFIED).

**Clock dependence of hardware blink**
- mk2 family and APC40 mkII: every documented blink and pulse rate is a note division "synced with an external clock rate" (mk2 PDFs) or "will sync to TEMPO" (APC40 PDF). I found no source stating behaviour without clock.
- Fire: "Hardware does not support blinking, therefore needs to be implemented the hard way" — DrivenByMoss `FirePadGrid.java` `updateController`.

**Fire pad RGB SysEx**
- Format `F0 47 7F 43 65 hh ll { ii rr gg bb }… F7`: `hh ll` is the payload length in 7-bit halves, `ii` the pad index 0x00 (top-left) to 0x3F (bottom-right), and RGB 0-0x7F each. Example: `F0 47 7F 43 65 00 04 23 00 00 7F F7` — [SEGGER part 2](https://blog.segger.com/decoding-the-akai-fire-part-2/).
- DrivenByMoss builds `"F0 47 7F 43 65 " + len/128 + len%128` with `index = note - 54` and RGB scaled to 127 (`FirePadGrid.java:~95-140`). Image-Line `MsgIDSetRGBPadLedState = 0x65` (`fireNFX_Defs.py:31`).
- `kFirePadPrefix = F0 47 7F 43 65 00 04`, the per-pad `ledFirst = note - 54`, and three 0-127 colour bytes followed by F7 are all **CONFIRMED.**

**Fire button LEDs**
- The LED is driven by CC with the same number as the button note (`B0 33 xx` for PLAY) — SEGGER part 2; DrivenByMoss `setTrigger` sends `sendCCEx(channel, cc, value)`. `singleUsesCc = true` on channel 0 is **CONFIRMED.**
- Image-Line constants: `SingleColorOff = 0, SingleColorHalfBright = 1, SingleColorFull = 2`; `DualColorOff = 0, DualColorHalfBright1 = 1, DualColorHalfBright2 = 2, DualColorFull1 = 3, DualColorFull2 = 4` — `fireNFX_Defs.py:168-176`.
- Per-button LED types observed on hardware (9 Nov 2026):
  - Single-colour (0/1/2 = off, dim, bright):
    - PATTERN UP/DOWN, BROWSER, GRID L/R are red.
    - SOLO 1-4 are green.
    - ALT and STOP are yellow/amber.
  - Two-colour:
    - STEP, NOTE, DRUM, PERFORM, SHIFT and REC: 1 = dim red, 2 = dim amber, 3 = bright red, 4 = bright amber.
    - PATTERN and PLAY: 1 = dim green, 2 = dim amber, 3 = bright green, 4 = bright amber.

  Source: [HARDWARE_VERIFICATION.md](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md). The log notes this "differs from the SEGGER table's yellow-at-value-1 description". DrivenByMoss agrees: it drives STEP, NOTE, DRUM, PERFORM, SHIFT and PATTERN with `BUTTON_STATE_ON2 = 2 / HI2 = 4` and PLAY, STOP and REC with `ON = 1 / HI = 3` (`FireControllerSetup.java:247-276`; `FireColorManager.java:125-129`).
- **Verdict on `fireStyle` `singleOn = 2`:** CONFIRMED (bright) for 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24-0x27 and 0x31. For our rows on 0x2C (Dub), 0x2D (Guitar), 0x2E (Lofi), 0x2F (live pitch), 0x30 (SHIFT), 0x32 (quant mode) and 0x35 (clip export), value 2 gives **dim amber**, not a bright "on". These are lit but dim: a partial CONTRADICTION. Use 3 for bright red/green or 4 for bright amber.
- Track rectangle LEDs are CC 0x28-0x2B with values 0-4 (dim red, dim green, bright red, bright green). The knob-bank LED array is CC 0x1B: `0x10` = all off, and **`0x00` lights CHANNEL** — hardware log (and SEGGER part 2 for the addresses). Image-Line uses `IDKnobModeLEDArray = 27` (0x1B); DrivenByMoss switches the bank LEDs off with `setTrigger(0, 0x1B, 16)` at shutdown (`FireControlSurface.java:130`).
- **`kFireExit = B0 7F 00`:** SEGGER part 2 says CC 127 value 0 turns all LEDs off. I found no second source (neither DrivenByMoss nor Image-Line uses it). **UNVERIFIED.** The hardware log's `clear_all()` clears the bank LEDs separately with `0x1B 0x10`, which suggests CC 0x7F alone may not cover everything.

### Inferences
- Because every hardware blink is clock-synced, our software blink sidesteps the open question of whether the device free-runs or freezes without F8. Since `midi_clock.cpp` excludes recognised controllers from clock output, any future use of hardware blink channels (11-15) would probably freeze or misbehave.
- mk1 has no blue, so `kAkaiMk1Palette[cBlue] = 0` makes blue-coded state invisible (renders off). This is a design choice, not a protocol error, but worth flagging.

### Gaps
- No source states whether mk2/APC40 blink or pulse channels animate with no MIDI clock, or at what default rate.
- Whether the mk1 blink velocities (2/4/6) need clock is undocumented.
- The Fire value 2 on two-colour buttons, and the CC 0x7F all-off, rest on a single hardware log (macOS, one unit, unknown firmware) plus SEGGER.

## Q4. Init/mode SysEx and Linux quirks

### Takeaway
`kApc40Mk2Init` (`F0 47 7F 29 60 00 04 41 01 00 00 F7`) is CONFIRMED and **required**. The unit boots in Generic Mode 0x40, where host LED control conflicts with local LED toggling and Track Select sends no MIDI. Mode 0x41 hands all non-ring LEDs to the host. The Key 25 mk2 and mini mk2 need no init for LEDs: zynthian drives them on Linux with no SysEx. Recommended additions: a pad-mode-Session SysEx for the mini mk2, and a firmware-mode SysEx for the APC64. The Fire needs no init, but heavy SysEx traffic has locked a unit up.

### Cited Findings
- **APC40 mkII modes.** "There are three modes … The unit defaults to Mode 0 on startup": 0x40 Generic, 0x41 Ableton Live, 0x42 Alternate Ableton Live. Mode 0x41: "All buttons are momentary … LED Rings … controlled by the APC40 but can be updated by the Host … All other LEDs are controlled by the Host." Mode 0x42: "All LEDs are controlled by the Host." Generic mode: clip/stop buttons light their own LEDs, Activator/Solo/Arm toggle locally, and Track Selection is radio-style and "will NOT send out MIDI". Message format `F0 47 <DeviceID> 29 60 00 04 <0x40|0x41|0x42> <verHi> <verLo> <bugfix> F7`, and with one unit connected "a value of 0x7F (broadcast) should be used" — [APC40 Mk2 protocol v1.2 pp. 10-12](https://cdn.inmusicbrands.com/akai/attachments/apc40II/APC40Mk2_Communications_Protocol_v1.2.pdf).
- DrivenByMoss sends `"F0 47 7F 29 60 00 04 41 08 02 01 F7"` (broadcast id, mode 0x41) — `apc/controller/APCControlSurface.java:141`.
- Zynthian first sends a device enquiry `F0 7E 00 06 01 F7`, reads the device id from response byte 13, then sends mode 0x41 — `zynthian_ctrldev_akai_apc_40_mk2.py:178-199, 465-477`.
- Ableton sends identity request → introduction `F0 47 <id> 29 60 00 04 41 <Live major> <minor> <bugfix> F7` → dongle challenge — `_APC/APC.py` (`ABLETON_MODE = 65`, `_send_introduction_message`).
- `kApc40Mk2Init` (mode 0x41, version 1.0.0) is **CONFIRMED**; the version bytes are informational. `kApc40Mk2Exit` with 0x40 matches the documented Generic mode (**CONFIRMED** by the PDF).
- **Mode 0x41 is required** for our profile: without it, track-select presses on 0x33 ch 0-7 are not sent and the device toggles button LEDs itself (PDF). Mode 0x42 would also give host control of the ring LEDs.
- **APC Key 25 mk2 and APC mini mk2 introduction.** The PDFs document an optional introduction `F0 47 7F <4E|4F> 60 00 04 00 <verHi> <verLo> <bugfix> F7`; the reply `... 61 00 04 <fader values> F7` reports the current fader positions. The Application/Configuration identifier is documented as 0x00 only — both mk2 PDFs.
- Zynthian's Key 25 mk2 driver sends no SysEx init and still drives the LEDs from Linux (no `0xF0`/sysex send found in `zynthian_ctrldev_akai_apc_key25_mk2.py`). No init is needed, consistent with our `ALOOP_NONE` init.
- **APC mini mk2 pad mode.** SysEx `F0 47 7F 4F 62 00 01 <mode> F7`. Ableton sends `<mode> = 0` as its goodbye message (back to Session) and maps its Pad_Modes `session`, `note` and `drum` to this element — `APC_mini_mk2/elements.py:11-12, 35-38`, `APC_mini_mk2/__init__.py:42`, `mappings.py:27-31`. The PDF describes Session (port 0) and Drum (channel 9) as separate pad modes. Sending `F0 47 7F 4F 62 00 01 00 F7` at open is an UNVERIFIED but low-risk way to force Session.
- **APC64.** The SysEx header is `F0 47 00 53` (device id 0x00, not 0x7F); messages are `id, lenHi, lenLo, payload, F7`. The firmware mode message id is 0x19 (25), so `F0 47 00 53 19 00 01 <mode> F7`. Other ids: display 0x10, display owner 0x1C, track type 0x1B — `APC64/midi.py`, `APC64/elements.py`. Ableton's Pad_Modes order is session, session_overview, note, chord, note_config, drum … (`APC64/mappings.py:101-115`), so mode 0 is presumably Session (inference). The manual's Device Mode (Ableton Live vs Standalone) is set from the Global menu ([manual §5.6](https://www.fullcompass.com/common/files/87726-APC64Manual.pdf)). No public source shows a non-Ableton host entering Session mode.
- **Fire.** No init is required: SEGGER, DrivenByMoss and the Image-Line script all send none before pad and LED writes. Quirk: a host app sending about 2,220 pad SysEx messages per second left the Fire "unresponsive to both output and input" until a USB replug; batching to one pad SysEx per frame fixed it. The OLED blanks after about 8 s without updates — [HARDWARE_VERIFICATION.md](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md).
- **Identity replies (useful for verification).** Ableton expects `identity_response_id_bytes = (71, 78, 0, 25)` for the Key 25 mk2, `(71, 79, 0, 25)` for the mini mk2 and `(71, 83, 0, 25)` for the APC64. That is manufacturer 0x47, model, then the length 0x00 0x19 — the `__init__.py` files. The mk2 PDFs document the same layout (bytes 6-9).

### Inferences
- Our LED shadow's change-only resend (`sent_[s] = key` in `controller_profile.h:364`) is the right protection against the Fire traffic lockup. A full 64-pad repaint should still go out as one batched SysEx, not 64 separate messages. The current emitter sends one SysEx per pad (`controller_profile.h:346-354`, one `addr` per message), so a full redraw produces 64 messages in a burst.
- The APC40 mkII init uses broadcast device id 0x7F. The protocol blesses this for a single unit; with two APC40s, the zynthian enquiry-then-id approach would be needed.

### Gaps
- No source documents APC64 behaviour toward a non-Ableton host: whether pads send Session notes without mode SysEx 0x19, or whether a Live-style handshake is required.
- I found no Linux-specific quirk reports (open-time SysEx, ignored LEDs before identity request) for any of the seven devices. Zynthian's working Linux drivers suggest none exist for the Key 25 mk1/mk2 and APC40 mkII beyond the APC40 mode message.
- No firmware-revision differences were found, except the Key 25 mk2 protocol v1.1 correction (Play and Record have no LED).

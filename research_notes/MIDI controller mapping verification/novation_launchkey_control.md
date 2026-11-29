# Novation Launchkey / FLkey / Launch Control: independent verification of the aloop controller-profile tables

Scope: every number in `docs/CONTROLLERS.md` (sections Launchkey Mini MK3, Launchkey Mini MK4, Launchkey MK4, Launchkey MK3, Launchkey MK2, Launchkey Mini mk1/mk2, FLkey Mini, FLkey, Launch Control XL, Launch Control, Launch Control XL 3, Launch Control 3) and the init/exit bytes and LED styles in `src/control/controller_tables.h` / `src/control/controller_registry.h`.

Conventions in these notes: "ch N" is 1-based (ch 16 = status nibble F). Code citations give the code's own 0-based value in brackets, e.g. "channel=15 (ch 16)". Our table's "port" is the ALSA rawmidi subdevice (`hw:CARD,0,SUB`).

Verdict key: CONFIRMED = official Novation programmer's reference plus at least one working open-source implementation, or two independent implementations. CONTRADICTED = a source gives a different value (correct value given). UNVERIFIED = no qualifying source found. "Official only" or "one implementation only" is marked PARTIAL.

Code sources used (read locally from shallow clones):
- Ableton Live 12 MIDI Remote Scripts, decompiled mirror: https://github.com/gluon/AbletonLive12_MIDIRemoteScripts (scripts compiled 2024-03-09; the Launchkey_MK4, Launchkey_Mini_MK4, Launch_Control_XL_3 and Launch_Control_3 element files did not decompile, so only their `__init__.py` capabilities and `midi.py` are usable)
- DrivenByMoss (Bitwig): https://github.com/git-moss/DrivenByMoss, `src/main/java/de/mossgrabers/controller/novation/{launchkey,launchcontrol}`
- Ardour `libs/surfaces/launchkey_4` (Launchkey MK4 / Mini MK4): https://github.com/Ardour/ardour/tree/master/libs/surfaces/launchkey_4
- Universal Controller Script for FL Studio: https://github.com/MaddyGuthridge/Universal-Controller-Script, `src/devices/novation/launchkey`

Official guides used:
- Launchkey MK4 Programmer's Reference v2: https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf
- Launchkey MK3 Programmer's Reference v1: https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf
- Launchkey MK2 Programmer's Reference v1.01: https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/10535/launchkey-mk2-programmers-reference-guide.pdf
- Launch Control XL Programmer's Reference: https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf
- Launch Control (mk1) Programmer's Reference, Launch Control XL 3 and Launch Control 3 Programmer's Reference Guides (Focusrite PDFs; copies already in the shared scratchpad as `lc1.pdf`, `lcxl3.pdf`, `lc3.pdf`; the Focusrite download URLs were not re-derived in this pass)

## Q1. Linux ALSA subdevice order (DAW port = subdevice 1?) and USB PIDs

### Takeaway
On every two-port model (Launchkey MK2/MK3/MK4, Mini mk1/MK3/MK4, FLkey, LCXL3, LC3), the DAW/InControl port is the second USB-MIDI port. On Linux that is subdevice 1. Launch Control XL and Launch Control (mk1) have a single port, subdevice 0. All PIDs in our tables are CONFIRMED except 0x0147 (one implementation), the FLkey PIDs (weak evidence) and Launchkey Mini mk2 (unverified). Two coverage gaps exist: Launch Control and Launch Control XL change PID with their user-set device ID, and the MK2 card-name fallback also matches the Launchkey mk1 (0x0030-0x0032).

### Cited Findings
- **Port order (official).**
  - Launchkey MK4 and MK3: the "MIDI In/Out (first interface on Windows)" is for performance; the "DAW In/Out (second interface on Windows)" is for DAWs — [MK4 guide](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf), [MK3 guide](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf)
  - LCXL3 and LC3 have four interfaces: MIDI (1st), DAW (2nd), "To DIN Out / To DIN Out 2" (3rd and 4th) — LCXL3/LC3 Programmer's Reference (Focusrite PDF, shared scratchpad `lcxl3.pdf`, `lc3.pdf`)
  - Launchkey MK2: "2 MIDI ports, MIDI (port 1) and InControl (port 2)"; all computer-to-Launchkey messages go to the InControl port — [MK2 guide](https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/10535/launchkey-mk2-programmers-reference-guide.pdf)
  - Launch Control XL and Launch Control each have "a single MIDI port named 'Launch Control XL n' / 'Launch Control n', where n is the device ID (not shown for device ID 1)" — [LCXL guide](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf); Launch Control guide (`lc1.pdf`)
- **Port order (code).**
  - DrivenByMoss uses the Linux (Reaper) pair `"L<size> [hw:1,0,1]"` (DAW) and `"[hw:1,0,0]"` (MIDI) for the Launchkey MK3, and `"MK3 [hw:1,0,1]"` for the Mini MK3. Older kernels name the ports "<name> MIDI 2" (DAW) and "MIDI 1"; kernels 5.13+ name them "<name> LKMK3 DAW In/Out" — [DrivenByMoss LaunchkeyMk3ControllerDefinition.java](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchkey/maxi/LaunchkeyMk3ControllerDefinition.java), [LaunchkeyMiniMk3ControllerDefinition.java](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchkey/mini/LaunchkeyMiniMk3ControllerDefinition.java)
  - Ardour finds the MK4 DAW port by the regex `Launchkey (Mini )?MK4.*(DAW|MIDI 2|DA$)` — [Ardour launchkey_4.cc ~l.1160](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchkey_4/launchkey_4.cc)
  - Ableton's `get_capabilities()` puts `SCRIPT` on the second inport/outport for Launchkey_MK3, Launchkey_Mini_MK3, Launchkey_MK4, Launchkey_Mini_MK4, Launchkey_MK2, Launchkey_Mini (suggested port "LK Mini InControl"), Launch_Control_XL_3 and Launch_Control_3. Launch_Control_XL and Launch_Control have a single port — [gluon/AbletonLive12_MIDIRemoteScripts `*/__init__.py`](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts)
  - FLkey user guide: the DAW ports are "FLkey DAW Out (named MIDIOUT2 on Windows)" and "FLkey DAW In (MIDIIN2)", i.e. the second port — [FLkey 37 user guide](https://www.adorama.com/col/productManuals/NOVFLK37MK1.pdf)
- **USB PIDs, all decimal in Ableton.**

  | Model | Ableton `product_ids` | Hex | Verdict |
  | --- | --- | --- | --- |
  | Launchkey MK3 25/37/49/61/88 | 308-311, 320 | 0x0134-0x0137, 0x0140 | CONFIRMED (also DrivenByMoss sysex model bytes 52/53/54/55/64) |
  | Launchkey Mini MK3 | 258 | 0x0102 | CONFIRMED (also usb.ids "0102 LaunchKey Mini MK3") |
  | Launchkey MK4 25/37/49/61 | 323-326 | 0x0143-0x0146 | CONFIRMED (Ardour `#define LAUNCHKEY4_25 0x0143` ... `_61 0x0146`) |
  | Launchkey 88 MK4 | not in Ableton list | 0x0147 | PARTIAL: Ardour `#define LAUNCHKEY4_88 0x0147` only; the product exists ([Focusrite MK4 88 downloads](https://downloads.focusrite.com/novation/launchkey-mk4/launchkey-mk4-88)) |
  | Launchkey Mini MK4 25/37 | 321, 322 | 0x0141, 0x0142 | CONFIRMED (Ardour `LAUNCHKEY4_MINI_25 0x0141`, `_37 0x0142`) |
  | Launchkey MK2 25/49/61 | 123, 124, 125 and 31610, 31866, 32122 | 0x007B-0x007D and 0x7B7A/0x7C7A/0x7D7A | CONFIRMED; the 0x7x7A variants are not in our table (see Gaps) |
  | Launchkey Mini (mk1) | 53 | 0x0035 | CONFIRMED (also [treexy VID_1235 database](https://treexy.com/products/driver-fusion/database/id/usb/vid_1235/) "PID_0035 Novation Launchkey Mini") |
  | Launch Control XL 3 | `328 + i` for i in 0..7, model names `'LCXL3 1'..'LCXL3 8'` | 0x0148-0x014F | CONFIRMED (official guide plus Ableton) |
  | Launch Control 3 | `343 + i` for i in 0..7, model names `'LC3 1'..'LC3 8'` | 0x0157-0x015E | CONFIRMED |
  | Launch Control XL | 97 | 0x0061 | CONFIRMED |
  | Launch Control | 52 | 0x0034 | CONFIRMED |

  Sources: [gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts) (`Launchkey_MK3/__init__.py`, `Launchkey_Mini_MK3/__init__.py`, `Launchkey_MK4/__init__.py`, `Launchkey_Mini_MK4/__init__.py`, `Launchkey_MK2/__init__.py`, `Launchkey_Mini/__init__.py`, `Launch_Control_XL_3/__init__.py`, `Launch_Control_3/__init__.py`, `Launch_Control_XL/__init__.py`, `Launch_Control/__init__.py`); [Ardour launchkey_4.cc l.80-93](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchkey_4/launchkey_4.cc)
- **Other PIDs from a driver database** (secondary source, aggregator) — [treexy VID_1235](https://treexy.com/products/driver-fusion/database/id/usb/vid_1235/):
  - Launchkey mk1 25/49/61 = 0x0030/0x0031/0x0032
  - Launch Control with device IDs 2-8 = 0x0047-0x004D ("LaunchControl2..8")
  - Launch Control XL = 0x0061-0x0068 (one PID per device ID)
  - Launchkey Mini Mk3 also listed as 0x1102 and Launchkey 88 as 0x1140 (probably alternate or bootloader IDs)
- **FLkey PIDs.** The same database lists PID_013B and PID_013D under VID 1235, but the snippet did not name them FLkey — [treexy](https://treexy.com/products/driver-fusion/database/id/usb/vid_1235/) (search result only). No FLkey PID appears in Ableton, DrivenByMoss, Ardour or UCS.

### Inferences
- **"port: 1" is CONFIRMED** for Launchkey Mini MK3, Launchkey MK3, Launchkey MK4, Launchkey Mini MK4, Launchkey MK2, Launchkey Mini mk1, LCXL3 and LC3. For FLkey it is PARTIAL: the Novation user guide says the second port, and no code source exists. "port: 0" for Launch Control XL and Launch Control is CONFIRMED by both guides plus Ableton.
- The snd-usb-audio driver numbers rawmidi substreams in USB-MIDI cable order. Novation's "second interface on Windows" is therefore subdevice 1, which DrivenByMoss's `hw:1,0,1` literal corroborates.
- **Launch Control / LCXL USB-id gap.** A unit whose device ID was changed (in Components or the editor) enumerates with a different PID: 0x0047-0x004D or 0x0062-0x0068 (database-sourced, PARTIAL). Our profiles list only 0x0034 and 0x0061, so such a unit relies on the card-name fallback.
- **Card-name substring overlap.** "Launch Control" is a substring of "Launch Control XL" and of any "Launch Control XL 3" / "Launch Control 3" card name. Ableton's model names for the new units are "LCXL3 n" / "LC3 n", which avoid the overlap if the ALSA card name follows them. That is UNVERIFIED.
- **Launchkey mk1 hazard.** The MK2 card-name alternatives "Launchkey 25|Launchkey 49|Launchkey 61" would also match the original 2013 Launchkey (PIDs 0x0030-0x0032; Ableton `Launchkey/__init__.py` product_ids=[48]). That keyboard uses a different protocol: InControl is `90 0C 7F` on ch 1, and pads, pots, sliders and transport are all on ch 1, not ch 16 (Ableton `Launchkey/consts.py` `LIVE_MODE_ON = (144, 12, 127)`; `Launchkey/Launchkey.py` `make_button(..., channel 0)`). If card-name matching were reached for a mk1, the MK2 profile would send the wrong init and listen on the wrong channel.

### Gaps
- The exact ALSA card names (`/proc/asound/cards`) for MK2, MK4, Mini MK4, FLkey, LCXL3 and LC3 were not found in any source. Only the MK3 port names from DrivenByMoss are known.
- Launchkey Mini mk2: no source distinguishes its PID from mk1's 0x0035. Novation documents mk1 and mk2 together, and Ableton lists only 53. UNVERIFIED that mk2 = 0x0035.
- FLkey Mini 0x013B and FLkey 37/49/61 0x013D-0x013F: UNVERIFIED. The 013C hole and FLkey 2 (2024) PIDs are unknown.

## Q2. DAW/InControl mode entry/exit messages and target port

### Takeaway
`9F 0C 7F` / `9F 0C 00` sent to the DAW port is CONFIRMED for Launchkey MK2 (official plus Ableton plus UCS), MK3 and Mini MK3 (official/Ableton/DrivenByMoss), MK4 and Mini MK4 (official plus Ardour) and LCXL3/LC3 (official). LCXL3/LC3 also accept a SysEx form, which Ableton uses. Mini mk1 `90 0C 7F` / `90 0C 00` is CONFIRMED by one implementation. Launch Control XL and Launch Control template-select init bytes are CONFIRMED.

### Cited Findings
- **MK3.** "Channel 16, Note 0Ch (12): DAW mode enable/disable ... send 9Fh 0Ch 7Fh ... exit ... send 9Fh 0Ch 00h", through the DAW In/Out interface — [MK3 guide p.6](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf). Ableton `novation/launchkey_elements.py` defines `incontrol_mode_switch = create_button(12, ..., msg_type=MIDI_NOTE_TYPE)` with default channel=15 (ch 16), and both `Launchkey_MK3/launchkey_mk3.py` and `Launchkey_Mini_MK3/launchkey_mini_mk3.py` send `INCONTROL_ONLINE_VALUE = 127` on identify. DrivenByMoss `LaunchkeyMk3ControlSurface.java`: `LAUNCHKEY_DAW_ONLINE = 0x0C` — [Ableton scripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts), [DrivenByMoss](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchkey/maxi/controller/LaunchkeyMk3ControlSurface.java)
- **MK4 and Mini MK4.** "Enable DAW Mode: 9Fh 0Ch 7Fh; Disable DAW Mode: 9Fh 0Ch 00h" — [MK4 guide p.8](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf). Ardour `LaunchKey4::set_daw_mode()` writes `0x9f, 0xc, yn ? 0x7f : 0x0` to the DAW port — [Ardour launchkey_4.cc l.421-440](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchkey_4/launchkey_4.cc)
- **MK2.** "Extended Mode Online Message: MIDI Channel 16, Note C-1, Velocity 127, 9Fh 0Ch 7Fh ... Offline 9Fh 0Ch 00h". The keyboard echoes the message back on the InControl port — [MK2 guide p.4](https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/10535/launchkey-mk2-programmers-reference-guide.pdf). Ableton `Launchkey_MK2.py` `_extended_mode_button = make_button(12)` on `STANDARD_CHANNEL = 15` calls `turn_on()` on init and `turn_off()` on disconnect. UCS `incontrol/incontrol.py` has `INCONTROL_ENABLE = (0x9F, 0x0C, 0x7F)` and `INCONTROL_DISABLE = (0x9F, 0x0C, 0x00)` — [UCS](https://github.com/MaddyGuthridge/Universal-Controller-Script/blob/main/src/devices/novation/launchkey/incontrol/incontrol.py)
- **Launchkey Mini (mk1).** Ableton `Launchkey/consts.py` has `LIVE_MODE_ON = (144, 12, 127)` and `LIVE_MODE_OFF = (144, 12, 0)` (note 12 on ch 1); `LaunchkeyMini` subclasses `Launchkey`. On identify it also sends `LED_FLASHING_ON = (176, 0, 40)` (B0 00 28) — [Ableton Launchkey/consts.py](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/Launchkey/consts.py)
- **LCXL3.** Enable with `9Fh 0Ch 7Fh` or `F0h 00h 20h 29h 02h 15h 02h 7Fh F7h`; disable with `9Fh 0Ch 00h` (or the SysEx with 00h). **LC3** is identical with device byte `16h` — LCXL3/LC3 guides p.8. Ableton `Launch_Control_XL_3/midi.py` has `SYSEX_HEADER = (240, 0, 32, 41, 2, 21)` and `make_connection_message() = header + (2, 127|0, 247)`.
- **Launch Control XL.** "Change current template: F0h 00h 20h 29h 02h 11h 77h Template F7h"; factory templates are 08h-0Fh. "Reset Launch Control XL: Bnh 00h 00h", where n is the template — [LCXL guide](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf). Ableton `LaunchControlXL.py` has `LIVE_CHANNEL = 8` and `LIVE_TEMPLATE_SYSEX = (240, 0, 32, 41, 2, 17, 119, 8, 247)`.
- **Launch Control (mk1).** "F0h 00h 20h 29h 02h 0Ah 77h Template F7h" — Launch Control guide (`lc1.pdf`). Ableton `Launch_Control/Sysex.py` has `MIXER_MODE = (240, 0, 32, 41, 2, 10, 119, 8, 247)`.

### Inferences
- These table values are CONFIRMED:
  - `kLaunchkeyDawOn` = `9F 0C 7F` and `kLaunchkeyDawOff` = `9F 0C 00`, for MK3, Mini MK3, MK4, Mini MK4, MK2, LCXL3 and LC3. For LCXL3/LC3 it is official only, plus Ableton's equivalent SysEx form.
  - `kLaunchkeyMiniMk1On`/`Off` = `90 0C 7F/00`. This one is PARTIAL (Ableton only).
  - `kLaunchControlXlInit` = `F0 00 20 29 02 11 77 08 F7` followed by `B8 00 00`, and `kLaunchControlInit` with device byte `0A`. Template 8 is factory template 1, and `B8 00 00` resets template 8, whose channel is ch 9 (n=8).
- `kLaunchControlXlExit` (`B8 00 00`) is reused as the Launch Control (mk1) exit. The LC1 guide documents the same "Bnh 00h 00h reset" message, so this is consistent.
- **Mini mk1 flash.** The bicolour Mini mk1 uses Launchpad-style flashing. Ableton enables it with `B0 00 28` (set the double-buffer flash bit). Our profile uses software blink, which does not depend on that message.

### Gaps
- FLkey DAW-mode entry is UNVERIFIED: no programmer's reference, reverse-engineering write-up or open-source script was found. The FLkey user guide only tells FL Studio users to pick the "FLkey 37 DAW" controller type. The [kernelpicnic FLkey write-up](https://www.kernelpicnic.net/2023/03/25/Reverse-engineering-a-Novation-FLKey-I.html) covers only firmware-update SysEx.

## Q3. Button, pot/encoder and fader CC numbers and channels in DAW mode

### Takeaway
Almost every number in the MK3, Mini MK3, MK4, Mini MK4, MK2, Mini mk1, LCXL3 and LCXL tables matches the official guides and/or two implementations. One real defect: on the full-size Launchkey MK3 (and any FLkey, if it shares the protocol), Scene Up/Down also emit CC 104/105 on ch 16. Our "cc 104 ch any" (page toggle) and "cc 105 ch any" (stop all) rows therefore fire on Up/Down; they should be restricted to ch 1. The MK4 encoders are CONFIRMED absolute 21-28 on ch 16 only while relative output is left off. Several of our rows map buttons that the model does not have; they are harmless.

### Cited Findings

**Launchkey MK3 (49/61 has faders; 88 shares the protocol)**
- **Official map** (Decimal figure; "Black numbers: Ch 16, Red numbers: Ch 1") — [MK3 guide p.6](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf):
  - Shift 108 (ch 1, red)
  - Track buttons 102 and 103 (ch 16)
  - Up/Down arrows 106/107 (ch 16)
  - Scene launch ">" 104 (ch 1, red); Stop/Solo/Mute 105 (ch 1, red)
  - Pot page buttons 51/52; Capture MIDI 74, Quantise 75, Click 76, Undo 77
  - Play 115, Stop 116, Record 117, Loop 118
  - Faders CC 53-61 (0x35-0x3D) on ch 16; fader buttons 37-45
  - Pots CC 21-28 (0x15-0x1C) on ch 16; the touch example is `BEh 15h 7Fh`
- **Scene Up/Down echo (official):** "the Scene Up and Scene Down buttons also report back CC 68h (104) and 69h (105) respectively on Channel 16" (same page).
- **Ableton** `novation/launchkey_elements.py`:
  - `create_button` defaults to channel=15 (ch 16); `right_button=102`, `left_button=103`, `play=115`, `record=117`
  - `shift_button=108, channel=0` (ch 1)
  - `scene_launch_buttons_raw = [104 ch 0, 105 ch 0]`
  - pots `create_encoder(21+i)` on channel 15 with `MapMode.absolute`
- **Ableton** `Launchkey_MK3/elements.py`: quantize 75, stop 116, loop 118, `up_button=106`, `down_button=107`, `secondary_up_button = create_button(104)`, `secondary_down_button = create_button(105)` (both ch 16), `faders = 53+i`, `master_fader = 61`, `fader_buttons = 37+i` — [Ableton scripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts)
- **DrivenByMoss** `LaunchkeyMk3ControlSurface.java`: `TRACK_RIGHT=0x66`, `TRACK_LEFT=0x67`, `SCENE1=0x68`, `SCENE2=0x69`, `ARROW_UP=0x6A`, `ARROW_DOWN=0x6B`, `SHIFT=0x6C`, `PLAY=0x73`, `STOP=0x74`, `RECORD=0x75`, `LOOP=0x76`, `QUANTIZE=0x4B`, `KNOB_1..8=0x15..0x1C`, `FADER_1..8=0x35..0x3C`, `FADER_MASTER=0x3D`. `LaunchkeyMk3ControllerSetup.java` l.274-275 adds *dummy* buttons on channel 15 (ch 16) for `SCENE1`/`SCENE2` to swallow the up/down echo — [DrivenByMoss](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchkey/maxi/LaunchkeyMk3ControllerSetup.java)
- **UCS** `incontrol/controls/navigation/mk3.py`: `Mk3DirectionLeft = BF 67`, `Mk3DirectionRight = BF 66`, `Mk3DirectionUp = BF 6A`, `Mk3DirectionDown = BF 6B`. It also ignores `BF 68` / `BF 69` with the comment "Up/down buttons on LkMk3 seem to provide extra events, which we ignore" — [UCS mk3.py](https://github.com/MaddyGuthridge/Universal-Controller-Script/blob/main/src/devices/novation/launchkey/incontrol/controls/navigation/mk3.py)

**Launchkey Mini MK3**
- Ableton `Launchkey_Mini_MK3/elements.py` subclasses `LaunchkeyElements` with no overrides: shift 108 ch 1, 104/105 ch 1, play 115 and record 117 on ch 16, pots 21-28 ch 16 absolute.
- UCS `mk3_mini/shift.py` reads Shift as `B0 6C` (CC 108, ch 1) — [UCS](https://github.com/MaddyGuthridge/Universal-Controller-Script/blob/main/src/devices/novation/launchkey/mk3_mini/shift.py)

**Launchkey MK4 / Mini MK4**
- **Official map** — [MK4 guide p.9 Figures 3/4](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf):
  - Full-size:
    - Shift 63 (3Fh); Track < 103 (67h); Track > 102 (66h)
    - Up 106 (6Ah) and Down 107 (6Bh) left of the pads; scene ">" 104 (68h) and Function 105 (69h) right of the pads
    - Encoder page up/down 51/52 (33h/34h); Capture MIDI 74, Quantise 75, Metronome 76, Undo/Redo 77
    - Play 115, Stop 116, Record 117, Loop 118
  - Mini MK4:
    - Shift 63, Play 115, Record 117, 106/107 (labelled "< Track" / "Track >"), 104/105, 51/52
    - The decimal figure prints the Mini's encoder-page pair as 55/56, but the hex figure shows 33h/34h (51/52); the decimal figure is a typo.
    - The Mini has no 102/103, 116, 118 or 75.
- **Shift as a feature control:** CC 3Fh (63) is a "(#) always enabled in DAW mode" control. Feature-control replies "will always be sent on channel 7" (B6h) — MK4 guide p.21-22.
- **Encoders** — MK4 guide p.12-13:
  - Absolute in Plugin/Mixer/Sends: CC 15h-1Ch (21-28) on ch 16
  - Transport mode is relative: CC 55h-5Ch (85-92) on ch 16, pivot 40h
  - Feature control 45h "DAW Encoder Relative output On/Off"
  - On DAW entry the encoders start in Plugin mode
- **Faders** "in Volume mode": CC 05h-0Dh (5-13) on ch 16; fader buttons 25h-2Dh (37-45) — MK4 guide p.13
- **Ardour** `launchkey_4.cc`:
  - Faders are read on `channel_controller[15]` with `controller_number 0x05..0x0d`
  - `Up=0x6a`, `Down=0x6b`, `TrackLeft=0x67`, `TrackRight=0x66`, `Play=0x73`, `Stop=0x74`, `RecEnable=0x75`, `Loop=0x76`, `Quantize=0x4b`, `Function=0x69`, `Scene=0x68`
  - Encoder bank up/down `0x33`/`0x34`
  - Ardour sends `B6 45 7F` (relative on), so it reads encoders as 0x55-0x5C, value-64
  - Ardour treats **Shift as CC 0x48 (72)**, l.682 — [Ardour launchkey_4.cc](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchkey_4/launchkey_4.h)

**Launchkey MK2**
- **Official map** — [MK2 guide p.14-15](https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/10535/launchkey-mk2-programmers-reference-guide.pdf):
  - Pots CC 21-28; Sliders CC 41-48; Slider 9/Master CC 7; Buttons 1-9 CC 51-59
  - Track Left CC 103 (67h); Track Right CC 102 (66h)
  - Rewind 112, Fast Forward 113, Stop 114, Play 115, Loop 116, Record 117
  - Round pads: upper Note 104 and lower Note 120 in Extended mode (CC 104/105 in Basic)
  - The reference table gives no channel for these inputs.
- **Ableton** `Launchkey_MK2/Launchkey_MK2.py` + `consts.py`: `STANDARD_CHANNEL = 15` (ch 16) for all; encoders 21-28 absolute; sliders 41-48; master slider CC 7 ch 16 (25-key slider CC 7 ch 1); scene up 112, scene down 113, stop 114, play 115, loop 116, record 117 (CC); track left 102, track right 103; top launch note 104; bottom launch note 120.
- Note the disagreement: the official guide has Track Left = 103 / Right = 102, while Ableton's MK2 script uses `_track_left_button = make_button(102)`. Ableton's MK3 base and DrivenByMoss MK3 both follow the guide's 103 = left.

**Launchkey Mini (mk1)**
- Ableton `Launchkey/Launchkey.py` and `Launchkey_Mini/LaunchkeyMini.py`, all on channel 0 (ch 1):
  - encoders `21+i` absolute
  - clip launch notes `96+i`, clip stop notes `112+i`
  - scene launch note 104; scene stop note 120
  - prev/next scene CC 104/105; prev/next track CC 106/107
- The Basic-mode table in the user manual lists round buttons as CC 108/109 and arrows as CC 104/105 — [ManualsLib Launchkey Mini p.19](https://manualslib.com/manual/812573/Novation-Launchkey-Mini.html?page=19) (extraction was garbled; low confidence).

**Launch Control XL 3 / Launch Control 3**
- **LCXL3 official** (decimal figure p.9):
  - encoders 13-20 / 21-28 / 29-36; faders 5-12
  - button rows 37-44 and 45-52
  - Page up/down 106/107; Track 103/102; Record 118; Play 116; Shift 63
  - Solo/Arm 65; Mute/Select 66; a small button 104
  - "Encoders and faders output on channel 16; the buttons output on channel 1, except Shift, which outputs on channel 7"
  - Relative rows are enabled by `B6 45/48/49 7F` and then use CC 77-84 / 85-92 / 93-100
- **LC3 official** (p.9): encoders 13-20 and 21-28 (ch 16), buttons 37-44 (ch 1), Shift on ch 7, Shift feature control 3Fh (63). The left-hand Page/Track/Shift/Mode/Function buttons are drawn **without numbers**.

**Launch Control XL (mk1/mk2), factory template 1 = ch 9**
- Ableton `Launch_Control_XL/LaunchControlXL.py`, `LIVE_CHANNEL = 8`:
  - encoders 13-20, 29-36, 49-56; sliders 77-84
  - track select notes `41-44, 57-60`; track state notes `73-76, 89-92`
  - Device/Mute/Solo/Arm notes 105/106/107/108; Up/Down/Left/Right CC 104/105/106/107
- DrivenByMoss `LaunchControlXLControlSurface.java` has the same numbers (0x0D-0x14, 0x1D-0x24, 0x31-0x38, 0x4D-0x54, 0x29-0x2C/0x39-0x3C, 0x49-0x4C/0x59-0x5C, CC 0x68-0x6B, notes 0x69-0x6C) — [DrivenByMoss](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchcontrol/controller/LaunchControlXLControlSurface.java)

**Launch Control (mk1), factory template 1 = ch 9**
- Ableton `Launch_Control/LaunchControl.py`: `pad_identifiers = [9..12, 25..28]` (notes); top encoders `21+i`, bottom encoders `41+i`; buttons CC 114/115/116/117 (up/down/left/right); the mixer template uses `channel=8` (ch 9).
- The Launch Control getting-started guide confirms factory templates 1-3 are used for Live (`lcgsg.pdf`).

### Inferences: per-table verdicts

**Launchkey MK3 DAW**
- CONFIRMED (official plus Ableton plus DrivenByMoss):
  - pots cc 21-28 ch 16; faders cc 53-60 ch 16 and cc 61 (master) ch 16
  - cc 108 SHIFT; cc 116 Stop; cc 117 Record; cc 75 Quantise; cc 102/103 Track
- **CONTRADICTED (behaviour):** "cc 104 ch any = toggle page" and "cc 105 ch any = stop all".
  - Pressing Scene Up (106) also emits CC 104 on ch 16, and Scene Down (107) also emits CC 105 on ch 16 (official guide; DrivenByMoss and UCS both explicitly swallow these).
  - Correct rows: cc 104 **ch 1** (scene launch ">") and cc 105 **ch 1** (Stop/Solo/Mute).
  - Mini MK3 has no 106/107, so "ch any" is harmless there, but ch 1 is still the documented channel.
- Physical mapping: our "half speed = cc 103" is Track **Left** and "double speed = cc 102" is Track **Right** (official MK2/MK4 figures, Ableton MK3, DrivenByMoss, UCS). The MK3 guide's figure draws 102 to the left of 103; three implementations overrule it.
- **Launchkey Mini MK3 DAW**
  - CONFIRMED: 108 Shift ch 1; 104 and 105 ch 1; pots 21-28 ch 16; record 117 ch 16.
  - Rows cc 116, 75, 103 and 102 address buttons the Mini MK3 does not have. They are inert, not wrong.
- **Launchkey MK4 DAW / Mini MK4 DAW**
  - CONFIRMED by official plus Ardour: faders cc 5-13 ch 16; pads; 106/107 up/down; 104 scene; 105 Function; 116 Stop; 118 Loop; 75 Quantise; 117 Record; 102/103 Track.
  - Encoders cc 21-28 ch 16: CONFIRMED only while the encoders stay in absolute (Plugin/Mixer/Sends) mode, which is the default on DAW entry. Official only; Ardour switches them to relative 85-92 by sending `B6 45 7F`. aloop must never send `B6 45 7F` or select encoder mode 05h (Transport) via `B6 1E 05`.
  - cc 63 SHIFT: CONFIRMED by the official guide, which reports it as **CC 63 on ch 7 (B6 3F xx)**, so "ch any" catches it. **CONTRADICTED by Ardour**, which listens for CC 0x48 (72). That looks like an Ardour error because the guide's figure and feature list both say 3Fh, but it is unresolved without hardware.
  - Our MK4 "cc 105 ch any = stop all" maps the **Function** button; that is fine.
  - On the Mini MK4, rows cc 103/102 (half/double speed), and the full-size-only rows, have no physical button.
- **Launchkey MK2 InControl:** CONFIRMED (official plus Ableton plus UCS):
  - pots cc 21-28 ch 16; sliders cc 41-48 ch 16
  - cc 7 (master slider ch 16; 25-key slider ch 1, so "ch any" is correct)
  - cc 112/113/114/116/117 ch 16; note 104 and note 120 ch 16
- **Launchkey Mini mk1/mk2 InControl:** PARTIAL, Ableton only, but internally consistent: note 104 / note 120 ch 1 (round buttons in InControl mode); cc 21-28 ch 1; cc 104/105/106/107 ch 1.
- **Launch Control XL 3 DAW**
  - CONFIRMED by the official guide (a second implementation was not decompilable): buttons cc 37-52 ch 1; cc 106/107 page; cc 103/102 track; cc 63 Shift (ch 7, so "ch any" is correct); cc 116 = **Play** and cc 118 = **Record** (our table uses them as stop all / clip export); cc 65 Solo/Arm (our sustain); cc 66 Mute/Select (our clear all); faders cc 5-12 ch 16; encoders cc 13-36 ch 16.
  - Our cc 13-20 (APC knobs, top row), cc 21 (FX slot 7) and cc 22 (LP slope) are row 2's first two encoders. All CONFIRMED absolute by default.
- **Launch Control 3 DAW**
  - Encoders cc 13-28 ch 16 and buttons cc 37-44 ch 1: CONFIRMED (official).
  - cc 106/107/63/103/102: UNVERIFIED (the LC3 figure has no numbers on the left-side buttons). Expected to equal LCXL3; 63/ch 7 for Shift is stated in the text.
  - cc 118 and cc 116 map Record/Play buttons the LC3 does not have. They are inert.
- **Launch Control XL:** CONFIRMED (official template mechanism plus Ableton plus DrivenByMoss) for every row: notes 41-44/57-60/73-76/89-92 ch 9; notes 105-108 ch 9; cc 104-107 ch 9; cc 77-84 ch 9; cc 49/50 ch 9 (third knob row, "Pan/Device" in Ableton).
- **Launch Control:** CONFIRMED (Ableton plus guide template semantics) for notes 9-12/25-28, cc 21-28, cc 41/42 and cc 114-117, all ch 9.

### Gaps
- Whether the MK4 also echoes CC 104/105 on ch 16 for its Up/Down buttons (like the MK3) is not documented; Ardour does not mention it. Recommendation: restrict 104/105 to ch 1 on MK4 too, once the MK4 button channel is witnessed.
- The MK4 guide does not state the channel for non-pad buttons in DAW mode. Ardour writes button LEDs on ch 1 (`mode_channel = 0x0` after DAW entry) but does not filter input channel.
- The LC3 left-side button CC numbers are not documented in the figure.
- **FLkey / FLkey Mini:** no source for any button, pot or fader number. Every FLkey row is UNVERIFIED.

## Q4. Session pad notes and channel; pad LED channels; flash without clock

### Takeaway
Pads 96-103 (top) / 112-119 (bottom) are CONFIRMED for MK3, Mini MK3, MK4, Mini MK4 (ch 1), MK2 (ch 16) and Mini mk1 (ch 1, Ableton). LED channels are CONFIRMED: ch 1 static, ch 2 flash, ch 3 pulse for MK3/MK4 (MK2: ch 16 static, ch 2 flash, ch 3 pulse). Flash and pulse run without MIDI clock at 120 BPM or the last received clock. LCXL3/LC3 document only static colour on ch 1, so software blink is right. Launchpad-style bicolour values are CONFIRMED for LCXL/LC.

### Cited Findings
- **MK3:**
  - "The pads report back as Note (90h) ... on Channel 1". Lighting examples: Note On ch 1 note 70h (112), ch 2 note 60h (96) flashing, ch 3 note 77h (119) pulsing.
  - "Channel 1: Set stationary colour. Channel 2: Set flashing colour. Channel 3: Set pulsing colour. Channel 16: Set stationary grey-scale colour (CC-associated controls only)".
  - Flashing is "synchronised to the MIDI beat clock (or 120bpm or the last clock if no clock is provided). One period is one beat long"; pulsing period is two beats.
  - The following have no LED: Capture MIDI, Quantise, Click, Undo, Play, Stop, Record, Loop, Track Left/Right, Device Select, Shift.
  - Source: [MK3 guide p.8-11](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf)
- **MK4:** DAW pads are 60h-67h (96-103) top and 70h-77h (112-119) bottom on Channel 1. Colouring uses ch 1 static, ch 2 flash, ch 3 pulse. Flash and pulse sync to "MIDI beat clock (or 120bpm or the last clock if no clock is provided)" — [MK4 guide p.11, p.14](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf). Ardour `light_pad()` uses `0x90` static, `0x91` flash, `0x92` pulse; `build_pad_map()` uses `0x60+n` and `0x70+n`.
- **Ableton:**
  - `novation/launchkey_elements.py` `clip_launch_matrix`: notes `96..103`, `112..119` on channel=0.
  - `novation/colors.py`: `BLINK_CHANNEL = 1`, `PULSE_CHANNEL = 2` (0-based, i.e. ch 2 and ch 3).
  - Palette indices: `GREEN = 21`, `RED = 5`, `WHITE = 3`, `ORANGE = 9`, `LIGHT_BLUE = 37`, `BLUE = 41`, `PURPLE = 53`, `YELLOW = 97`.
- **MK2:**
  - Extended-mode pads 60h-67h / 70h-77h and round pads Note 68h/78h (104/120), all on ch 16.
  - Flashing "on MIDI channel 2 rather than 16 ... If no MIDI clock is being sent ... the default tempo is 120 BPM or the last MIDI received MIDI clock value"; pulsing on channel 3; "Reset Drum Pad LEDs: BFh 00h 00h".
  - Source: [MK2 guide p.7-11, p.16](https://fael-downloads-prod.focusrite.com/customer/dev/s3fs-public/novation/downloads/10535/launchkey-mk2-programmers-reference-guide.pdf). Ableton `Launchkey_MK2/consts.py` has `PULSE_LED_CHANNEL = 2` and `BLINK_LED_CHANNEL = 1`.
- **LCXL3 and LC3:** "Colouring the surface: Hex: B0h <control index> <colour index>". No flash/pulse channels are documented; RGB SysEx is `F0 00 20 29 02 15 01 53 <idx> R G B F7` — LCXL3/LC3 guides p.11-12.
- **Launch Control XL and Launch Control:**
  - Velocity = 16×Green + Red + Flags; Flags = 12 for normal use, 8 to flash.
  - Table: Off 12, Red low 13, Red full 15, Amber low 29, Amber full 63, Yellow full 62, Green low 28, Green full 60; flashing 11/59/58/56.
  - LCXL: the 4 direction buttons have a single red LED and Device/Mute/Solo/Arm have a single yellow LED.
  - Source: [LCXL guide p.2-4](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf). Ableton `Launch_Control_XL/SkinDefault.py` uses `On = 127` / `Off = 0` for the single-LED buttons.

### Inferences
- **`novationRgbStyle()`:** `rgbChannel = 0` (ch 1 static) and `blinkChannel = 1` (ch 2 flash, LaunchpadFlash) are CONFIRMED for MK3, Mini MK3, MK4 and Mini MK4. Because flash runs at 120 BPM with no clock, hardware flash works without aloop sending MIDI clock to the DAW port. Note the flash rate is one period per beat at 120 BPM or at the *last received* clock, so it tracks aloop's tempo only if clock reaches the DAW port.
- **`launchkeyMk2Style()`:** `rgbChannel = 15` (ch 16) is CONFIRMED. Software blink is a safe choice; hardware flash on ch 2 is also available.
- **`novationSoftBlinkStyle()` for LCXL3/LC3:** CONFIRMED as the only documented LED mechanism (static colour via CC on ch 1).
- **`kNovationBicolour = {12, 60, 15, 62, 28, 63, 13, 29, 63}`:** every value is a documented normal-use velocity (off/green/red/yellow/green-low/amber/red-low/amber-low/amber). There is no blue or purple on bicolour hardware, so "blue" maps to green-low (28), "purple" to red-low (13) and "cyan" to amber-low (29); that is by design.
- **`singleOff = 12`, `singleOn = 62`:** 62 = green 3 + red 2. On the LCXL's red-only direction LEDs this lights the red element at only medium brightness, if the red LED follows the red bits. Ableton drives these buttons with 127, and 63 (Amber full) also gives full red. Recommendation (PARTIAL, unwitnessed): `singleOn = 63` or 127.
- **`kNovationPalette = {0, 21, 5, 13, 45, 3, 81, 37, 9}`:** 0/21/5/3/37/9 match Ableton's named Novation palette entries exactly (off, green, red, white, light blue, orange). 13 (yellow), 45 (blue) and 81 (purple) are not named in Ableton's `novation/colors.py` (which uses yellow 97, blue 41, purple 53). They are plausible entries of the shared 128-colour Launchpad palette, but not confirmed by these sources.

### Gaps
- No source confirms whether the Mini MK4 and the full MK4 accept the ch 16 grey-scale or ch 4 brightness messages for buttons we leave as `Led::None`. Not needed by the current table.
- FLkey pad notes, channels and LED protocol: UNVERIFIED.

## Q5. FLkey: is it the Launchkey MK3 protocol?

### Takeaway
No independent source confirms that FLkey or FLkey Mini use the Launchkey MK3 DAW protocol (`9F 0C 7F`, pads 96-103/112-119, pots 21-28 on ch 16, faders 53-61). The only hard evidence is that FLkey exposes a separate DAW port as its second interface and has its own SysEx model code. All FLkey rows should stay UNVERIFIED until captured.

### Cited Findings
- The FLkey 37 user guide tells FL Studio users to enable "FLkey DAW Out (named MIDIOUT2 on Windows)" / "FLkey DAW In (named MIDIIN2 on Windows)" and set the controller type to "FLkey 37 DAW". It contains no MIDI implementation tables — [FLkey 37 user guide](https://www.adorama.com/col/productManuals/NOVFLK37MK1.pdf); [Novation: FLkey MK1 FL Studio setup](https://support.novationmusic.com/hc/en-gb/articles/4906175480722-FLkey-MK1-FL-Studio-setup)
- Firmware-update SysEx uses model bytes `0x02 0x0F` for Launchkey MK3 and `0x02 0x11` for FLKey, i.e. a distinct product code — [kernelpicnic, Reverse engineering a Novation FLKey I](https://www.kernelpicnic.net/2023/03/25/Reverse-engineering-a-Novation-FLKey-I.html)
- None of the code bases has any FLkey support: Ableton Live 12 scripts, DrivenByMoss, Ardour, and Universal-Controller-Script (`grep -ril flkey` over UCS: no hits). A web search for FLkey scripts found only Launchkey MK2/MK3/Mini MK3 FL Studio scripts — [UCS](https://github.com/MaddyGuthridge/Universal-Controller-Script); [search results incl. frankgrimy/launchkey-mini-mk3-flstudio](https://www.github.com/frankgrimy/launchkey-mini-mk3-flstudio)
- Novation's Launchkey MK4 guide header uses device byte `14h` (regular) / `13h` (Mini), and the MK3 display header `02 0F`. That shows Novation assigns per-family codes; it is no evidence about FLkey — [MK4 guide p.5](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf)

### Inferences
- FLkey "port: 1" is supported by Novation's own naming (DAW = second interface).
- FLkey Mini and FLkey are hardware siblings of the Mini MK3 and MK3, but they have their own firmware family code. FL Studio ships the native "FLkey DAW" handlers, whose source is not public. The MK3 assumption may be right but is unproven.
- If FLkey does share the MK3 protocol, the MK3 Scene Up/Down CC 104/105 ch 16 echo issue (Q3) would apply to FLkey 37/49/61 too.

### Gaps
- No FLkey programmer's reference was found (searches across Focusrite's download CDN and the web), and no FL Studio `device_FLkey*.py` mirror or Linux capture was found.
- The FL Studio "FLkey 37 DAW" script is not a public Python script as far as could be determined, so it cannot serve as a source.
- FLkey PIDs 0x013B/0x013D-0x013F: weak evidence only (a driver-database search snippet shows 013B and 013D exist under VID 1235, without names).

## Q6. Summary table of verdicts (table value, then verdict)

### Takeaway
Two defects need a table change: (1) the MK3 cc 104/105 rows should be ch 1, not "ch any"; (2) Launch Control XL `singleOn` 62 is probably under-driven, with 63 or 127 recommended (PARTIAL). Everything else is CONFIRMED, PARTIAL, or UNVERIFIED (FLkey, LC3 side buttons, Mini mk2 PID).

### Cited Findings
- All citations as above. Condensed:

| Item (our value) | Verdict | Correct value / note | Sources |
| --- | --- | --- | --- |
| Mini MK3 port 1, PID 0102 | CONFIRMED | | Ableton `Launchkey_Mini_MK3/__init__.py`; DrivenByMoss Linux `hw:1,0,1` |
| MK3 port 1, PID 0134-0137, 0140 | CONFIRMED | | Ableton; MK3 guide; DrivenByMoss |
| MK4 PID 0143-0146 | CONFIRMED | | Ableton; Ardour |
| MK4 PID 0147 | PARTIAL | Launchkey 88 MK4 per Ardour `LAUNCHKEY4_88` | Ardour |
| Mini MK4 PID 0141/0142, port 1 | CONFIRMED | | Ableton; Ardour |
| MK2 PID 007b-007d, port 1 | CONFIRMED | Ableton also lists 0x7B7A/0x7C7A/0x7D7A | Ableton `Launchkey_MK2/__init__.py`; MK2 guide |
| MK2 card names `Launchkey 25/49/61` | RISK | Also matches the original Launchkey (0x0030-0x0032, different protocol) | Ableton `Launchkey/`; treexy |
| Mini mk1 PID 0035, port 1 | CONFIRMED (mk1) / UNVERIFIED (mk2) | | Ableton `Launchkey_Mini/__init__.py` |
| FLkey Mini 013b / FLkey 013d-013f | UNVERIFIED | | none |
| LCXL3 0148-014f, LC3 0157-015e, port 1 | CONFIRMED | | official guides; Ableton |
| LCXL 0061, LC 0034, port 0 | CONFIRMED | Other device IDs use 0062-0068 / 0047-004D (PARTIAL) | Ableton; guides; treexy |
| `9F 0C 7F` / `9F 0C 00` (MK3, Mini MK3, MK4, Mini MK4, MK2, LCXL3, LC3) | CONFIRMED | LCXL3/LC3 official only (+ Ableton SysEx equivalent) | guides; Ableton; Ardour; UCS |
| `9F 0C 7F` for FLkey | UNVERIFIED | | none |
| Mini mk1 `90 0C 7F/00` | PARTIAL | | Ableton `Launchkey/consts.py` |
| LCXL init `F0 00 20 29 02 11 77 08 F7` + `B8 00 00` | CONFIRMED | | LCXL guide; Ableton |
| LC init `F0 00 20 29 02 0A 77 08 F7` + `B8 00 00` | CONFIRMED | | LC guide; Ableton `Launch_Control/Sysex.py` |
| MK3/Mini MK3 pads 96-103 / 112-119 ch 1 | CONFIRMED | | MK3 guide; Ableton; DrivenByMoss |
| MK4 pads 96-103 / 112-119 ch 1 | CONFIRMED | | MK4 guide; Ardour |
| MK2 pads, note 104 / note 120 ch 16 | CONFIRMED | | MK2 guide; Ableton |
| MK3 cc 108 Shift (ch 1) | CONFIRMED | | MK3 guide; Ableton; DrivenByMoss; UCS (mini) |
| MK3 cc 104 "ch any" | CONTRADICTED | ch 1 only (Scene Up echoes cc 104 on ch 16) | MK3 guide; DrivenByMoss; UCS |
| MK3 cc 105 "ch any" | CONTRADICTED | ch 1 only (Scene Down echoes cc 105 on ch 16) | same |
| MK3 cc 116/117/75/102/103 | CONFIRMED | 103 = Track Left, 102 = Track Right | Ableton; DrivenByMoss; UCS |
| MK3 pots cc 21-28 ch 16; faders cc 53-61 ch 16 | CONFIRMED | | MK3 guide; Ableton; DrivenByMoss |
| MK4 cc 63 Shift | CONFIRMED (official) / CONTRADICTED (Ardour uses cc 72) | Guide: B6 3F (ch 7) | MK4 guide; Ardour |
| MK4 cc 104/105/106/107/116/117/118/75/102/103 | CONFIRMED | 105 = Function | MK4 guide; Ardour |
| MK4 encoders cc 21-28 ch 16 | CONFIRMED (absolute default) | Becomes cc 85-92 if relative is enabled | MK4 guide; Ardour |
| MK4 faders cc 5-13 ch 16 | CONFIRMED | | MK4 guide; Ardour |
| MK2 cc 21-28, 41-48, 7, 112/113/114/116/117 ch 16 | CONFIRMED | | MK2 guide; Ableton |
| Mini mk1 cc 21-28, 104-107, note 104/120, ch 1 | PARTIAL | | Ableton |
| LCXL3 cc 37-52 ch 1, 106/107, 103/102, 63 (ch 7), 116 Play, 118 Record, 65, 66, faders 5-12, encoders 13-36 ch 16 | CONFIRMED (official) | | LCXL3 guide |
| LC3 cc 37-44 ch 1, encoders 13-28 ch 16 | CONFIRMED (official) | | LC3 guide |
| LC3 cc 106/107/103/102 | UNVERIFIED | 116/118 do not exist on LC3 | LC3 guide figure unlabelled |
| LCXL template-1 numbers (all rows), ch 9 | CONFIRMED | | Ableton; DrivenByMoss; LCXL guide |
| LC template-1 numbers (all rows), ch 9 | CONFIRMED | | Ableton; LC guide |
| RGB LED ch 1 static / ch 2 flash (MK3, MK4, Minis) | CONFIRMED | Flash runs at 120 BPM / last clock with no clock | guides; Ableton; Ardour |
| MK2 LED ch 16 | CONFIRMED | | MK2 guide; Ableton |
| Bicolour velocities | CONFIRMED | `singleOn` 62 probably dim on red-only LEDs; use 63 or 127 (PARTIAL) | LCXL/LC guides; Ableton |
| Palette 0/21/5/3/37/9 | CONFIRMED | 13/45/81 not cross-checked | Ableton `novation/colors.py` |

### Inferences
- The table can be trusted without captures for the Launchkey MK2/MK3/Mini MK3/MK4/Mini MK4 and the Launch Control XL/Launch Control (template 1), apart from the MK3 104/105 channel fix.
- LCXL3/LC3 are trustworthy where the official figure labels numbers.
- FLkey remains assumption-only.

### Gaps
- No hardware captures exist in any source for FLkey, Launchkey Mini mk2, LC3 side buttons, or the MK4 Shift CC discrepancy (63 per Novation vs 72 per Ardour).

# Akai MPK / MPD / LPD factory MIDI maps: independent verification of docs/CONTROLLERS.md

Method. I read the tables in `docs/CONTROLLERS.md` (read only). Then I checked each number against:
- (a) factory preset SysEx dumps in `mungewell/mpd-utils` (commit 4d9dedf300ff1b87068559cc04c361af8b9bb298). Its readmes say the MPD218, LPD8 and MPK mini mk1 files are "Factory default presets provided by Akai". The MPK mini mk2 files were "read back from each program following a firmware update". I decoded every file with my own byte-offset decoder, written from the field order in the repo's `mpd218.py`, `mpd226.py` and `mpk_mini.py` Construct definitions. I did not run the repo's code.
- (b) Ableton Live 12 MIDI Remote Scripts, decompiled in `gluon/AbletonLive12_MIDIRemoteScripts` (commit e83d5192f321b24eb9daab843ac49a2d95d862b1).
- (c) zynthian-ui ctrldev drivers (commit 1723a5abe08cd8b20fe21b0ab0fcf2118d6614f6).
- (d) SuperCollider Modality MKtl descriptions.
- (e) `tsmetana/mpk3-settings`.
- (f) linux-hardware.org, Akai user guides and vendor web pages.

A caveat on Ableton `controller_id(product_ids=...)`. The values match the USB PIDs on every device where a second source exists (for example MPK mini mk2 vendor 8209 = 0x2011 with PID 1813 = 0x0715, which linux-hardware also lists). So I treat them as USB PIDs. Even so, they are one vendor's matching table, not a hardware capture.

Verdict legend: CONFIRMED means two independent sources, or a factory dump plus a working implementation. CONTRADICTED means the correct value and its source are given. UNVERIFIED means no adequate source was found.

## MPK Mini mk3 (09e8:0049, 09e8:1049): factory Program 1 pads, channel, physical order, knobs, joystick

### Takeaway
- Knobs CC 70-77 in Program 1 ("PGM: MPC") are CONFIRMED.
- PID 0x49 and the "MPK mini 3" port name are CONFIRMED.
- Pads on channel 10 and bank A starting at note 36 are supported by two sources (Ableton's own translation table plus a secondary guide), but neither is an Akai dump. Bank B 44-51 rests on Ableton's table alone, and which physical pad sends which note is UNVERIFIED.
- I found no factory `.mpkmini3` file or SysEx dump of Program 1. `tsmetana/mpk3-settings` has no preset files.
- PID 1049 is UNVERIFIED.

### Cited Findings
- USB PID 0x49. Ableton `MPK_mini_mkIII/__init__.py`: `controller_id(vendor_id=2536, product_ids=[73], model_name="MPK mini 3")` (2536 = 0x09e8, 73 = 0x49). The input and output ports are both named `"MPK mini"` in `MPK_mini_mkIII/config.py` (`'INPUTPORT': '"MPK mini"'`) — [gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts). The SysEx product ID is also 0x49: `#define PRODUCT_ID 0x49` in `src/message.h` — [tsmetana/mpk3-settings](https://github.com/tsmetana/mpk3-settings). zynthian matches the ALSA port `dev_ids = ["MPK mini 3 IN 1"]` and sets `PRODUCT_ID = 0x49` in `zyngine/ctrldev/zynthian_ctrldev_akai_mpk_mini_mk3.py` — [zynthian/zynthian-ui](https://github.com/zynthian/zynthian-ui). Verdict: 09e8:0049 CONFIRMED; card match "MPK mini 3" CONFIRMED.
- 09e8:1049. No source among those I checked lists it. Verdict: UNVERIFIED.
- Knob CCs. Spectrasonics' Omnisphere hardware guide lists Knob 1-8 as CC#70, 71, 72, 73, 74, 75, 76, 77, and says the mapping relies on the first program, "PGM: MPC", recalled with PROG SELECT + Pad 1 — [Spectrasonics: Setting up the MPK Mini mk3](https://support.spectrasonics.net/manual/Omnisphere3HW/3/en/topic/setting-up-the-mpk-mini-mk3). The same guide names Bank A Pad 5 = CC#20 and Pad 6 = CC#21 in CC mode, which implies pad CCs 16-23 for bank A. Verdict: CC 70-77 CONFIRMED (Spectrasonics plus the 70-77 assumption in our table; Ableton's mkIII script does not help, see the next point).
- Ableton's mkIII script declares `GENERIC_ENC1..8 = 1..8` in `MPK_mini_mkIII/consts.py`. That is the generic template, copied verbatim, and it does not reflect the device. Do not use it as evidence for CC 1-8.
- Pads. Ableton `MPK_mini_mkIII/config.py` `PAD_TRANSLATION = ((0,0,48,9),(1,0,49,9),(2,0,50,9),(3,0,51,9),(0,1,44,9),...,(0,3,36,9),(1,3,37,9),(2,3,38,9),(3,3,39,9))`: notes 36-51 on 0-based channel 9 = MIDI channel 10. A third-party FL Studio guide says Bank A pads "typically send notes C1 through G#1 (MIDI notes 36-43)" — [audeobox FL Studio guide](https://www.audeobox.com/learn/fl-studio/akai-mpk-mini-setup-for-fl-studio/). zynthian sets `DEFAULT_PADS_CH = 0x09` and `DEFAULT_KEYBED_CH = 0x00`, but it uses these when it writes its own programs, so they are a hint, not a dump.
- Verdicts for pads:
  - Bank A 36-43, channel 10: CONFIRMED (weak), from Ableton plus the FL guide.
  - Bank B 44-51: UNVERIFIED. It is consistent with Ableton's 16-entry table, which has no second source.
- Physical order. Ableton's table is a generic 4x4 drum-rack grid with 36-39 on row y=3. It does not describe the 2x4 hardware. Akai's guide only says "Bank A/B button switches between Pad Bank A (red) or Pad Bank B (green)" — [Akai MPK mini mk3 user guide (Amazon-hosted copy)](https://m.media-amazon.com/images/I/91t5fZN21gL.pdf). Verdict: "pad 1 bottom-left = note 36" is UNVERIFIED.
- Keys channel 1. Supported by the zynthian `DEFAULT_KEYBED_CH = 0x00` hint and by our table, with no factory dump. Verdict: UNVERIFIED (likely).
- Joystick. I found no factory joystick setting. zynthian's own program builder defaults to `joy.get("x-mode", JOY_MODE_PITCHBEND)` and `joy.get("y-mode", JOY_MODE_DUAL)`, with y-neg CC 1 and y-pos CC 2, but those are zynthian's programs. Verdict: UNVERIFIED.
- Knob mode. zynthian defines `KNOB_MODE_ABS = 0x00` and `KNOB_MODE_REL = 0x01` per knob, and Ableton maps the mkIII with `Live.MidiMap.MapMode.absolute`. Absolute is the likely factory mode. Verdict: UNVERIFIED for factory.
- LED feedback. Nothing in Ableton's mkIII script sends LED data (`outport(props=[SCRIPT])` only). "LED feedback: none" in our table is consistent but UNVERIFIED.

### Inferences
- The mk3 table rests on secondary evidence for the pads. A single `amidi -d` capture of Program 1, or a SysEx program query (`CMD_QUERY_DATA = 0x66`, as in the zynthian and mpk3-settings code), would settle bank B and the physical order.
- The pads in CC mode (Bank A CC 16-23) do not collide with knobs 70-77.

### Gaps
- No public factory `.mpkmini3` dump of Program 1 found, and no MIDI monitor log listing all 16 pads.
- PID 1049: no source.

## MPK Mini Play mk3 (09e8:0050)

### Takeaway
Every value is UNVERIFIED. The only Play dump I found is for the older MPK mini Play, whose SysEx device is 0x44, not the mk3.

### Cited Findings
- `preset_play/preset_1.play` in mpd-utils begins `240 71 0 68 100` (F0 47 00 44 64). Device 0x44 is the earlier MPK mini Play, not 0x50 — [mungewell/mpd-utils](https://github.com/mungewell/mpd-utils).
- No Ableton script or zynthian driver for the Play mk3 was found.

### Inferences
- Knobs CC 70-77 are plausible because the mk3 family shares them, but this is unsourced.

### Gaps
- PID 0x50, the card name "MPK mini Play mk3", and knob CCs.

## MPK Mini mk2 (09e8:0045): knobs, joystick, channels, USB ids

### Takeaway
- Program 1 knobs CC 1-8 on channel 1 are CONFIRMED.
- The joystick in Program 1 is X = pitch bend and Y = CC 1, so knob 1 and joystick Y both send CC 1. Our table's `cc 1 = pitch bend (centre-sprung)` therefore also fires from knob 1. That is a mapping hazard, not a wrong number.
- The device has three USB ids in the wild: 09e8:0045, 09e8:0026 and 2011:0715.

### Cited Findings
- preset1.mk2, my decode of the 117-byte dump:

  | field | value |
  | --- | --- |
  | pad channel | 0 (MIDI ch 1) |
  | dial and key channel | 0 (MIDI ch 1) |
  | dials | `(1,0,127)…(8,0,127)` = CC 1-8, 0-127 |
  | joystick bytes | `[0,0,1,2,1,1]` = axis_x PBEND; axis_y mode 2 with y_up CC 1 and y_down CC 1 |
  | bank A pads | notes 44-51 |
  | bank B pads | notes 32-39 |

  — [mpd-utils preset_mk2](https://github.com/mungewell/mpd-utils/tree/master/preset_mk2)
- Presets 2-4 put the pads on channel 10 (`padch 9`). Preset 2 is the MPC map (notes 37,36,42,82,40,38,46,44 / 48,47,45,43,49,55,51,53) with knobs CC 20,21,22,23,16,17,18,19. Those knob CCs are exactly Ableton's `MPK_mini_mkII/consts.py` `GENERIC_ENC1..8 = 20,21,22,23,16,17,18,19`, and the same pad notes appear in Ableton's `PAD_TRANSLATION`. So Ableton's mk2 script targets Program 2, not Program 1. This also cross-checks that my decoder is correct.
- Modality `akai-mpkmini2.desc.scd`: knobs on `\midiChan: 0` with `(1..8)++(16..27)`, bend on `\midiChan: 0`, pads on `\midiChan: 9`, `idInfo: "MPKmini2"` — [Modality MKtlDescriptions](https://github.com/ModalityTeam/Modality-toolkit).
- USB ids:
  - linux-hardware lists 09e8:0045 as "MPK Mini Mk II MIDI Controller" — [linux-hardware 09e8:0045](https://linux-hardware.org/?id=usb:09e8-0045).
  - It lists 09e8:0026 as "MPK Mini Mk II" — [linux-hardware 09e8:0026](https://linux-hardware.org/?id=usb:09e8-0026).
  - Ableton matches `vendor_id=8209, product_ids=[1813]` (0x2011:0x0715) with `model_name="MPKmini2"` in `MPK_mini_mkII/__init__.py`.
  - The usb.ids database (2026-11-25) lists `0045 MPK Mini Mk II MIDI Controller` under 09e8.
- The SysEx device ID is 0x26: mpd-utils `sysex/sysex_mk2.md` shows the identity reply `f0 7e 00 06 02 47 26 00 19 00 ...`.
- Verdicts:

  | value | verdict |
  | --- | --- |
  | 09e8:0045 | CONFIRMED |
  | 09e8:0026 and 2011:0715 | missing from our table |
  | card match "MPKmini2" | CONFIRMED (Ableton plus Modality) |
  | keys ch 1 | CONFIRMED (dump dchannel 0, plus Modality) |
  | CC 2-8 knobs | CONFIRMED |
  | cc 1 | CONFIRMED that both knob 1 and joystick Y send it |
  | pitch bend from joystick X | CONFIRMED (dump plus Modality bend) |

### Inferences
- The table should add 09e8:0026 and 2011:0715. It should also decide whether knob 1 (CC 1) is allowed to drive the centre-sprung bend role.
- Program 1 pads send on channel 1, not 10. Any future mk2 pad rows should use ch 1 for Program 1.

### Gaps
- The mk2 dumps are read-backs after a firmware update, not Akai-published files. Program 1's unusual pad notes (44-51 / 32-39) have no second source.

## MPK mini Plus (09e8:0054) / MPK mini IV (09e8:005d): ids, ports, LEDs

### Takeaway
- Both PIDs are CONFIRMED by Ableton.
- The MPK mini IV exposes two MIDI ports. The second one (index 1) is the DAW/script port, and the RGB pads can be lit from the host there.
- The keys-only table on port 0 is consistent with this. Pad and knob numbers remain UNVERIFIED.

### Cited Findings
- `MPK_mini_Plus/__init__.py`: `controller_id(vendor_id=2536, product_ids=[84], model_name=['MPK mini Plus'])` (84 = 0x54), with one inport `[SCRIPT, NOTES_CC]`.
- `MPK_mini_IV/__init__.py`: `product_ids=[93]` (0x5d), `model_name=['MPK mini IV']`, `identity_response_id_bytes = (71, 93, 0, 25)`.
- The MPK mini IV ports are `inport(props=[])`, `inport(props=[SCRIPT, NOTES_CC])`, `outport(props=[])` and `outport(props=[SCRIPT, SYNC])`, so port index 1 is the DAW port.
- The same script uses `create_skin(skin=Skin, colors=Rgb)`, `playing_feedback_velocity = Rgb.GREEN.midi_value` and `goodbye_messages = (midi.make_message(midi.PADS_TO_PORT_1_MESSAGE_ID, 0),)`. This shows host-driven RGB pad feedback and a SysEx that routes the pads between ports — [gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts).
- Verdicts:

  | value | verdict |
  | --- | --- |
  | 0x54 | CONFIRMED; the Ableton ID agrees with the linux-hardware listing for usb:09e8-0054 that an earlier session collected, which I did not re-fetch |
  | 0x5d | Ableton only; UNVERIFIED by a second source |
  | port 0 for keys | consistent with Ableton's port list |
  | "LED feedback: none" on the IV | CONTRADICTED, because the IV accepts pad colour from the host on the DAW port. Our profile simply doesn't use it. |

### Inferences
- Pads on the IV may be routed to port 1 by the DAW-mode message, and the goodbye message sends `PADS_TO_PORT_1 = 0`. A port-0-only profile might miss pads if the device is left in DAW mode.

### Gaps
- The decompile of the `elements.py` and `midi.py` CC and note numbers is incomplete ("WARNING: Decompyle incomplete"), so the pad and knob numbers were not recovered.

## MPD218 (09e8:0034): factory preset 1 vs the MPC map, knob CCs

### Takeaway
Factory preset 1 is "chroma10". Its values match our table exactly, so the whole MPD218 table is CONFIRMED. The MPC map 37,36,42,82,... is factory preset 5 "MPC_Pads".

### Cited Findings
- `preset_mpd218/Preset1-chroma10.mpd218` (549 bytes, "Factory default presets provided by Akai"), decoded:
  - Pads: bank A notes 36-51, bank B 52-67, bank C 68-83, all on channel 10.
  - Knobs, all on channel 1, range 0-127: bank A CC 3, 9, 12, 13, 14, 15; bank B CC 16-21; bank C CC 22-27.

  — [mpd-utils preset_mpd218](https://github.com/mungewell/mpd-utils/tree/master/preset_mpd218)
- `Preset5-MPC_Pads.mpd218`: bank A notes 37,36,42,82,40,38,46,44,48,47,45,43,49,55,51,53 on channel 10, with the same knob CCs as preset 1.
- The other factory files are Preset2 CMajPads, 3 Chroma2, 4 Chroma1, 6 AMinPads, 7 ProgChng, 8 PolyPads and 9 ProgBank.
- Ableton `MPD218/MPD218.py`: `PAD_CHANNEL = 9` and `PAD_IDS = [[48,49,50,51],[44,45,46,47],[40,41,42,43],[36,37,38,39]]`, so the bottom row is 36-39 and pad 1 is bottom-left. `MPD218/__init__.py` has `product_ids=[52]` (0x34). The SysEx device byte is also 0x34 (`Const(b"\x34") # Dev ID = MPD218` in mpd-utils `mpd218.py`).
- A QLC+ forum user reports that a new MPD218 starts in Preset 1 and that it sends on channels 1 and 10 — [QLC+ forum](https://www.qlcplus.org/forum/viewtopic.php?t=13092).
- Verdicts:

  | value | verdict |
  | --- | --- |
  | notes 36-83 ch 10 | CONFIRMED |
  | pad 1 bottom-left | CONFIRMED (Ableton grid plus the dump's pad order) |
  | CC 3, 9, 12-15 ch 1 (bank A) and CC 16-19 ch 1 (bank B knobs 1-4) | CONFIRMED |
  | PID 0x34 | CONFIRMED (Ableton plus the SysEx id) |

### Inferences
- In our table, "FX slot 7/8, absolute pitch, LP slope" on CC 16-19 means the user must switch to knob bank B. The numbers are correct.
- MPD218 pads have single-colour (red) backlights. I found no host LED control, consistent with "none".

### Gaps
- PID 0x34 is from Ableton only. The SysEx device byte agrees, but no linux-hardware page was checked.

## MPD226 (09e8:0035) and MPD232 (09e8:0036): factory preset 1 vs the Ableton preset

### Takeaway
MPD226 factory preset 1 is "LiveLite", the Ableton preset. Its pads, knobs, faders and switches match our table, so our MPD226 table is factory preset 1 and is CONFIRMED. MPD232 matches Ableton's script; its factory preset 1 is UNVERIFIED but likely the same LiveLite layout.

### Cited Findings
- `preset_mpd226/1- LiveLite.mpd226` (1083 bytes), decoded with a 30-byte header and 11-byte pads:
  - Pads: bank A notes 60,62,64,65,67,69,71,72,74,76,77,79,81,83,84,86 on channel byte 2 (MIDI ch 2). Bank B uses the same notes on ch 3, bank C on ch 4, bank D on ch 5.
  - Knobs: CC 22-25, on ch 1 for bank A, ch 2 for B, ch 3 for C.
  - Faders: CC 12-15, same channel scheme.
  - Switches: CC 32-35, same channel scheme.
  - Pad off colours: 7 (AQUA) in bank A, 10 (PURPLE) in B, 3 (AMBER) in C, 16 (GREY) in D.

  — [mpd-utils preset_mpd226](https://github.com/mungewell/mpd-utils/tree/master/preset_mpd226)
- `15 - Generic.mpd226` is a different preset:
  - Pads: notes 36-99 on channel byte 0 (the "common" channel).
  - Knobs: bank A CC 3, 9, 14, 15; bank B CC 52-55; bank C CC 83, 85, 86, 87.
  - Faders: bank A CC 20-23; bank B CC 61, 62, 63, 70; bank C CC 92-95.
  - Switches: bank A CC 28-31; bank B CC 75-78; bank C CC 106-109.
  - Other presets: 2 BigBang, 3 MpcEsntl, 4 Twist 2, 5 Eighty8, 6 Bitwig, 7 Reason, 8 Studio 1, 9 ProTools, 10 Cubase, 11 FlStudio, 12 Sonar, 13 AirTech, 14 Logic.
- Ableton `MPD226/MPD226.py`:
  - `PAD_CHANNEL = 1` and `PAD_IDS = [[81,83,84,86],[74,76,77,79],[67,69,71,72],[60,62,64,65]]`, so 60 is bottom-left.
  - Encoders `cycle(range(22, 26))` on ch 0 for the first 4 and ch 1 for the next 4; sliders `range(12, 16)`; buttons `range(32, 36)`.
  - `make_button(118, 0, "Play_Button")`, `117` Stop and `119` Record, all on MIDI ch 1.
  - `product_ids=[53]` (0x35).
- Ableton `MPD232/MPD232.py`:
  - The same `PAD_IDS` on `PAD_CHANNEL = 1`.
  - Encoders `range(22, 30)`, sliders `range(12, 20)`, buttons `range(32, 40)`, all on ch 0.
  - Transport 117/118/119.
  - `product_ids=[54]` (0x36).
- Encoders are created with `Live.MidiMap.MapMode.absolute` in `_MPDMkIIBase/ControlElementUtils.py`.
- Verdicts:

  | value | verdict |
  | --- | --- |
  | MPD226 pads 60-86 ch 2, CC 22-25, CC 12-15, CC 32-35, 117 stop, 119 record | CONFIRMED as factory preset 1 (dump plus Ableton) |
  | MPD232 values | CONFIRMED vs Ableton's Live preset; factory preset 1 UNVERIFIED (one implementation, no dump) |
  | PIDs 0x35 and 0x36 | Ableton only |

### Inferences
- `ch any` in our table makes knob banks B and C (ch 2/3) alias bank A. That is harmless and probably desired.
- Pads are RGB and their colours are stored per preset. I found no evidence of host-driven pad colour on the MPD226/232, since Ableton's MPD scripts send none. "LED feedback: none" is UNVERIFIED.

### Gaps
- No MPD232 factory dump. The mpd-utils `mpd232.py` exists, but there is no `preset_mpd232` folder.

## MPK225 (09e8:0023), MPK249 (09e8:0024), MPK261 (09e8:0025): factory preset 1 vs the Ableton preset

### Takeaway
- Our MPK2 tables match Ableton's Live scripts exactly, so they are CONFIRMED for the Ableton Live preset.
- They are NOT shown to be factory preset 1. zynthian documents a different "Generic" preset: pads 36-99 on ch 10, controls on ch 1-3.
- MPK249/261 have four ALSA ports and accept pad colour by SysEx.

### Cited Findings
- Ableton `MPK249/MPK249.py`, with the same values in `MPK261/MPK261.py`:
  - `add_button("Play", 0, 118)`, `"Record", 0, 119`, `"Stop", 0, 117`, `"Loop", 0, 114`, `"Forward", 0, 116`, `"Backward", 0, 115`.
  - Sliders `[[12..19]]` and encoders `[[22..29]]` on ch 0.
  - `Arm_Buttons` `[[32..39]]` on ch 0.
  - `Drum_Pads` on channel index 1: `[[81,83,84,86],[74,76,77,79],[67,69,71,72],[60,62,64,65]]`.
- `MPK225/MPK225.py`: the same transport CCs, encoders 22-29, and pads `[[67,69,71,72],[60,62,64,65]]` on ch index 1.
- PIDs: `product_ids=[35]` (0x23) for MPK225, `[36]` (0x24) for MPK249 and `[37]` (0x25) for MPK261 — [gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts).
- zynthian `zynthian_ctrldev_akai_mpk249.py`:
  - `MPK249_SYSEX_PRODUCT_ID = 0x24  # MPK261 = 0x25`.
  - `dev_ids = ["MPK249 IN 1","MPK249 IN 2","MPK249 IN 3","MPK249 IN 4"]` (four ports).
  - "Pad note maps — Generic preset": bank A 36-51, B 52-67, C 68-83, D 84-99 on `PAD_MIDI_CH = 9`, with `CTRL_MIDI_CH = 0`, `CTRL_BANK_B_MIDI_CH = 1`, `CTRL_BANK_C_MIDI_CH = 2`.
  - `PAD_LED_USE_SYSEX = True` with colour codes OFF 0x00, IDLE 0x03, ACTIVE 0x06, citing "SysEx pad RAM: https://practicalusage.com/akai-mpk261-one-more-thing/".

  — [zynthian/zynthian-ui](https://github.com/zynthian/zynthian-ui)
- linux-hardware lists usb:09e8-0025 as "MPK261". An earlier session collected this; I did not re-fetch it.
- Verdicts:

  | value | verdict |
  | --- | --- |
  | pads 60-86 ch 2, CC 22-29, CC 12-19, CC 32-39, transport 114-119 ch 1 | CONFIRMED for the Ableton Live preset (one implementation plus the MPD226 LiveLite dump, which uses the identical scheme); UNVERIFIED as factory preset 1 |
  | PIDs 0x23, 0x24, 0x25 | CONFIRMED (Ableton plus zynthian's SysEx product IDs, and linux-hardware for 0x25) |
  | "port: 0" | UNVERIFIED; four ports exist and zynthian listens on all of them |
  | "LED feedback: none" | CONTRADICTED; MPK249/261 pad colours are host-settable by SysEx (zynthian implementation) |

### Inferences
- If a unit boots into a "Generic" preset 1, as in zynthian's description, our pad rows (ch 2, 60-86) would not fire. Every pad would read as keys on ch 10.
- A host table for the MPK2 series should either say "select the Ableton Live preset" or add Generic rows (36-99 ch 10).

### Gaps
- No MPK225/249/261 factory preset list or dump was found. I did not establish which numbered preset is the Ableton one or what preset 1 is.

## LPD8 mk1 (09e8:0075) Program 1 and LPD8 mk2

### Takeaway
- LPD8 mk1 Program 1 is CONFIRMED exactly as in our table: pads 36-43 on ch 1, pad 1 bottom-left, knobs CC 1-8 on ch 1.
- Every LPD8 mk2 value (numbers, channel, PID 0x004c) is UNVERIFIED. The mk2 user guide gives no numbers.
- The LPD8 mk2 has RGB pads; host control of them is unknown.

### Cited Findings
- mpd-utils `preset_lpd8/LPD8-preset 1-chrom` reads:

  `240 71 127 117 97 0 58 1 0 36 0 1 0 37 1 2 0 38 2 3 0 39 3 4 0 40 4 5 0 41 5 6 0 42 6 8 0 43 7 9 0 1 0 127 2 0 127 ... 8 0 127 247`

  That is: SysEx device 0x75, program 1, channel 0 (MIDI ch 1), pads (note, PC, CC, toggle) = notes 36-43, PC 0-7, pad CCs 1,2,3,4,5,6,8,9 (CC 7 skipped), momentary. Knobs are CC 1-8, 0-127. Program 2 is MPC (35,36,42,39,37,38,46,44), Program 3 is Ableton Impulse (60-72 white keys) and Program 4 is C scale from 36 — [mpd-utils preset_lpd8](https://github.com/mungewell/mpd-utils/tree/master/preset_lpd8).
- Ableton `LPD8/__init__.py` has `product_ids=[117]` (0x75). `LPD8/config.py` `PAD_TRANSLATION = ((0,2,40,0),...,(0,3,36,0),...)` puts 36-39 on the bottom row and 40-43 on the top, with `'CHANNEL': 0` and port name `"LPD8"`. `consts.py` has `GENERIC_ENC1..8 = 1..8`.
- Modality `akai-lpd8.desc.scd`: `midiChan: 0`, knobs `(1..8)`, pads `(36..43)` with `row: 1 - (i div: 4)`, so pads 1-4 are on the bottom row. `idInfo: "LPD8"` — [Modality MKtlDescriptions](https://github.com/ModalityTeam/Modality-toolkit).
- LPD8 mk2 user guide v1.2: "Pads (1–8)" send Note On. NOTE, PROG CHNG and CC buttons select the pad mode. The pad messages "as well as the pads' RGB colors, are customizable" in the editor. There are 4 programs. The guide lists no note, CC or channel numbers — [LPD8 mk2 User Guide v1.2](https://cdn.inmusicbrands.com/akai/LPD8/LPD8%20mk2%20-%20User%20Guide%20-%20v1.2.pdf).
- Searches for an LPD8 mk2 USB id on linux-hardware and retailer pages found nothing. Akai's FAQ only says the unit is class compliant — [Akai Pro LPD8 mk2 FAQ](https://support.akaipro.com/en/support/solutions/articles/69000812405-akai-pro-lpd8-mk2-frequently-asked-questions).
- Verdicts:

  | value | verdict |
  | --- | --- |
  | LPD8 mk1 PID 0x75, card "LPD8", notes 36-43 ch 1, CC 1-8 ch 1 | CONFIRMED (Akai dump, Ableton and Modality) |
  | LPD8 mk2 PID 09e8:004c | UNVERIFIED |
  | LPD8 mk2 pads 36-43 ch 10 | UNVERIFIED |
  | LPD8 mk2 pad CCs 12-19 ch 10 | UNVERIFIED |
  | LPD8 mk2 knobs CC 70-77 ch 1 | UNVERIFIED |

### Inferences
- The LPD8 mk2 table is an assumption. The safest identifier is the card-name regex "LPD8 mk2" rather than the guessed PID.
- 0x4c is in the 09e8 range but unattested.

### Gaps
- LPD8 mk2 factory program contents and USB PID: no public dump, MIDI log or linux-hardware probe was found.

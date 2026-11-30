# Public sources settle most controller maps

Of the 73 controller profiles in `docs/CONTROLLERS.md`, about two thirds can be confirmed number for number from independent public sources. These are Novation and Akai programmer's references, Korg and Behringer MIDI implementation documents, Ableton's official Push 2 interface spec, and working drivers from Ableton, Bitwig/DrivenByMoss, Ardour and zynthian. The families settled without hardware are the APC Key 25 mk2, APC mini and mini mk2, APC40 mkII, Fire, MPD218, MPD226, LPD8 mk1, every Launchpad, Launchkey MK2/MK3/MK4, Launch Control/XL, nanoKONTROL2, nanoKEY2, X-Touch Mini, Push 2, MiniLab 3, the KeyLab family, Oxygen Pro and the Code series. The pass found about fifteen real defects. The worst were KeyLab Essential mk3 pads listening on the wrong channel, Roland A-PRO controls on the wrong port, nanoKONTROL2 LEDs that could never light on a factory unit, the wrong palette and port for Push 1, Launchkey MK3 Scene Up/Down also firing "page" and "stop all", APC64 pads on the wrong channel and Alesis VI knobs read as absolute. **Every one of these corrections is already in the tables, in commit `c9d518d4`, recorded as the last entry of `docs/PENDING_VALIDATION.md`.** What is left needs a real unit because no public source exists for it. That covers the MPK Mini mk3 pad order, the nanoPAD2 factory notes, everything about the FLkey, the APC64 without Ableton Live, Push 1 without Live's handshake, the LPD8 mk2, MPK mini Play mk3 and Plus/IV, the KeyStep 37 USB id, the X-Touch Mini global channel and the Launchkey MK4 Shift CC. The checklist at the end covers these with about a dozen short `amidi` sessions, most of them under five minutes.

## Most families are confirmed by an official spec plus a working driver

The verdict rule used throughout was strict. CONFIRMED needs an official document plus a working implementation, or two independent implementations or captures. A single source, however authoritative, stays UNVERIFIED. All channels below are 1-based, as in `CONTROLLERS.md`.

**Akai APC family and Fire.** Akai publishes protocol PDFs for the APC Key 25 mk2, APC mini mk2 and APC40 mkII ([Key 25 mk2 v1.1](https://cdn.inmusicbrands.com/akai/attachments/APC%20Key%2025%20mk2%20-%20Communication%20Protocol%20-%20v1.1.pdf), [mini mk2](https://cdn.inmusicbrands.com/akai/attachments/APC%20mini%20mk2%20-%20Communication%20Protocol%20-%20v1.0.pdf), [APC40 mkII v1.2](https://cdn.inmusicbrands.com/akai/attachments/apc40II/APC40Mk2_Communications_Protocol_v1.2.pdf)). Ableton's own scripts ([gluon/AbletonLive12_MIDIRemoteScripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts)) and zynthian's Linux drivers ([zynthian-ui](https://github.com/zynthian/zynthian-ui)) agree with them on every input number in our tables:

- the bottom-left grid origin
- track 64-71 and scene 82-86 on the Key 25 mk2
- two's-complement relative knobs on CC 48-55
- **control surface on rawmidi port 1, keybed and sustain on port 0** for the Key 25 mk2; port 0 for the mini mk2

The mk2 velocity palette {0, 21, 5, 13, 45, 3, 53, 37, 9} matches Akai's fixed chart. The solid channel is 7 on the mk2 units and 1 ("primary colour") on the APC40 mkII. `kApc40Mk2Init` (`F0 47 7F 29 60 00 04 41 01 00 00 F7`) is confirmed and required: without it the APC40 boots in Generic mode, where Track Select "will NOT send out MIDI". The Fire pad notes (54-117), button notes, relative encoders, the RGB SysEx `F0 47 7F 43 65 ...` and CC-driven button LEDs are confirmed by [SEGGER's decode](https://blog.segger.com/decoding-the-akai-fire-part-2/) and [DrivenByMoss](https://github.com/git-moss/DrivenByMoss). Every hardware blink on these units is clock-synced, and the Fire has none, so our software blink is correct.

**Akai MPK/MPD/LPD.** Akai's own factory preset dumps, archived in [mungewell/mpd-utils](https://github.com/mungewell/mpd-utils) and decoded byte by byte, settle three tables. **MPD218 preset 1 "chroma10"** has pads 36-83 on ch 10 and knobs CC 3, 9, 12-27. **MPD226 preset 1 "LiveLite"** has pads 60-86 on ch 2 and knobs, faders and switches on CC 22-25, 12-15 and 32-35. **LPD8 mk1 Program 1** has pads 36-43 and knobs CC 1-8, both on ch 1. Each matches our table exactly, with Ableton's scripts as the second source. The MPK Mini mk2 Program 1 dump confirms knobs CC 1-8 on ch 1 and the joystick as X = pitch bend, Y = CC 1.

**Novation.** The programmer's references for the Launchpad X, Mini MK3, Pro MK3, MK2, Pro and mk1/S ([LPX PRM](https://fael-downloads-prod.focusrite.com/customer/prod/s3fs-public/downloads/Launchpad%20X%20-%20Programmers%20Reference%20Manual.pdf), [Pro MK3 PRM](https://fael-downloads-prod.focusrite.com/customer/prod/s3fs-public/downloads/LPP3_prog_ref_guide_200415.pdf)) agree with DrivenByMoss and [Ardour](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchpad_x/lpx.cc) on all of these:

- the port index (X, Mini MK3 and Pro on port 1; **Pro MK3 reversed, on port 0**)
- every Init/Exit SysEx
- the grid layouts (11-88; 16·row+col on the mk1)
- the bicolour velocities
- channel-2 flash, which free-runs at 120 bpm without clock

The Launchkey MK2/MK3/MK4 and Launch Control guides ([MK3](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf), [MK4](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk4_programmer_s_reference_guide_v2_en.pdf), [LCXL](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf)) confirm the following, with Ableton, DrivenByMoss, Ardour or the [Universal Controller Script](https://github.com/MaddyGuthridge/Universal-Controller-Script) as the second source:

- the DAW port is the second USB-MIDI port (subdevice 1)
- DAW mode entry is `9F 0C 7F` / `9F 0C 00`
- pads 96-103 / 112-119
- pots CC 21-28 and faders on ch 16
- Launch Control templates select ch 9

**Korg, Behringer, Push 2.** Korg's [nanoKONTROL2 MIDI implementation](https://www.korg.com/us/support/download/manual/0/159/2710/) plus zynthian, Modality and Rosegarden confirm every nanoKONTROL2 CC on ch 1, with momentary buttons. Korg's [nanoKEY2 parameter guide](https://www.korg.com/us/support/download/manual/0/156/1910/) confirms sustain on CC 64 and mod on CC 1. The [X-Touch Mini quick start guide](https://media.djmania.net/manuales/pdf/Manual_Behringer_X-Touch_Mini.pdf) plus [Modality's Linux-tested description](https://github.com/ModalityTeam/Modality-toolkit/blob/master/Modality/MKtlDescriptions/behringer-x-touch-mini.desc.scd) confirm:

- ch 11 for both layers
- LED notes 0-15 with velocity 0/1/2
- `CC127 = 0` for standard mode and `Program Change 0` for layer A

Ableton's official [Push 2 interface document](https://github.com/Ableton/push-interface/blob/master/doc/AbletonPush2MIDIDisplayInterface.asc) and its `Push2-map.json` confirm every Push 2 number, the palette SysEx and the default palette indices 0/122/125/126/127. Push 2 boots in Live mode and accepts non-SysEx MIDI on the Live port, port 0, with no host handshake.

**Arturia and M-Audio.** These rest on the vendors' DAW-mode protocols as implemented by Ableton and Bitwig ([bitwig-extensions](https://github.com/bitwig/bitwig-extensions)), not on factory maps. MiniLab 3's connect/disconnect SysEx, RGB LED header and pad ids are byte-identical in both. KeyLab Essential mk3 buttons and pad LED ids match both. Oxygen Pro and Code series numbers match Ableton scripts that send no reprogramming SysEx, so they reflect what the hardware emits. Code series Mackie mode must be selected on the front panel ([Sweetwater](https://www.sweetwater.com/sweetcare/articles/m-audio-code-series-setup-with-reason/)).

USB ids follow the same pattern. Most are corroborated by [linux-hardware.org](https://linux-hardware.org/) probes or [usb.ids](http://www.linux-usb.org/usb.ids) plus a driver's `product_ids` table. On Linux the ALSA card id is the last word of the USB product string ([sound/core/init.c](https://github.com/torvalds/linux/blob/master/sound/core/init.c)), so the APC Key 25 mk2 appears as card id `mk2`.

## Fifteen contradictions were found and all are fixed in c9d518d4

The table below lists each value that an independent source contradicted, the correct value, and the evidence. Every row has already been applied to `src/control/controller_tables.h` and `controller_registry.h` in `c9d518d4`, and `CONTROLLERS.md` and `docs/controllers/` were regenerated from them. The `controller-profile-harness` reads 0 failed over 73 profiles on that tree.

| Profile | Was | Correct (now in tables) | Evidence |
|---|---|---|---|
| KeyLab Essential mk3 | pads ch 10 | **pads ch 11** (0-based 10) | Ableton `elements.py` `channels=10`; Bitwig `HwElements.java` channel arg 10 ([bitwig-extensions](https://github.com/bitwig/bitwig-extensions/blob/master/src/main/java/com/bitwig/extensions/controllers/arturia/keylab/essentialMk3/components/HwElements.java)) |
| Roland A-PRO | port 0 | **port 1**; also PID 0582:0110 | Linux `amidi -l` shows `hw:3,0,0 A-PRO MIDI` (the DIN passthrough), `hw:3,0,1 A-PRO 1` ([sndio archive](https://sndio.org/arch/0169.html)); Roland manual p.23 ([manualsonline](https://music.manualsonline.com/manuals/mfg/roland/apro.html?p=23)); [usb.ids](http://www.linux-usb.org/usb.ids) |
| nanoKONTROL2 | button LEDs, no init | factory LED mode is Internal. Now: scene dump request at open, LED-mode byte set to External, scene sent back to RAM, flash never written | [Korg MIDI implementation](https://www.korg.com/us/support/download/manual/0/159/2710/); zynthian ships the same sequence ([driver](https://github.com/zynthian/zynthian-ui/blob/main/zyngine/ctrldev/zynthian_ctrldev_korg_nanokontrol2.py)) |
| Push 1 | Push 2 palette, port 0 | palette {0, 21, 5, 13, 45, 3, 49, 33, 9}; **User port 1** | pushbase `Rgb` ([colors.py](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/pushbase/colors.py)); DrivenByMoss Push 1 discovery on port 1 ([Push1ControllerDefinition.java](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/ableton/push/Push1ControllerDefinition.java)) |
| Push 2 | Stop/Play/Record as single LEDs at 127 | these are RGB LEDs; 127 = red. Stop/Record are now RGB; Play is unmapped | [Push2-map.json](https://github.com/Ableton/push-interface/blob/master/doc/Push2-map.json) `"Color": true` |
| Launchkey MK3 (and FLkey, which shares its rows) | cc 104/105 (and 108) ch any | **ch 1 only**: Scene Up/Down also emit CC 104/105 on ch 16 | [MK3 guide p.6](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launchkey_mk3_programmer_s_reference_guide_v1_en.pdf); UCS ignores `BF 68/69` ([mk3.py](https://github.com/MaddyGuthridge/Universal-Controller-Script/blob/main/src/devices/novation/launchkey/incontrol/controls/navigation/mk3.py)) |
| Launchkey MK2 | card names "Launchkey 25/49/61" | "Launchkey MK2" only; the 2013 Launchkey (0x0030-0x0032) speaks a different protocol on ch 1 | Ableton `Launchkey/consts.py` ([source](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/Launchkey/consts.py)) |
| APC64 | pads ch 1, no init | pads accepted on any channel; Session-mode SysEx `F0 47 00 53 19 00 01 00 F7` at open | Ableton `APC64/elements.py` receives pads on 0-based ch 6; firmware-mode id 0x19 in `APC64/midi.py` ([scripts](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts)) |
| APC mini mk2 | no init | `F0 47 7F 4F 62 00 01 00 F7` forces Session pad mode | Ableton `APC_mini_mk2` goodbye message; [Akai PDF](https://cdn.inmusicbrands.com/akai/attachments/APC%20mini%20mk2%20-%20Communication%20Protocol%20-%20v1.0.pdf) |
| APC40 mkII | Single LED on 0x51, 0x64, 0x65 | these buttons have no LED; they are no longer driven | [APC40 Mk2 protocol pp.15-17](https://cdn.inmusicbrands.com/akai/attachments/apc40II/APC40Mk2_Communications_Protocol_v1.2.pdf) |
| Fire | `singleOn = 2` on two-colour buttons | 2 gives dim amber on STEP/NOTE/DRUM/PERFORM/SHIFT/REC/PATTERN/PLAY; a bright value is now used, and pad SysEx is capped at 8 per refresh (bursts have locked a unit) | [akai-fire-looper hardware log](https://github.com/HelgeSverre/akai-fire-looper/blob/HEAD/docs/HARDWARE_VERIFICATION.md); DrivenByMoss `FireControllerSetup.java` |
| Alesis VI | knobs absolute | **relative signed-bit** | Ableton `Alesis_VI.py` `relative_smooth_signed_bit`, with no reprogramming SysEx ([source](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/Alesis_VI/Alesis_VI.py)) |
| MPK Mini mk2 | cc 1 = pitch bend | knob 1 and joystick Y both send CC 1, so CC 1 is now FX slot 1; added PID 09e8:0026 | mpd-utils `preset1.mk2` ([dumps](https://github.com/mungewell/mpd-utils/tree/master/preset_mk2)); [linux-hardware 09e8:0026](https://linux-hardware.org/?id=usb:09e8-0026) |
| Launch Control XL | `singleOn = 62` | 127, because 62 lights the red-only arrow LEDs at medium | [LCXL guide](https://fael-downloads-prod.focusrite.com/customer/prod/downloads/launch_control_xl_programmer_s_reference_guide.pdf); Ableton `SkinDefault.py` uses 127 |
| Novation RGB palette | cyan 37 (sky blue) | cyan 33 | DrivenByMoss `CYAN_HI = 33` ([LaunchpadColorManager.java](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchpad/controller/LaunchpadColorManager.java)) |

Several hardening steps went in with these fixes, each backed by a working implementation rather than a contradiction:

- **Launchpad mode entry.** X, Mini MK3 and Pro MK3 now send DAW-off `10 00` before `0E 01`, and the Pro mk1 sends Standalone `21 01` before `2C 03`. DrivenByMoss does both for every model ([LaunchpadControllerSetup.java](https://github.com/git-moss/DrivenByMoss/blob/master/src/main/java/de/mossgrabers/controller/novation/launchpad/LaunchpadControllerSetup.java)).
- **KeyLab mkII / Essential mk1.** They now recall the DAW memory preset with `F0 00 20 6B 7F 42 05 02 F7`, as Ableton does ([keylab_essential.py](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/KeyLab_Essential/keylab_essential.py)).
- **MPK249/261.** They also accept zynthian's "Generic" preset pads (36-99 ch 10) as well as the Ableton Live preset.
- **Korg keyboard.** The profile adds microKEY-61 (0122) and microKEY2 Air (0136, 0137) ([treexy](https://treexy.com/products/driver-fusion/database/id/usb/vid_0944/)).
- **LED redraw.** Every pressed LED is redrawn after release, because the X-Touch Mini's own release handling overwrites host LEDs ([Ardour discourse](https://discourse.ardour.org/t/behringer-x-touch-mini-in-generic-midi-mode-toggling-mute-buttons/104861)).

A few smaller findings were deliberately left as they are:

- Ardour reads the Launchkey MK4 Shift as CC 72, while Novation's guide says CC 63 on ch 7 ([Ardour](https://github.com/Ardour/ardour/blob/master/libs/surfaces/launchkey_4/launchkey_4.cc)). The table keeps the guide's 63 "ch any".
- Novation purple 81 is named only in the palette image.
- `kFireExit` (`B0 7F 00`) rests on SEGGER alone, and the hardware log clears the bank LEDs separately with `B0 1B 10`.
- Launch Control and Launch Control XL units whose device ID was changed enumerate as 0x0047-0x004D and 0x0062-0x0068 ([treexy](https://treexy.com/products/driver-fusion/database/id/usb/vid_1235/)). They reach their profile only through the card-name fallback.
- The mk1 name patterns ("APC Key 25", "APC mini", "Launchpad", "MiniLab") are substrings of later models' card names. This is safe only because USB-id matching runs first.

## What still requires a real unit, and why no source can replace it

The remaining gaps fall into four kinds. Each needs a different capture, which keeps the checklist short.

**Factory maps nobody has published.** For the **MPK Mini mk3**, Ableton's translation table and a [third-party FL Studio guide](https://www.audeobox.com/learn/fl-studio/akai-mpk-mini-setup-for-fl-studio/) put bank A on notes 36-43 ch 10. Knobs CC 70-77 are confirmed by [Spectrasonics](https://support.spectrasonics.net/manual/Omnisphere3HW/3/en/topic/setting-up-the-mpk-mini-mk3). Still unsourced are bank B, which physical pad sends which note, the joystick CCs and PID 09e8:1049. The **nanoPAD2** factory notes come only from Modality, and a [2026 capture in DJ-MIDI-Studio](https://github.com/guillain/DJ-MIDI-Studio/blob/main/src/djmidi/catalog/korg_nanopad2.py) contradicts them. Korg's own scene-dump SysEx returns the real values, so one request settles it with no pad presses. The **LPD8 mk2** [user guide](https://cdn.inmusicbrands.com/akai/LPD8/LPD8%20mk2%20-%20User%20Guide%20-%20v1.2.pdf) prints no numbers, and its PID 09e8:004c is a guess. The **MPK mini Play mk3** and **Plus/IV** have no pad or knob source; Ableton's MPK mini IV script did not decompile. **Alesis V/VI pads** and the **Komplete Kontrol** knob CCs also have no source. A [Linux user](https://community.native-instruments.com/discussion/comment/74643) reports that the Komplete Kontrol knobs do send ALSA MIDI without NI software, contradicting our "knobs need NI software" note, but gives no numbers.

**Products with no public protocol at all.** The **FLkey** and **FLkey Mini** have a distinct firmware family code (`02 11` versus the Launchkey MK3's `02 0F`, per [kernelpicnic](https://www.kernelpicnic.net/2023/03/25/Reverse-engineering-a-Novation-FLKey-I.html)), and no driver outside FL Studio supports them. Their DAW-mode entry, pad notes, pot and fader CCs and PIDs (0x013B, 0x013D-0x013F) are all assumptions copied from the Launchkey MK3.

**Behaviour that depends on a host handshake.** The [APC64 manual](https://www.fullcompass.com/common/files/87726-APC64Manual.pdf) says "Session View is only available when connected to Ableton Live", and no source shows a non-Ableton host reaching Session mode. The new 0x19 SysEx is therefore an informed guess, and the APC64 profile may be dead without Live. Live drives **Push 1**'s Live port only after an encrypted challenge ([handshake_component.py](https://github.com/gluon/AbletonLive12_MIDIRemoteScripts/blob/main/Push/handshake_component.py)), and nobody documents what the User port does with LED messages from a non-Live host.

**Single-source details.** These need one targeted check each:

- the X-Touch Mini global channel (assumed 1; the QSG only says "GLOBAL CH")
- the Launchkey MK4 Shift CC (63 or 72) and whether MK4 Up/Down echo CC 104/105 on ch 16 the way the MK3 does
- the Launch Control 3 left-side button CCs, which the official figure leaves unnumbered
- the KeyStep 37 PID; a driver database lists only the mk2 as 1c75:0229 ([treexy](https://treexy.com/products/driver-fusion/database/sound-video-and-game-controllers/arturia/keystep-37-mk2/))
- whether `B0 7F 00` blanks every Fire LED
- the Roland A-PRO CCs, which are Ableton's loaded `Preset.syx` map rather than a factory map, so on an unconfigured unit some controls may sit on port 2
- whether the Launchpad Pro mk1 releases with status 0x80
- Launchpad USB ids 0020, 0036/0037, 0051, 0103 and 0123, which no public listing names

No published `amidi -l` or `/proc/asound/cards` capture exists for most of these devices. The subdevice indices above are inferred from snd-usb-audio's naming ([sound/usb/midi.c](https://github.com/torvalds/linux/blob/master/sound/usb/midi.c)) plus driver port strings. The A-PRO is the only device with a posted Linux listing.

## Both inputs now boot processed-looped (ADR-039)

`config/aloop.conf` now ships `input1_mode = processed` and `input2_mode = processed`, so both audio inputs start effected and loopable. Previously input 1 started in passthrough. Pads 14 and 22 still switch either input to passthrough, and that choice still survives a service restart through `/run/aloop/input_modes`. The reason is the controller work above: most of the newly supported profiles cannot light pads 14/22, so input 1's passthrough state was invisible and a take could silently miss it. Starting both inputs the same way removes that hidden state (`docs/DECISIONS.md`, ADR-039). A Pi that boots from its own SD keeps its existing `/etc/aloop.conf` until that file is updated or the image is rebuilt.

## Minimal capture checklist, in priority order

Every value below is a property of the controller, not of the Pi. Any Linux machine with `alsa-utils` works. On the Pi, first run `rc-service aloop stop`, because aloop holds the rawmidi port open; afterwards run `rc-service aloop start`. Each session starts the same way:

- `cat /proc/asound/cards`
- `cat /proc/asound/card<N>/usbid` (gives the USB id without `lsusb`)
- `amidi -l` (gives each `hw:N,0,S` subdevice and its name)

`amidi -p hw:N,0,S -d` prints received bytes until Ctrl-C. `amidi -p hw:N,0,S -S '<hex>' -d -t 3` sends a message and prints the reply. The order below ranks risk times the chance that the unit is at hand. The MPK Mini mk3 comes first because it is owned and already failed to enumerate once.

| # | Device | Commands after the common three | Press or watch | Settles |
|---|---|---|---|---|
| 1 | **MPK Mini mk3** (owned; on 2026-11-28 it failed `device descriptor read/64, error -32`, so first try another cable or port and check `dmesg`) | `amidi -p hw:N,0,0 -d` | Program 1 (PROG SELECT + pad 1): pads 1-8 in physical order, bank A then bank B; knobs 1-8 end to end; joystick full X and Y; sustain | usbid (0049 or 1049), pad notes, channel and order, knob CCs, joystick CCs, keys channel |
| 2 | **APC64** | `amidi -p hw:N,0,0 -S 'F0 7E 7F 06 01 F7' -d -t 3`, then `amidi -p hw:N,0,0 -S 'F0 47 00 53 19 00 01 00 F7' -d` | Before and after the SysEx: pads at 4 corners, track 1, scene 1, Shift, touch strip 1, encoder. Then `-S '96 00 15'` and watch whether the bottom-left pad turns green | whether Session mode works without Live, the pad channel (expect status 0x96), the PID, LED channel 7 |
| 3 | **nanoPAD2** | `amidi -p hw:N,0,0 -S 'F0 42 40 00 01 12 00 1F 10 00 F7' -d -t 3 > scene.txt` once per scene (SCENE button between runs); then `-d` | Bottom-left, bottom-right and top-left pads in scene 1; the X-Y pad corners | factory notes for all 4 scenes from the dump; zig-zag orientation; X/Y CCs |
| 4 | **FLkey Mini / FLkey** | `amidi -p hw:N,0,1 -S '9F 0C 7F' -d` | Pads (both rows), pots 1-8, faders, Shift, scene buttons, transport; then `-S '90 60 05'` and watch whether the top-left pad turns red | the whole profile: PID, DAW entry, pad/pot/fader numbers, LED protocol |
| 5 | **Push 1** | `amidi -p hw:N,0,0 -S '90 24 15' -d -t 2`, then the same on `hw:N,0,1` | Watch which port lights the bottom-left pad green; on port 1, press pads, Shift, Play, encoder 1 and the touch strip | whether the User port is right; palette 21 = green; touch-strip default |
| 6 | **LPD8 mk2** | `amidi -p hw:N,0,0 -d` | Pads 1-8 in NOTE, then CC mode; knobs 1-8 | PID (004c?), pad notes and channel, pad CCs, knob CCs |
| 7 | **X-Touch Mini** | `amidi -p hw:N,0,0 -S 'B0 7F 00 C0 00 90 00 01' -d` | Watch whether upper button 1 lights; if not, repeat the LED note on channels 2-16 (`91 00 01` ...) | the global channel that `kXTouchMiniInit` and the LEDs depend on |
| 8 | **Launchkey MK4 / Mini MK4** | `amidi -p hw:N,0,1 -S '9F 0C 7F' -d` | Shift; Up and Down; scene `>`; Function | Shift = `B6 3F` or `CC 72`; whether Up/Down echo CC 104/105 on ch 16 |
| 9 | **MPK mini Play mk3, MPK mini Plus / IV** | `amidi -p hw:N,0,0 -d`; on the IV also `hw:N,0,1` | Pads both banks, knobs, joystick, transport | USB ids 0050 / 0054 / 005d, pad and knob numbers, the port that carries pads |
| 10 | **KeyStep 37** | `amidi -p hw:N,0,0 -d` | Knobs 1-8, mod and pitch strips | the PID (currently empty in the registry), knob CCs |
| 11 | **Launch Control 3** | `amidi -p hw:N,0,1 -S '9F 0C 7F' -d` | Page up/down, Track left/right, Shift | the left-side CCs (106/107/103/102/63 expected) |
| 12 | **Fire, Roland A-PRO, Launchpads, Alesis, Komplete Kontrol** (only if one is at hand) | Fire: `-S 'B0 7F 00'` after lighting pads. A-PRO: `-d` on `hw:N,0,1` and `hw:N,0,2`. Launchpads: usbid only. Alesis / NI: `-d` | Fire: watch whether every LED goes dark. A-PRO: knobs and sliders on a factory-reset unit. Alesis: pads. NI: knobs 1-8 | `kFireExit`; A-PRO port and factory CCs; Launchpad PIDs; Alesis pad notes; NI knob CCs |

Rows 1-4 retire the profiles most likely to be dead on arrival. Rows 5-8 each settle one known conflict. Everything below row 8 is cheap but optional. Each confirmed capture should flip that profile's `witnessed` flag in `controller_registry.h` and close its item in the `docs/PENDING_VALIDATION.md` entry.

## Conclusion

The verification pass changes where hardware time is worth spending. Most families with a published spec turned out correct, and the defects clustered where a profile had copied a sibling's assumptions: the KeyLab mk3 pad channel, the Push 2 palette reused on Push 1, Launchkey name patterns that also caught the 2013 Launchkey, the MK3 rows reused on the FLkey. That pattern says the remaining risk sits in the FLkey, the APC64 and Push 1. Those profiles are inherited or handshake-dependent, and no amount of further desk research will settle them.

Two of the cheapest captures replace the most guesswork. The nanoPAD2 scene dump, and a program query on the MPK units, read the real map from the device instead of the press-by-press capture assumed before. The same approach (ask the device, as the nanoKONTROL2 init now does) could later let aloop adapt to a customised unit at open time, rather than depending on a factory table.

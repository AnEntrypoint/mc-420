# SMK-37: player's card

M-VAVE SMK-37 PRO and ELITE, by USB or Bluetooth, on the keyboard's **factory preset**. No APC needed.
Not yet checked on a real keyboard: the numbers come from the sources at the end.

**After switching on, move fader 4 once.** The keyboard only reports a fader when it moves; until then the pads are drums.

## Always there

| control | does |
| --- | --- |
| keys | the synth, the keys sample, or the live pitch; at octave 0 the lowest 25 keys are the drums. OCTAVE -/+ on the keyboard shifts them |
| knobs 1-8 | the eight dials: the sound of the chosen effect bank, or the play parameters |
| fader 1, or the pedal | sustain; the top half is on. Both send the same message, so letting go of the pedal ends the sustain even with the fader up |
| fader 2, or the mod wheel | synth modulation |
| fader 3 | low-pass slope |
| **fader 4** | **what the pads do** |
| pitch wheel | bends the synth; bends the live pitch while LIVE is on |

## Fader 4 picks the pads

Bottom of the fader first. Each table is the pads as you see them, top row above bottom row.

**1. Bottom: drums**

| 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **1** | **2** | **3** | **4** | **5** | **6** | **7** | **8** |

Drums 17 to 25 are on the keys.

**2. A quarter up: loopers**

| L9 | L10 | L11 | L12 | L13 | L14 | L15 | L16 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L1** | **L2** | **L3** | **L4** | **L5** | **L6** | **L7** | **L8** |

Press: record. Press: finish and play. Press: mute or unmute. Hold 1 s on a loop: erase.

**3. Middle: perform**

| repeat 1/1 | 1/2 | 1/4 | 1/8 | 1/16 | half speed | double speed | SAVE to USB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L17** | **L18** | **L19** | **L20** | **STOP ALL** | **LIVE** | **PLAY (clear all)** | **SHIFT** |

**4. Three quarters up: arrange**

| A2 | A4 | A6 | A8 | A10 | DRUM REC | TAP tempo | KO start/stop |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **A1** | **A3** | **A5** | **A7** | **A9** | **SAMPLE REC** | **PLAY (clear all)** | **SHIFT** |

The top row A2 to A10 starts with the factory kits, A10 to A2: EDM, psytrance, lo-fi, boom bap, percussive.

**5. Top: sound**

| play mode | parameters | input 1 | input 2 | shuffle 1 (shows the beat) | shuffle 2 | shuffle 3 | shuffle 4 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **DUB** | **GUITAR** | **LOFI** | **GATE / radio** | **STOP ALL** | **quantise** | **PLAY (clear all)** | **SHIFT** |

## Two hands

| do | get |
| --- | --- |
| **SHIFT + PLAY** | **undo** the last clear or erase |
| STOP ALL | stops every loop and the pattern at once and keeps them |
| hold GATE + a shuffle pad | gate mode 1 to 4 |
| SHIFT + LOFI | the synth on the keys and knobs |
| SHIFT + A button, then the same button again | load that saved performance |
| SHIFT + hold A button 1 s | delete that saved performance (undo brings it back) |
| fader 1 up, then an A button | store the sampler on that button |
| double tap an A button | store which loops play |
| tap an A button, then hold it 1 s | clear it (the tap switches to it first) |
| hold DRUM REC and a drum key; double tap DRUM REC | record a drum; clear all drums |
| play mode | free, then repeat and arp, then sequence |
| parameters; double tap | knobs set the arp or pattern; clears the pattern |
| TAP four times or more | sets the tempo, only while there are no loops: the first loop owns the tempo |
| KO start/stop | the KO stops at once; pressed again, it starts on the next bar |

A pad held while fader 4 moves still releases what it pressed. PLAY and SHIFT are always the last two pads of the bottom row on pages 3 to 5.

## Bluetooth, first time

1. On the keyboard hold BT until its light flashes. If it was paired with a phone or computer, forget it there first.
2. On the grid hold the gate pad (bottom right) for 3 s; it blinks yellow. The portal page has the same button. With the SMK-37 plugged in by USB: fader 4 at the top, pad 4 of the bottom row.
3. Steady green: paired. After that it reconnects by itself.
4. A passkey is only asked for if 123456 is refused. Type it on the APC grid or the portal page ([CONTROLS.md](CONTROLS.md), "Bluetooth keyboards"); the SMK-37's own pads have the digits on two pages and show nothing.
5. If it stops reconnecting, for example after a factory reset, pair it again the same way.

## If a control does something else

Every control can be changed in M-VAVE's MIDI Suite. Factory reset on the keyboard: GLOBE + Right, then knob 8. Or teach the control again on the portal page.
Not used: pad bank 2, knob bank 2, fader bank 2, the `<` and `>` buttons (their factory messages are not documented) and pad aftertouch.

## Sources

- Models, channels, port roles, Bluetooth names: M-VAVE manuals, [PRO](https://manualf.oss-cn-hongkong.aliyuncs.com/manual/MIDI-KEYBOARD/SMK-37PRO.pdf) and [ELITE](https://manualf.oss-cn-hongkong.aliyuncs.com/manual/MIDI-KEYBOARD/SMK-37Elite-manual.pdf); [DAW guide](https://github.com/jonathaslacerda/smk-37-pro-docs/blob/main/manual/smk-37-pro-daw-setup-manual.pdf).
- Pad notes, knob and fader CCs: a user's capture of a PRO on firmware 15, [smk37-ableton-session](https://github.com/shalafidragon/smk37-ableton-session/blob/main/MIDI_MAPPING.md); channels and first CCs agree with [kartun83/M-Vave](https://github.com/kartun83/M-Vave).
- USB id 4353:B64B, read from the firmware: [fm1-to-smk37](https://github.com/genkigenki/fm1-to-smk37/blob/main/docs/01-hardware.md).
- Passkey 123456: [smk37-firmware-custom-mod](https://github.com/amalahama/smk37-firmware-custom-mod).
- Mod wheel as CC 1 is assumed: only M-VAVE's open firmware documents it.

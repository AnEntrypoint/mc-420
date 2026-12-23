# The SMK-37 as the MC-420's panel: the link

Between the MC-420 and [smk37-mc420](https://github.com/AnEntrypoint/smk37-mc420), M-VAVE's open firmware with an MC-420 mode. The same messages run over USB and Bluetooth. Version 1.

The keyboard sends raw controls and shows what it is told. What a control means is decided here, in `src/control/smk37_panel`, so the layout can change without flashing the keyboard.

## Messages

`F0 7D 4D 34 01 <type> <7-bit payload> F7`, at most 128 bytes. The fifth byte is the version; a frame with another version is not ours.

| type | from | payload |
| --- | --- | --- |
| 01 ANNOUNCE | MC-420, each second, on every port with this keyboard | minor, session low, session high, count of state frames, flags (bit 0: sends clock) |
| 02 PADS | MC-420 | first pad, then red, green, blue for each, 0 to 63; bit 6 of red blinks |
| 03 LAMPS | MC-420 | 21 lamps in three bytes, 21 blinking lamps in three bytes |
| 04 SLOT | MC-420 | slot, x/2, y/2, width/2, height/2, paper, ink (RRGGGBB), scale (bit 3: left), text |
| 0F BYE | MC-420 | none |
| 41 HELLO | keyboard, answers ANNOUNCE | model (0 Pro, 1 Elite), session low, session high, mode (0 itself, 1 MC-420) |
| 42 MODE | keyboard | mode, visiting |
| 43 INPUT | keyboard | sequence, kind, id, value (dials: 64 plus steps) |
| 44 RELEASE | keyboard | sequence: everything held is let go |
| 45 REFRESH | keyboard | the state count did not match: send all state again |
| 46 START | keyboard | 1: play from the next bar; 0: do not |

Keyboard frames always have four payload bytes, 11 bytes in all.

## Rules

- **Session.** A random 14-bit number per start of the MC-420. HELLO with that number opens it. Three seconds of silence, BYE or a lost port closes it on either side; the keyboard is then itself again.
- **Nothing hangs.** A gap in the sequence, RELEASE or the end of the session releases everything held.
- **While a session is open** the MC-420 ignores every other message from this keyboard, on USB and Bluetooth: its notes, clock and transport reach neither our loops, nor the tempo, nor the KO.
- **Clock.** F8 goes to the keyboard only while a session is open, and then without a break. Over Bluetooth it leaves 25 ms plus half a connection interval early, because the keyboard holds radio clock for 25 ms to smooth it, and is stamped with the moment it was due.
- **PLAY.** START 1 is answered just before the F8 of the next bar with F2 (the place in the 16-beat phrase, in sixteenths) and FB. When our beat jumps, as the first loop makes it do, the next bar carries F2 alone: it moves a playing sequencer and starts nothing. FB goes out only in answer to START, FA and FC never.
- **Bluetooth.** A message is one packet when it fits. Clock goes between messages, never inside one. State waits while earlier state is still queued.

## Tests both sides share

`test/smk37-link/messages.txt` is a recorded conversation, copied unchanged from `test/mc420/messages.txt` there; so are `src/control/smk37_panel/smk37_panel.c` and `.h` (MIT) from `panel/`. Change them there, then copy. `test/smk37-link/run.sh` replays the keyboard's side and checks every action the MC-420 takes.

## SMK-dee with the MC-420 link

The same frame, other rules. The controls stay ordinary MIDI; only colours and the side are messages. **The keyboard speaks first**, so an original SMK-dee never gets a byte of this.

| type | from | payload |
| --- | --- | --- |
| 41 HELLO | keyboard | model (2 Pro, 3 Elite), session low, session high, state. At once on a new link, then each second on every port; session 0 until ANNOUNCE names one |
| 42 MODE | keyboard | state, 0, 0, 0. At once on a change |
| 45 REFRESH | keyboard | 0, 0, 0, 0. Its count of PADS frames is not the announced one |
| 01 ANNOUNCE | MC-420 | minor 0, session low, session high, PADS frames sent in this session mod 128, flags 0. Answers each HELLO |
| 02 PADS | MC-420 | first pad 0 to 31, then red, green, blue (0 to 63) for up to four pads; bit 6 of red blinks. Pads 0 to 15 are notes 36 to 51, 16 to 31 notes 52 to 67 |
| 0F BYE | MC-420 | none |

- State: 0 the controls are the SMK's, 1 the MC-420's; bit 1: left for the untouched synth mode, which ends the session.
- A HELLO with another session, or REFRESH, starts a new one: the count is 0 and all eight PADS frames follow. Otherwise only changed pads are sent, by radio one frame at a time and only when nothing else waits.
- Pads are channel 10 on both sides. Keys, wheels and pedal are channel 13, knobs CC 20 to 35 and faders CC 70 to 77 channel 1, on the MC-420's side. A held key or a running arpeggio ends where it began, so channel 13 notes and pedal count on both sides.
- Coming back, the first value of a knob or fader is only its place.
- 3 s without the other's message, BYE or a lost link end the session. Without one the MC-420 treats the keyboard as an original SMK-dee.
- Both sides replay `test/smkdee-link/messages.txt`.

### Its screen

HELLO state bit 2 says the keyboard has the screen: 4 on the SMK's side, 5 on the MC-420's. Without it only pads are sent. MODE stays 0, 1, 2. Numbers above 127 are low 7 bits, then high 7 bits. Text is ASCII, at most 10 characters, to the end of the frame. No frame is longer than 28 bytes, and all of them count with PADS.

| type | payload |
| --- | --- |
| 10 TIME | flags (1 tempo valid, 2 beat shared with other devices, 4 a clock receiver such as the KO follows, 8 it runs), bpm × 10 (2), beats in the phrase (0 unknown), position in the phrase in 1/64 beat (2), save (0, 1 saving, 2 failed) |
| 11 LOOP | loop 0 to 19, state (0 empty, 1 records, 2 finishing, 3 plays, 4 muted), volume, length in 1/64 beat (2; 0 while recording), position in 1/64 beat (2; a recording's length so far) |
| 12 NAME | slot, text. 0 to 7 dials, 8 to 10 faders 1 to 3, 16 to 31 the pads of bank B in note order, 32 the dials' page, 33 bank B's page, 34 the synth's sound |
| 13 VALUES | first slot, then a value 0 to 127 for each slot from there |
| 14 HOLD | what (0 nothing, 1 erases a loop, 2 clears all), loop, held so far (2) and needed (2) in 10 ms. Said from 250 ms on, so a tap does not flash |
| 15 UNDO | what SHIFT + CLEAR ALL brings back (0 nothing, 1 a loop, 2 clear all, 3 other), loop |
| 16 METERS | first loop, then two loops a byte, loudness 0 to 7 each, low bits first |

- The keyboard carries beats and positions on with its own clock at the last bpm. A new TIME does not move the loops: they go on from where they were, at the new bpm. A position is said again only when the keyboard would be 1/32 beat off, at most four times a second.
- Order: PADS, HOLD, a loop's new state, TIME, UNDO, VALUES, NAME, volumes and positions, METERS (at most five a second). By radio one frame in every second connection event at most, only when nothing else waits.
- On the SMK's side VALUES, NAME and METERS wait and catch up on the MC-420's.

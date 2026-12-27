# The link between the SMK-37 and the MC-420

For [our firmware on the SMK-37](SMK-37.md), over Bluetooth and USB alike. The controls are ordinary MIDI; states and the screen are these messages. Version 1. `test/keyboard-link/messages.txt` is a recorded conversation that both sides replay.

`F0 7D 4D 34 01 <type> <7-bit payload> F7`. A frame with another fifth byte is not ours. Numbers marked (2) are low 7 bits, then high 7 bits; (3) likewise with three. Text is ASCII, at most 10 characters, to the end of the frame. "-" as a name means nothing is there.

## Keyboard to MC-420

Always 11 bytes. **The keyboard speaks first:** without HELLO the MC-420 never sends it a byte, whatever its name is.

| type | payload |
| --- | --- |
| 41 HELLO | model (2 PRO, 3 ELITE), session (2), state. At once on a new link, then each second on every port; session 0 until ANNOUNCE names one |
| 42 MODE | state, 0, 0, 0. At once when BT changes the side |
| 43 TEMPO | bpm x 10 (2), bit 0: its loops or patterns play, 0. On a change, with the first HELLO, each 10 s |
| 45 REFRESH | 0, 0, 0, 0. The count of frames did not match: tell everything again |
| 46 PLACES | where faders 1 to 4 stand. After HELLO and on each change to the MC-420's side. Moves nothing |

State: 1 = the controls are the MC-420's, 8 = send BEAT. Other bits are ignored.

## Controls

| channel | numbers |
| --- | --- |
| 10 | notes 36 to 51 loops 1 to 16; 52 to 63 drums 1 to 12; 64 to 83 loop 1 to 20 is meant, held: with note 48 of channel 16 down before it, the dials 20 to 27 are its eight volume effects. It presses nothing, and stays meant until its own release |
| 13 | keys, wheels, pedal |
| 15 | CC 0 to 52: turn that number of the synth. CC 112 sound family, 113 sound, 114 kit, each a step. CC 115 sound by its number (25 to 88), 116 kit by its number (7 to 22): a number that is not there yet does nothing. Note 1 next sound, note 2 sound as it came |
| 16, notes | 95 REC, 81 stop or bring back, 94 undo, 91 clear all (held), 88 tap tempo, 93 save, 64 LIVE while down, 65 sample, 66 drum record, 98 resample, 82 to 86 repeats, 70 half, 71 double, 110 FX held, 109 KNOB BANK held, 105 and 106 synth pages held, 111 throw the running take away, held: 40 throw to reverb, 41 throw to delay, 42 freeze, 43 low cut, 44 sweep up, 45 gate in sixteenths, 46 tape stop, 47 cut: only echoes and reverb ring on, 48 AUTOMATION, 49 the whole loop: while it is down a turn sets the loop flat and takes that dial's move away, 113 to 122 load place 1 to 10, 123 every loop from the top on the next beat, 124 AUTOMATION tapped: the live input's volume effects on or off, 125 quantise, 126 and 127 input 1 and 2, 0 1 8 9 16 17 24 25 32 33 A1 to A10 |
| 16, CC | 20 to 27 the fixed dials, 28 to 35 the station's, 36 to 55 level of loop 1 to 20, 56 tempo in 0.1 bpm while there is no loop. 57 low 7 bits, then 89 high 7 bits of the whole tempo in 1/50 bpm, 40 to 240, taken like a tap while there is no loop: the keyboard counts it from the times of the presses and then sends no 88. 102 to 105 low 7 bits of fader 1 to 4, then 70 to 73 the high 7: 70 synth level, 71 all loops, 72 drums, 73 synth length |

A turn is 64 + steps of 1/1024. The pitch wheel counts with 14 bits. Any other number does nothing. A release always counts, whichever side is on. The synth's numbers are in `src/dsp/synth_patch.h`.

## MC-420 to keyboard

| type | payload | when |
| --- | --- | --- |
| 01 ANNOUNCE | minor 0, session (2), frames sent in this session mod 128, 0 | answers each HELLO |
| 0F BYE | none | before it restarts or lets go |
| 1C STATES | 10 bytes, two loops each: low 3 bits the first, next 3 the second. 0 empty, 1 records, 2 finishing, 3 plays, 4 muted | on any change, before everything else |
| 14 HOLD | what (0 nothing, 1 erases a loop, 2 clears all), loop, held so far (2), needed (2) in 10 ms | from 250 ms on, and at the end |
| 10 TIME | flags (1 tempo valid, 2 beat shared, 4 a clock receiver follows, 8 it runs, 16 a KO on USB has our clock: the jack stays silent), bpm x 10 (2), beats in the phrase, place in it in 1/64 beat (2), save (0, 1 saving, 2 failed), when (2) | on a change, or when the keyboard would be 1/32 beat off |
| 11 LOOP | loop, state, volume, length (2) and place (2) in 1/64 beat, when (2) | loops with content only: start, end, new length, volume, or 1/32 beat off |
| 1F PENDING | what (0 nothing, 1 a loop finishes), loop, in 1/64 beat from then (2), when (2) | once; the keyboard counts down |
| 15 UNDO | what (0 nothing, 1 loop erase, 2 clear all, 3 other, 4 take), loop | on a change |
| 18 PLACES IN USE | ten saved performances, one bit each (2) | on a change |
| 21 MODES | AUTOMATION on the live input (0 off, 1 on), switches (1 a loop may be any whole beat, 2 input 1 and 4 input 2 through the effects and into takes) | once, then on a change |
| 23 CHOICE | number of the sound, number of the kit; 127 none of these | on a change, and none is taken for granted in a new session |
| 1B NOT THERE | knobs of KNOB BANK held (2), of FX held (2), then the synth's numbers, 7 a byte | once |
| 22 MOVES | which knobs have a move that repeats, one bit each (2): the knobs as VALUES 0 to 7 shows them; then the synth's numbers, 7 a byte | on a change. None runs in a new session until told, and none after the keyboard has sent REFRESH until told again; a knob that is touched, and muted or stopped loops, end it |
| 13 VALUES | first slot, then values 0 to 127. 0 to 7 the knobs (while note 126 or 127 is down, 0 is that input's level, on either side), 8 slope, 9 all loops, 10 the loop touched last, 11 the drums | when a turn ends, or four times a second while it goes on |
| 19 SYNTH | first number, up to 16 values: 0 to 34, and 45, the length, alone | the same; a new sound comes whole and at once |
| 1A SYNTH TEXT | number, text with unit | ten times a second at most |
| 12 NAME | 32 the dials' page, 34 the sound, 35 its family; text | on a change |
| 1E HOLDS | 10 bytes like STATES: 1 drums, 2 keys, 4 input; 0 not known | when a take ends |
| 1D OUTLINE | loop, which group + 4 x (groups of this loop - 1), 32 parts in 16 bytes, low 3 bits first | when a group has been heard once, and again only if the loop sounds different |
| 16 LIMITING | 1 the output limits, 0 no longer | when it begins, and half a second after it ends. Levels are not told: a loop's is worked out from its outline |
| 17 BEAT | bpm x 1000 (3), beat mod 128 in 1/1024 (3) at the moment of sending | every 503 ms, if asked for |

## A loop's level, without messages

The keyboard works it out. A loop of up to 8 beats has one group of 32 parts, up to 16 beats two, longer ones four, all of equal length, so a part is at most a quarter beat up to 32 beats. The number of groups stays when the loop runs at half or double speed.

- A part is the loudest moment in it **before** the loop's volume, in steps of 5 dB: 7 is 0 dB, 1 is -30 dB, 0 is quieter or silence.
- Level now = 5 x (part - 7) + 20 x log10(volume / 127) dB, for the part at place / length x 32 x groups. Muted and stopped loops have none.
- The place in LOOP is what is heard at that moment and runs on with the tempo of TIME.
- STATES carries a mute at once, LOOP a turned volume ten times a second. Neither sends the outline again.
- A loop that becomes empty loses its outline on the keyboard; if undo brings it back, the outline comes with it at once. A new take gets a new one group by group.

## Rules

- **Session.** HELLO with session 0 or another one starts a session and everything is told afresh. Three seconds without a message, BYE or a lost link end it. Held notes and gestures are then let go as if abandoned: no loop, take, tempo or dial moves.
- **Order** is the table's, and one frame at a time: at most every second Bluetooth connection event, and only when nothing else waits, so no note waits behind the screen.
- **On the SMK's side** values, names and the synth wait and catch up later, unless a hold shows them. The rest comes always.
- **When** is the beat at which the place was true, in BEAT's count: mod 128, in 1/64. A poor radio brings a message up to 150 ms late, so the keyboard adds the beats that have passed since then. It counts them on BEAT's own count, the earliest of the last sixteen, never on the beat it plays to: that one is steered slowly and can be up to 2 beats away after the first loop. A BEAT with another tempo, or further from that count than a late message can be (0.3 s), starts the sixteen anew. If more than 0.3 s have passed, or no BEAT has come yet, it counts from the arrival. An older keyboard skips the two bytes, and without a shared beat they are not sent.
- **BEAT** is late by up to two connection intervals, never early: keep the earliest of the last sixteen and steer slowly to it. A keyboard with this link gets no F8, FA or FC.
- **Tempo.** The MC-420 takes the keyboard's only while that plays, we have no loop, nobody shares the beat and nothing follows our clock, and only when it says a new one: as it starts to play, or a tempo it changes. Our BEAT's tempo said back is not new, and a tempo turned on the MC-420 afterwards stays. Otherwise the keyboard glides to TIME.
- **Nothing here is a reason to store.** No message, side, tempo, session or connection may lead the keyboard to write its flash. Only a new pairing does, once.

## What it costs

Simulated on a 7.5 ms link by `test/keyboard-link`, which fails when a number grows past its limit. "Before" is the form this one replaced. Not yet measured on a radio.

| | before | now |
| --- | --- | --- |
| connecting is complete after | 960 ms | 210 ms |
| connecting | 73 messages, 1284 bytes | 15, 261 |
| a minute of playing | 315, 3885 | 103, 1613 |
| a minute of eight dials and eight synth numbers turning at once | 1601, 30988, the synth not included | 801, 14589 |
| 16 loops change at once | 21, 382 | 20, 380 |
| ten quiet minutes | 0 | 0 |
| a loop's light, while other knobs turn | 7.5 ms | 7.5 ms |
| its place on the screen | 15 ms | 22.5 ms |
| a dial somebody else moved | 7.5 ms | 127.5 ms, because a turn is told when it rests |

The keyboard's F8 clock, about 48 messages a second at 120 bpm, is gone too and in neither column.

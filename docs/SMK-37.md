# SMK-37: one instrument with the MC-420

M-VAVE SMK-37 PRO and ELITE with our own firmware, [smk37-instrument](https://github.com/AnEntrypoint/smk37-instrument). It is an instrument of its own, and linked to an MC-420, by Bluetooth or USB, the same gestures play the MC-420. It is not on a keyboard yet: everything here runs in tests only. Until then use [the firmware that is on it](SMK-37-OTHER-FIRMWARES.md).

- **The pads are the 16 loops, always**, in the looper's colours: the MC-420's as soon as it is linked.
- **BT** switches everything else between the two; it is lit on the MC-420's side. Tap stays, hold visits. Nothing jumps, nothing stops.
- **One press acts.** A held button lends the knobs, faders and lowest keys its own controls; let go and every control is what it was.
- **No pick-up.** Knobs go on from the sound. A fader acts from its first step and reaches both ends.
- **Losing the link stops nothing.** Loops play on, a take records on, and the pad that started it finishes it after the return, or the APC meanwhile. Held notes are let go.
- **Switching either one off and on** gives its base state; it then joins what the other plays.

## On the MC-420's side

| touch | does |
| --- | --- |
| an empty pad | records; if another take runs, that one is finished first |
| the pad of a take, a playing loop, a muted loop | finishes it, mutes it, brings it back |
| a pad held | erases, after the time the screen shows. Knobs keep their job meanwhile |
| REC | records into the next empty loop, or finishes the take |
| PLAY | stops everything; again brings back what played |
| "<" | undo, also of a finished take. Held with a pad: that loop's last erase or take. Held with a control: that control to its base |
| knobs 1 to 8 | REVERB, DELAY, DLY TIME, HIGHPASS, RESONANCE, LOWPASS, PITCH, FORMANT |
| FX held | TAIL, FEEDBACK, MOD RATE, TONE, SWIRL (back phaser, forward flanger), DRIVE, WARBLE; the lowest keys hold throws, repeats, freeze, low cut, sweep, gate and tape stop. Feedback above 95 % falls back when FX and the throw are let go. A tap: effects clean, and tapping again does no harm |
| KNOB BANK held | the big moves of BUILD and CLOUD, and FILTER for the whole mix on knob 4. A tap: all of them clean |
| lowest octave | the 12 drums |
| other keys, wheels, pedal | the MC-420's synth, bend, modulation, sustain |
| PATCH and PARA | the whole synth: next sound, sound as it came, sound family, every value with its name and unit on the screen |
| faders 1 to 4 | the synth's level, all loops together, the drums played live, the synth's length |
| FADER BANK held | touch a loop's pad and a fader sets that loop's level; touching cuts nothing |
| GLOBE held | tempo while there is no loop, half and double speed, clear all, load a saved performance; on the lowest keys cut (only echoes and reverb ring on while it is down), all loops from the top, gate mode, quantise, input 1 and input 2; tapped: tap tempo |
| SEQ | the SMK's own loops; the MC-420 hears nothing of it |

## What the screen and the lights know

Told by the MC-420 and drawn by the keyboard ([the link](SMK37-LINK.md)): each loop's state, place, length, volume, what is in it (drums, keys, input) and its outline, so its level can move without a message; tempo, beat and phrase; whether the output limits; what is about to happen and when; how long to keep holding; what undo brings back; the ten saved performances; the dials and the synth.

A dial turned while loops play repeats with them if the turn lasts a bar or comes back to where it began; what is turned under KNOB BANK never does. "All loops from the top" also starts the bar there, unless a KO runs or another device shares the beat: then only our loops move, to a whole beat. While a KO on USB is our sound card, both inputs always go through the effects.

The MC-420's sound is one channel, so SPREAD does not exist there: it is told as "not there", and the keyboard leaves its place dark.

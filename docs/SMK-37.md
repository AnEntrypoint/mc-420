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
| a pad held | erases, after the time the screen shows; a turned knob meanwhile sets the loop's level instead and erases nothing |
| REC | records into the next empty loop, or finishes the take |
| PLAY | stops everything; again brings back what played |
| "<" | undo, also of a finished take. Held with a pad: that loop's last erase or take. Held with a control: that control to its base |
| knobs 1 to 8 | REVERB, DELAY, DLY TIME, HIGHPASS, RESONANCE, LOWPASS, PITCH, FORMANT |
| FX held | the eight of the effects, DRIVE on knob 6. A tap: effects clean, and tapping again does no harm |
| KNOB BANK held | the big moves of BUILD and CLOUD. A tap: all of them clean |
| lowest octave | the 12 drums |
| other keys, wheels, pedal | the MC-420's synth, bend, modulation, sustain |
| PATCH and PARA | the whole synth: next sound, sound as it came, sound family, every value with its name and unit on the screen |
| fader 1, fader 2, fader 4 | the synth's level, all loops together, the synth's length |

## What the screen and the lights know

Told by the MC-420 and drawn by the keyboard ([the link](SMK37-LINK.md)): each loop's state, place, length, volume, what is in it (drums, keys, input) and its outline, so its level can move without a message; tempo, beat and phrase; the output level and whether it limits; what is about to happen and when; how long to keep holding; what undo brings back; the ten saved performances; the dials and the synth.

The MC-420's effects that this map does not have yet are told as "not there", and the keyboard leaves their place dark.

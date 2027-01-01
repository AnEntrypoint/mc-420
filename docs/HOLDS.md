# Hold and move

Hold what you mean and turn a dial: the dial is that thing's for as long as you hold. A new control is wired in this way first, before a page, a menu or a double tap. The rows are in `src/control/hold_table.h`; the page and the lights read the same table.

## The rules

- **Three kinds of dial.** *Moment*: returns within 0.12 s when the button is let go. *Move*: repeats over the loop's length, flat while SHIFT or QUANT is held. *Hand*: stays where the hand leaves it and never repeats.
- **Looking is safe.** Holding a button without turning changes nothing but the button's own job, and starts no take.
- **A used hold is no tap.** The first turn takes the press back where the press did something else.
- **Nothing jumps.** A dial starts from what is heard, also when a second hold takes a dial over from a first one.
- **A hand that already turns keeps its dial** when a button goes down, until it has rested for 0.4 s.
- **A dial without a job is dark** and does nothing.
- What is held is never saved, recorded or brought back by undo.

## The table

Dials 1 to 8 in the order of the table; on the APC Key 25 the lower row lies as 7, 8, 5, 6.

| hold | kind | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| LIVE (64) | moment | LEVEL of the inputs | FILTER | ECHO | REVERB | PITCH | GATE | | DRIVE |
| DRUM (66) | moment | LEVEL | FILTER | ECHO | REVERB | PITCH | DECAY | | DRIVE |
| HALF (70), DOUBLE (71) | moment | GLIDE | FILTER | ECHO | REVERB | PITCH | GATE | WOW | STOP |
| a repeat (82 to 86) | moment | CLIMB | FILTER | ECHO | REVERB | PITCH | DECAY | CHANCE | GATE |
| a loop's pad | move; DELAY and REVERB hand | LEVEL | FILTER | DELAY | REVERB | PITCH | DECAY | DRIVE | START |
| AUTOMATION (7) with loop pads, an input pad or tapped | move | PUMP | GATE | OFFBEAT | GALLOP | TREMOLO | SHORTEN | SWELL | DROPS |
| the metronome (15), while there is no loop | hand | TEMPO, 60 to 180 | | | | | | | |
| an input's pad (14, 22) | hand | LEVEL, on every dial | | | | | | | |
| DUB, BUILD, CLOUD | hand | their second eight, as before | | | | | | | |

LIVE and DRUM held also turn the pads into sounds and kits, BUILD held makes the right column start a build, and QUANT held gathers loops for the next bar; see `docs/PRESSES.md`.

## What the moment dials do

- **LIVE DRIVE** bends the live sound (inputs, keys and drums) with the curve and the loudness hold of a loop's DRIVE, ahead of the DUB chain, so a take records it.
- **DRUM FILTER** rests in the middle: down closes a low-pass, up opens a high-pass. **DRIVE** bends the drums. **ECHO** and **REVERB** send the drums only; the tail rings on after the dial comes back and is recorded like a throw. **PITCH** moves the drums in semitones and **DECAY** shortens them. Clips and coded kits answer alike.
- **GLIDE** slides the held speed back towards the normal speed: all the way up, HALF and DOUBLE play at the speed of the take. **STOP** slows the loops to a standstill. A take that already holds a speed keeps it under GLIDE. Letting go of HALF or DOUBLE puts the loops back on the grid at once, whatever the dials still hold: no dial ever makes a release, a hit or a note later.

A dial lights up as soon as its parameter is bound. They are bound as held and read with `heardBySlot`.

## Left without a row

- **SAMPLE (65):** its press starts to sample. Everything it could turn belongs to the samples on the keys, and none of that exists on the sound side yet (level, filter, sends, pitch, length, start). With the first of them it gets its row, and its press must then be a take on trial.
- **PLAY, STOP ALL:** they act at once and for good. A dial under them would cost somebody a set.
- **REC:** saves on the press.
- **The ten arrangement buttons:** a hold clears them.
- **An empty loop pad:** the press starts a take, and the dials keep their job so that a take can be played into.

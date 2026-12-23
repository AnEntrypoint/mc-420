# Presses

How many presses each thing takes, before and after 27df9348 and the caught dial moves. A hold counts as one press; two pads held together count as two. A dial or fader is not a press. Counted from the code and the profile tables, not on a player's hands.

**Before** is 7a770d95 and earlier. **Now** is the current code.

## APC Key 25

| to | before | now | how |
| --- | --- | --- | --- |
| record a loop | 1 | 1 | an empty loop pad |
| finish it | 1 | 1 | the same pad |
| overdub | 1 | 1 | the next empty pad: every layer is a loop of its own |
| mute or unmute | 1 | 1 | its pad |
| erase one loop | 1 hold, 1 s | 1 hold, 1 s | its pad |
| clear everything | 1 | 1 | PLAY |
| undo | 2 | 2 | SHIFT + PLAY |
| synth on | 2 | 2 | SHIFT + CLOUD |
| repeat a dial move | 1 to 3, and keys are recorded too | **0** | turn the dial while a loop plays |
| take the dial back | a new move over it, or 2 that empty the whole pattern | **0** | turn it |
| one station clean | up to 8 dials | 1 | a tap on the selected BUILD or CLOUD |
| all effects at base, moves and hanging notes gone | 2 taps and up to 8 dials, one by one | **1 hold, 1 s** | SHIFT + DUB; SHIFT + PLAY takes the dials and moves back |

## SMK-37 with SMK-dee

| to | before | now | how |
| --- | --- | --- | --- |
| record, finish, mute | 1 each | 1 each | the loop's pad in bank A |
| overdub | 1 | 1 | the next empty pad |
| erase one loop | 1 hold, 2 s | 1 hold, 2 s | its pad; 1 s by USB |
| undo | 2, on bank B | **1** | a short tap on CLEAR ALL, on bank B |
| synth on | fader 4, then 2 | **0** | play the keys |
| knobs on the synth | the same way as switching it on | KNOB BANK | knob bank B, until a station is chosen |
| repeat a dial move | fader 4, then 1 to 3 | **0** | turn the dial while a loop plays |
| one dial at base | turn it there by ear | 1 hold | CLEAR ALL held, touch the dial |
| all moves and hanging notes gone | not possible | 2 | CLEAR ALL held + STOP ALL; dials stay |

If the pads show bank A, KNOB BANK + FADER BANK together comes first for everything on bank B.

## SMK-37 with our own firmware

Counted from [its map](SMK-37.md); that firmware is not on a keyboard yet.

| to | now | how |
| --- | --- | --- |
| record, finish, mute | 1 each | the loop's pad, or REC for the next empty loop |
| overdub | 1 | the next empty pad: it also finishes a running take |
| erase one loop | 1 hold | its pad, as long as the screen shows |
| undo | 1 | "<", also of a finished take |
| synth on | **0** | play the keys |
| repeat a dial move | **0** | turn the knob while a loop plays |
| one dial at base | 1 hold | "<" held, touch the knob |
| all moves and hanging notes gone | 2 | "<" held + PLAY; dials stay |
| effects clean, with their moves | 1 | a tap on FX; KNOB BANK for the big moves of BUILD and CLOUD |

Of the synth's values, the sixteen that are also dials on the APC are caught when they are turned on the PATCH and PARA pages. The others only turn.

## SMK-37 with its factory firmware

| to | before | now | how |
| --- | --- | --- | --- |
| record, finish, mute | 1 each | 1 each | the loop's pad, fader 4 a quarter up |
| overdub | 1 | 1 | the next empty pad |
| erase one loop | 1 hold, 2 s | 1 hold, 2 s | its pad; 1 s by USB |
| undo | fader 4, then 2 | fader 4, then 2 | SHIFT + CLEAR ALL |
| synth on | fader 4, then 2 | fader 4, then 2 | SHIFT + CLOUD |
| repeat a dial move | fader 4, then 1 to 3 | **0** | turn the dial while a loop plays |

By USB, SHIFT + DUB held for 1 s brings all effects to their base here too. Over Bluetooth it does not: a lost release would look like a hold.

This firmware is still the longest way to the synth. Keys that play it at once, as on SMK-dee, would be a change to a keyboard that also plays the live pitch and the samples, so it is a decision for the owner.

## Caught dial moves

There is no record mode.

- **Turn a dial while a loop plays and the move is caught.** It ends when the dial has rested for a beat, and then repeats with the loops, on the phrase it was played in.
- **A turn within a bar only sets the dial** and takes its old move off. What repeats lasts a bar or more, or comes back to within a twentieth of where it began. The SMK-37 has the same rule for its own loops.
- **What is turned while KNOB BANK is held never repeats:** a build or a breakdown happens once.
- **Touch the dial again and it is yours.** The old move is gone. Turn on, and the new move takes its place.
- **SHIFT + PLAY** brings the last one back. Dials that one knob moves together come back together.
- **A new synth sound keeps the moves**; the sound as it came lets the synth's moves go. The first undo brings those moves back, the second the sound.
- **CLEAR ALL** takes the moves with the loops, and its undo returns both. Without a playing loop nothing is caught, and a new first loop starts without moves.
- In **green** the dials are recorded into the 16-beat pattern as before, and nothing is caught.
- The dials of the parameters page are not caught.
- Moves are not saved with a performance, and a power-off forgets them.
- A move is up to 128 beats long. Between two steps of the knob the replay glides, so it is finer than the knob.

## Nothing waits to be picked up

A dial goes on from the value the sound has, also on the parameters page, which used to jump to the knob. Faders scale the way that is left. The first movement of a dial after its controller connects only tells us where it stands; the sound goes on from the second one.

## Measured

In `test/caught-moves`, on this code and not on a device: the replay stays within 0.4 % of the dial from the hand's move, and its largest step is 0.24 %, against 0.79 % for one step of a seven-bit knob.

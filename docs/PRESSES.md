# Presses

How many presses each thing takes, before and after 27df9348 and the dial moves. A hold counts as one press; two pads held together count as two. A dial or fader is not a press. Counted from the code and the profile tables, not on a player's hands.

**Before** is 7a770d95 and earlier. **Now** is the current code.

## APC Key 25

| to | before | now | how |
| --- | --- | --- | --- |
| record a loop | 1 | 1 | an empty loop pad |
| finish it | 1 | 1 | the same pad |
| overdub | 1 | 1 | the next empty pad: every layer is a loop of its own |
| mute or unmute | 1 | 1 | its pad |
| erase one loop | 1 hold, 1 s | 1 hold, 2 s | its pad; longer since a held pad takes the dials |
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
| erase one loop | 1 hold, 2 s | 1 hold, 2 s | its pad |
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

Of the synth's values, the sixteen that are also dials on the APC repeat when they are turned on the PATCH and PARA pages. The others only turn.

## SMK-37 with its factory firmware

| to | before | now | how |
| --- | --- | --- | --- |
| record, finish, mute | 1 each | 1 each | the loop's pad, fader 4 a quarter up |
| overdub | 1 | 1 | the next empty pad |
| erase one loop | 1 hold, 2 s | 1 hold, 2 s | its pad |
| undo | fader 4, then 2 | fader 4, then 2 | SHIFT + CLEAR ALL |
| synth on | fader 4, then 2 | fader 4, then 2 | SHIFT + CLOUD |
| repeat a dial move | fader 4, then 1 to 3 | **0** | turn the dial while a loop plays |

By USB, SHIFT + DUB held for 1 s brings all effects to their base here too. Over Bluetooth it does not: a lost release would look like a hold.

This firmware is still the longest way to the synth. Keys that play it at once, as on SMK-dee, would be a change to a keyboard that also plays the live pitch and the samples, so it is a decision for the owner.

## Moves repeat

There is no record mode.

- **What a hand turns on a loop, or on the synth while a loop plays, repeats.** It begins where the hand begins and lasts exactly one length of the loop, however short the turn was. The last value holds until that place comes round.
- **A held loop pad + a dial** is that loop: LEVEL on the first dial; FILTER, DELAY, REVERB, PITCH, DECAY, DRIVE and START light up when the sound side has them. Several pads held move together. The first turn takes the press's mute back. Any dial that moves while the pad is held switches the erase off for that hold.
- **DELAY and REVERB of a loop are sends:** they stay where the hand leaves them and never repeat, like the stations' dials.
- **The synth's dials** follow the newest playing loop.
- **The whole loop flat:** SHIFT for a loop, QUANT held for a loop or the synth (there SHIFT is the second layer). It takes that dial's move away; QUANT itself stays as it was.
- **The stations' dials never repeat.** DUB, BUILD and CLOUD act on everything and follow the hand.
- **A hand that is already turning keeps what it turns**, also when a loop pad is pressed meanwhile, until it has rested for 0.4 s.
- **SHIFT + PLAY** brings the last move back, for all loops it changed.
- **Erasing a loop** takes its moves and those of the synth that followed it; undo returns them. CLEAR ALL takes everything, and its undo returns everything.
- **A saved performance** carries each loop's moves, flat settings and volume effects, and the synth's moves with the sound they were made on. **After a crash** the loops come back with the same.
- In **green** the dials are recorded into the 16-beat pattern as before, and nothing repeats beside it.
- A move is up to 128 beats long, with 48 places a beat and a glide between them.

## A sound or a kit in two presses

- **LIVE held:** the lowest loop row is four shelves, STYLES, CLUB, SLOW and TOOLS; the four pads of the right column are the shelf's families, from the top; the loop pads above are the family's sixteen sounds: a row each of basses, leads, stabs and pads. 256 sounds, none further than three presses. A shelf opens on the family it was left on.
- **The lit pad again:** the same sound in its next shape, PLAIN green, BRIGHT red, SOFT green blinking, WILD red blinking.
- **DRUM held:** the right column is PSY, PSYDUB, ROOTS and DEEP; the family's four kits are the top row.
- **A shelf or family pad only looks.** The sound changes with a loop pad, and the synth switches itself on.
- **What a pad was pressed as, it stays:** let go of LIVE first and the pad still neither mutes nor erases. Nor does the held button then count as a tap.
- **Lights:** green is chosen, yellow is there, dark is not there yet. Without any sound on the shelf the pads keep their usual job.
- **SHIFT + PLAY** brings the sound before back. A stored arrangement still brings its own kit.
- Every sound and kit has a fixed number (sounds 25 to 88, kits 7 to 22), which the SMK-420 sends directly.

## The arrangement in few presses

| to | before | now | how |
| --- | --- | --- | --- |
| build and drop on the bar | both hands on dials for 8 bars, then a tap in time | 2 | BUILD held, one of three pads; it drops by itself |
| start and stop several loops on one beat | one press each, by ear | 1 hold, one tap each | QUANT held, the pads, let go |
| change the arrangement at the drop | 1, in time | 1 hold, 1 tap | the same, while a build runs |
| false drop | not there | 2 | BUILD held, a length again |

## Nothing waits to be picked up

A dial goes on from the value the sound has, also on the parameters page, which used to jump to the knob. Faders scale the way that is left. The first movement of a dial after its controller connects only tells us where it stands; the sound goes on from the second one.

## Measured

In `test/moves-repeat` and `test/automation`, through the real grid and not on a device: two passes of the same move stay within one step of the hand of each other, also after a stop, from the top and at half speed.

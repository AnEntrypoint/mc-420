# SMK-37: player's card

M-VAVE SMK-37 PRO and ELITE, by USB or Bluetooth. The MC-420 recognises which firmware is on it by its name:

- **SMK-dee**: the next section.
- **SMKSYNTH**, another free synth firmware: [after it](#smksynth).
- **SMK37 OPEN**, M-VAVE's open firmware: [after that](#smk37-open).
- **Factory firmware**, on its factory preset: [further down](#factory-firmware).

None is fully checked on a real keyboard yet: the numbers come from the sources at the end.

# SMK-dee

Two modes, and one gesture between them: **hold PATCH + PARA together for a moment.**

- **SMK-DEE MODE**: its own synth and sequencer. Nothing you do there reaches the MC-420.
- **MIDI CTRL MODE**: keys, wheels, pads, knobs and faders play the MC-420. Its own sounds are silent.

## Pair, first time

1. Stop its sequencer, let every note end, and stop anything that plays through it by USB: Bluetooth only starts in silence.
2. **Hold PATCH** alone for a second: the settings open. Turn **K2** to BLUETOOTH, press **OCTAVE +**.
3. Turn **K2** to Mode, **K1** right: **VISIBLE**. Turn **K2** back to Radio, **K1** right: **ON**.
4. **OCTAVE −** twice closes the settings and keeps them.
5. On the MC-420 hold the gate pad (bottom right of the grid) for 3 s; it blinks yellow. The portal page has the same button. Switch Bluetooth off on phones or computers that know the keyboard.
6. Steady green: paired, no passkey. Now **hold PATCH + PARA** until the screen says MIDI CTRL MODE.

VISIBLE and Radio ON stay after power-off. Next time: switch it on, wait a few seconds, hold PATCH + PARA. It always starts in SMK-DEE MODE. If the radio is off, tap **BT**; holding BT switches it off.

If you were already in MIDI CTRL MODE when it connected, turn any knob a little: that tells the MC-420, and everything opens.

## Pads

**KNOB BANK and FADER BANK pressed together** change the pads between bank A and bank B.

**Bank A: the loops**

| L9 | L10 | L11 | L12 | L13 | L14 | L15 | L16 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L1** | **L2** | **L3** | **L4** | **L5** | **L6** | **L7** | **L8** |

Press: record. Press: finish and play. Press: mute or unmute. Hold a loop's pad about 2 s: erase (by USB 1 s).
**Hold a loop's pad and turn any knob: that loop's level.** Then it neither mutes nor erases.

**Bank B: the rest. Fader 4 picks which**, and stays where you leave it. After connecting, move it once. **A short tap on SHIFT alone** also goes to the next one.

**Fader 4 down: perform**

| repeat 1/1 | 1/2 | 1/4 | 1/8 | 1/16 | half speed | double speed | SAVE to USB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L17** | **L18** | **L19** | **L20** | **STOP ALL** | **LIVE** | **CLEAR ALL** | **SHIFT** |

**Fader 4 in the middle: arrange**

| A2 | A4 | A6 | A8 | A10 | DRUM REC | TAP tempo | KO start/stop |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **A1** | **A3** | **A5** | **A7** | **A9** | **SAMPLE REC** | **CLEAR ALL** | **SHIFT** |

**Fader 4 up: sound**

| play mode | parameters | input 1 | input 2 | shuffle 1 (shows the beat) | shuffle 2 | shuffle 3 | shuffle 4 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **DUB** | **BUILD** | **CLOUD** | **GATE / radio** | **its pattern** (see below) | **quantise** | **CLEAR ALL** | **SHIFT** |

CLEAR ALL and SHIFT are the last two pads of the bottom row on all three. **CLEAR ALL clears when held about 2 s. A short tap on it is UNDO**: the last erase, clear or back to base. SHIFT + CLEAR ALL undoes too.

**Back to base: hold CLEAR ALL and touch what went wrong.** It clears nothing then, and a tap on CLEAR ALL takes it back.

| hold CLEAR ALL + | gets |
| --- | --- |
| turn a knob | that dial at its base |
| DUB, BUILD or CLOUD | all dials of that station at their base |
| STOP ALL | hanging notes end; loops play on |
| TAP | 120 bpm, only without loops |

## If the connection drops

It comes back by itself. **If it has not after a minute, hold BT twice** on the original SMK-dee: once is off, once more is on. It can believe that it is still connected and then does not look for us.

A loop that records goes on recording, and all loops play on: radio off, out of range or switched off makes no difference. A pad you held at that moment does nothing more. Finish the loop with **the same pad** after it reconnects, or meanwhile with that loop's pad on the APC or the portal page. If the keyboard was switched off, go to MIDI CTRL MODE first (hold PATCH + PARA). After more than ten seconds away the other pads wait until you turn a knob; the pad of the recording loop does not.

## Everything else

| control | does |
| --- | --- |
| **knobs 1 to 8** (knob bank A) | **always** the MC-420's own DUB dials, place for place: REVERB, DELAY, DLY TIME, **HIGHPASS, RESONANCE, LOWPASS**, PITCH, FORMANT |
| knob bank B | the station: the synth's eight dials, or BUILD, CLOUD or the play parameters once you chose them |
| fader 1 | low-pass slope: how steep LOWPASS cuts |
| **fader 2** | **volume of all loops together**, in their balance: play over them, fade them out and back in |
| **fader 3** | **volume of one loop**: the one whose pad you pressed last |
| fader 4 | what pad bank B does |
| **keys**, pitch wheel, mod wheel | **the synth, at once.** A key that has a sample plays it; while LIVE is on they bend the live input |
| OCTAVE, SCALE, ARP, NOTE REPEAT, CHORD | the keyboard's own: they shape the notes it sends |

- FADER BANK alone does not matter: both banks do the same here.
- Nothing has to be picked up: a knob goes on from the value the sound has. A fader moves it from the first step on and meets it on the way; its ends are always silence and full.
- Let go of the keys before you press NOTE REPEAT: the keyboard forgets to release keys held at that moment. If a note hangs, **play the same key once more**; its STOP ends all of them.
- The very first step of a fader after connecting only tells where it stands. A new take starts at full volume; made while the other loops are faded far down, it stays there until fader 2 has passed a quarter.
- This firmware does not send the sustain pedal.
- SCALE and ARP open a page where K1 to K4 set it; until you close it only K5 to K8 play the MC-420 (all eight in knob bank B).
- Its lights and screen cannot be reached from outside: the loops show on the APC or the portal page.

## With the MC-420 version of SMK-dee

This needs our changed SMK-dee on the keyboard. The pads and their banks stay as above, and more:

- **The pads always play the loops, whichever side the rest is on, and show them.** Blinking red: records. Blinking green: about to finish. Green: plays. Blinking amber: muted. Dim: empty. The same as on the APC.
- **Tap BT** to change sides, **hold BT** to visit. On the MC-420's side keys, wheels, pedal, knobs and faders are as above. On the SMK's side they are its own synth.
- Nothing jumps when you come back: knobs and faders go on from where the sound is.
- **Tap SHIFT alone** to turn bank B: SHIFT is blue on perform, green-blue on arrange, violet on sound. This works on both sides; fader 4 only on the MC-420's.
- **Its screen shows the MC-420** once the keyboard's version has it: the loops with their place and loudness, the length of a recording, tempo and beat, names and values of dials and faders, what bank B's pads do, how long to keep holding for an erase, and what undo brings back.

- **Its buttons do what they say, on the MC-420's side** (once the keyboard's version has them):

| button | does |
| --- | --- |
| SEQ REC | records into the first empty loop; pressed again finishes it |
| SEQ PLAY | stops everything; pressed again brings back what was playing |
| "<" | tap: undo. Hold and touch: back to base, like CLEAR ALL |
| ">" | LIVE: the keys bend the live input |
| GLOBE | tap tempo |
| FX | tap: next station. Hold: the knobs are that station's second page |
| PATCH | hold: the knobs are the synth |

- Let go of a held button and every knob is what it was before.
- **Switching one of the two on, off or losing the radio stops nothing.** If its patterns play and the MC-420 has no loop, the MC-420 takes its tempo and the first loop fits it. In every other case the MC-420's tempo stays and the keyboard glides to it.

## Its sequencer beside the loops

Its patterns run on in MIDI CTRL MODE, silent, and still send their notes, on the same channel as the keys. So the MC-420 keeps them out:

- **While its sequencer stands still, the keys just play.**
- **While it runs, the keys are silent here** until you move them: in MIDI CTRL MODE hold **GLOBE** and press the **second C from the left**. The screen says MIDI CH 13, and from then on the keys always play. Once after each switch-on.
- **Any other channel from 2 to 12** works too while its sequencer stands still, but **move the pitch wheel once** after changing it, before you play: that tells the MC-420 where the keys are. If you played first, move it and pause for 4 seconds. Without the wheel they stay silent until its sequencer was started or stopped, or four bars have passed without a note. Channel 13 needs nothing.
- Leave its **ROUT** at CH1-4, as it comes, and its extra MIDI tracks off channels 10 and 13 to 16. SEL sends its drums on channel 10, where the pads are: they could press loops.
- **Its STOP lets go of every key and pad you hold**, here too.
- Its clock, start and stop never reach our tempo, a loop or the KO.

**Playing in time together** is off by default, because **it can change your saved work on the keyboard: while it follows, the keyboard writes our tempo into its project, and its AUTOSAVE may store that.** Switch AUTOSAVE off in its settings first if you mind. To switch it on:

1. On the portal page: Setup, Bluetooth, **Keyboard plays in our tempo**. (Or in `/etc/aloop.conf` under `[bluetooth]`: `keyboard_follows_our_clock = on`, then restart it.)
2. On the keyboard, in SMK-DEE MODE: tap **GLOBE** until the screen says GLOBAL, turn **K3** (CLK) to **BLE**, or to **USB** when it is plugged in. It remembers this. INT is its own tempo again.
3. Move the keys with GLOBE + second C after each switch-on. In this setting they are silent until you do.

Then the pad **its pattern** (bank B, fader 4 up) starts its patterns on our next bar and stops them. Its own SEQ PLAY also runs at our tempo, but starts at once instead of on the bar.

**By USB** the same, without pairing; after plugging in, turn a knob once if nothing plays. Use one of the two: with both, only USB counts.

The MC-420 sends the original SMK-dee nothing but that clock, and only when switched on: other messages could change its saved sounds.

# SMKSYNTH

In **SYNTH** it is its own instrument. In **MIDI MODE** it is silent and every knob, fader, pad, key and most buttons play the MC-420. All four MAPs work as they come: **nothing to edit.** Bluetooth only runs in MIDI MODE.

## Switch it on and pair

1. **GLOBE, 8 times**, short taps, until the screen says MODE.
2. Turn **K1** right: MIDI. Press **PLAY**.
3. **PATCH**, then **<** (left arrow). The screen says BLUETOOTH, READY TO PAIR.
4. **First time only:** on the MC-420 hold the gate pad (bottom right of the grid) for 3 s; it blinks yellow. The portal page has the same button. Switch Bluetooth off on phones or computers that know the keyboard.
5. The screen says MIDI CONNECTED and the pad is steady green. No passkey. **PATCH twice** goes back to the overview.

After switching the keyboard off and on, do 1 to 3 again: it starts in SYNTH with Bluetooth off. The MC-420 then connects by itself, usually within a few seconds, at most about 10.

## Switching

| to | press |
| --- | --- |
| **the keyboard's synth** | **GLOBE**, **K1** left, **PLAY** |
| **the MC-420** | **K1** right, **PLAY** (the MODE page is still open; from another page GLOBE until MODE) |

Held notes end on both sides. **Its own sequence stops** when you go to the MC-420, and does not play on there. Bluetooth goes off in SYNTH and returns with MIDI MODE; the loops of the MC-420 keep playing.

## Pads

| L9 | L10 | L11 | L12 | L13 | L14 | L15 | L16 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L1** | **L2** | **L3** | **L4** | **L5** | **L6** | **L7** | **L8** |

Press: record. Press: finish and play. Press: mute or unmute. Hold a loop's pad about 2 s: erase (by USB 1 s). The top row is pads 1 to 8 on the keyboard's screen.

Hold a button and the pads change, only while you hold it. **Button first, then the pad; let the pad go first.** On these pages **PLAY only clears all when held about 2 s**; a tap does nothing, so a slip costs no loops. CHORD + PLAY undoes at once.

**REPEAT held: perform**

| repeat 1/1 | 1/2 | 1/4 | 1/8 | 1/16 | half speed | double speed | SAVE to USB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L17** | **L18** | **L19** | **L20** | **STOP ALL** | **LIVE** | **PLAY (clear all)** | **SHIFT** |

**SEQ held: arrange**

| A2 | A4 | A6 | A8 | A10 | DRUM REC | TAP tempo | KO start/stop |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **A1** | **A3** | **A5** | **A7** | **A9** | **SAMPLE REC** | **PLAY (clear all)** | **SHIFT** |

**FX held: sound**

| play mode | parameters | input 1 | input 2 | shuffle 1 (shows the beat) | shuffle 2 | shuffle 3 | shuffle 4 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **DUB** | **BUILD** | **CLOUD** | **GATE / radio** | **STOP ALL** | **quantise** | **PLAY (clear all)** | **SHIFT** |

## Everything else

| control | does |
| --- | --- |
| **CHORD** | the MC-420's **SHIFT**, while held. CHORD + a page button + pad PLAY: **undo** the last clear or erase |
| **PLAY** | STOP ALL |
| **REC** | SAMPLE REC, while held |
| **SCALE** | DRUM REC: hold it and a key |
| **ARP** | LIVE on or off |
| **<** and **>** | TAP tempo, and KO start/stop |
| knobs 1 to 8 | the eight dials of the chosen effect bank, or the play parameters. They turn on from where the sound is |
| fader 1, fader 2 | low-pass slope, synth modulation |
| **fader 3** | **volume of one loop**: the one whose pad you pressed last, on any controller |
| **fader 4** | **volume of all loops together**, in their balance: play over them, fade them out and back in |

Faders 3 and 4 never jump. The first touch after connecting only tells where the fader stands; then it moves the volume from where that is, and reaches silence at the bottom and full at the top. A new take starts at full volume.

| more controls | do |
| --- | --- |
| keys, OCT -/+ | the synth, the keys sample, or the live pitch; at octave 0 the lowest 25 keys are the drums |
| pitch wheel, mod wheel, pedal | bend, synth modulation, sustain |

**Leave as they are:** KNOB BANK and FADER BANK on A, and in GLOBE's setup CHANNEL 1 and ABS. Bank B sends nothing the MC-420 uses. KNOB BANK + FADER BANK together opens CHANNELS: a pad there moves the keys to another channel, and they go quiet or play loop pads here. If that happened: open it, tap **pad 1**, press both again, and see that both banks are back on A.

**Something stuck** (after a bad radio moment): press and release that button or pad, or GLOBE + PLAY, which lets everything go.

**Stays on the APC or the portal page:** all lights. The keyboard throws away what it receives over Bluetooth, so its pads cannot show the loops and it cannot follow our tempo. It sends no clock, start or stop either.

**By USB** the same, without pairing. But over USB its synth sends its notes too, and part A would play the MC-420: once, in SYNTH, press GLOBE (GLOBAL) and turn K3 to channel 5.

# SMK37 OPEN

**There is a build with an MC-420 mode:** one button turns the whole keyboard, with its lights and screen, into the MC-420's panel and back. It has never run on a real keyboard, and flashing it is your choice: [smk37-mc420, MC-420.md](https://github.com/AnEntrypoint/smk37-mc420/blob/main/MC-420.md). With it, nothing below is needed. What follows is for M-VAVE's own build.

The keyboard stays its own eight-track instrument. **Tracks 1 to 4 are the keyboard. Tracks 5 to 8 are the MC-420.** What you play goes to the track it is on, so moving to a track is the switch.

## Bluetooth, first time

1. Switch the keyboard on. Press **BT**. The page should say BLUETOOTH ON, BLE ROLE DEVICE and WAITING FOR DEVICE; those are its defaults. K1 and K3 change them. Turn K2 to switch **BT AUDIO OFF**: it shares the radio.
2. If it was paired with a phone or computer, switch Bluetooth off there: the keyboard takes one connection.
3. Press **HOME** to leave the page. While it is open the pads are menu keys.
4. On the MC-420 hold the gate pad (bottom right of the grid) for 3 s; it blinks yellow. The portal page has the same button.
5. Steady green: paired. No passkey is expected. The BT page now says MIDI READY. After that it reconnects by itself.

Red: press BT, turn PRESET to FORGET MIDI PAIRS, press SAVE twice, press HOME, then hold the gate pad again. By USB there is nothing to pair: plug it in.

ELITE: SHIFT is KNOB BANK, HOME is the left arrow, SAVE the right arrow, MIX is GLOBE.

## Once

Do this in one go, for each project you use with the MC-420. Start on the home screen (HOME).

1. **Sounds.** A new keyboard starts with 808 on track 8 and Sampler on track 5. Their pads send other notes and would press the wrong things here. For tracks 8, 7, 6 and last 5: **SHIFT + the pad of that track**, **SHIFT + PATCH** (the screen says SOUND SOURCE), **pad 4** (PSG), **SAVE**. SHIFT + the *left arrow* is something else: a pad then loads a factory project over yours.
2. **Mute tracks 5 to 8.** Hold SHIFT and look at pads 13 to 16: greenish is open, reddish is muted. **Press only the greenish ones**, because each press switches over. Muted tracks keep the keyboard from sounding along and keep its patterns and arpeggios away from your loops. What you play yourself is still sent.
3. **Keep it.** **SAVE**, choose a slot with SELECT, **SAVE**. Without this, sounds and mutes are gone at the next power-on.
4. **Its patterns stay inside.** **SHIFT + SEQ**, turn PAGE to 7/7 MIDI OUTPUT, turn K1 **left** until **SEQ OUT is OFF** (right goes on to CLOCK). Leave KEY OUT ON. Press **HOME** to leave: on this page the pads are menu keys. The keyboard remembers this for all projects. With SEQ OUT ON, the keys on track 5 and SHIFT + PLAY (undo) do nothing while its sequencer runs.

Instead of step 1 you can start from a factory project: on the home screen press PATCH, then a pad. If it only shows the name, you have unsaved changes: PLAY loads it anyway, drops them and starts playing; PLAY again stops. Steps 2 and 3 still apply. Number 14, SUNRISE POP, has a pattern of its own on track 5.

- Leave **ARP** off on tracks 5 to 8. It ignores SEQ OUT.
- Use USB or Bluetooth, not both. With both, only USB counts.

## Switching

| do | get |
| --- | --- |
| **SHIFT + pad 5** | the keys, wheels and pedal play the **MC-420** |
| **SHIFT + pad 1** (or 2, 3, 4) | they play the **keyboard** |
| **FADER BANK** | the faders are the keyboard's volumes 1 to 4, or the MC-420's dials 1 to 4 |

A good place to start is the keys on track 1 (keyboard) and the pads on track 8 (MC-420 loopers), so both are under your hands at once. The keyboard comes back as you left it, octaves too; the bottom line of its home screen shows where you are: `KEY T5 CH05  PAD T8 CH10`. A key held while you switch ends where it began.

SHIFT + pad moves the keys, unless you pressed **PAD / STEP**: then it moves the pads, until you press PAD / STEP again.

Keys on tracks 6 to 8 do nothing on the MC-420, also while you hold a pad. SHIFT + pad 5 brings them back.

## Pads

A pad counts once the keyboard also reports its pressure, which is how the MC-420 tells a pad from a key or a pattern. **Press, do not brush:** a very light or short tap may do nothing. **One pad at a time:** two struck together are both ignored, and so is a second one while the first is held. While you hold the MC-420's SHIFT only PLAY (undo) and LOFI (synth) work with it. A recording still starts at the moment you struck.

Keep the pads at **octave 0**. One octave up or down shifts them to other buttons of the same page and the next.

Press PAD / STEP once, then:

**SHIFT + pad 8: loopers**

| L9 | L10 | L11 | L12 | L13 | L14 | L15 | L16 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L1** | **L2** | **L3** | **L4** | **L5** | **L6** | **L7** | **L8** |

**SHIFT + pad 7: perform**

| repeat 1/1 | 1/2 | 1/4 | 1/8 | 1/16 | half speed | double speed | SAVE to USB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **L17** | **L18** | **L19** | **L20** | **STOP ALL** | **LIVE** | **PLAY (clear all)** | **SHIFT** |

**SHIFT + pad 6: arrange**

| A2 | A4 | A6 | A8 | A10 | DRUM REC | TAP tempo | KO start/stop |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **A1** | **A3** | **A5** | **A7** | **A9** | **SAMPLE REC** | **PLAY (clear all)** | **SHIFT** |

**OCT + twice, on any of the three: sound.** OCT - twice goes back. Always two presses: one press is between the pages.

| play mode | parameters | input 1 | input 2 | shuffle 1 (shows the beat) | shuffle 2 | shuffle 3 | shuffle 4 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **DUB** | **BUILD** | **CLOUD** | **GATE / radio** | **STOP ALL** | **quantise** | **PLAY (clear all)** | **SHIFT** |

The SHIFT in these tables is the MC-420's, held with a pad; the keyboard's own SHIFT button is another thing. [Two hands](#two-hands) below works here too, except what needs two pads at once: GATE + a shuffle pad, and SHIFT + an A button (load or delete a saved performance). Use the APC or the page for those. Where it says fader 1, hold the pedal down, with the keys on track 5.

SHIFT + pad 1 to 4 gives the pads to the keyboard's own tracks.

## Everything else

| control | does |
| --- | --- |
| keys on track 5 | the synth, the keys sample, or the live pitch; at octave 0 the lowest 25 keys are the drums |
| pitch wheel, mod wheel, pedal | bend, synth modulation, sustain, with the keys on track 5. The mod wheel sends only once it is calibrated: SHIFT + MIX on the home screen |
| faders, FADER BANK on 5-8 | dials 1 to 4. A fader takes hold after it passes the level on the keyboard's screen |

**Stays on the APC or the portal page:** dials 5 to 8, the low-pass slope and all lights. The open firmware sends nothing from its eight knobs and its buttons, and has no message for its pad lights. No setting changes that.

**Tempo.** The MC-420 ignores the keyboard's clock, start and stop: they cannot move the tempo or start the KO. The MC-420 sends this build no clock, so the two tempos are separate.

# Factory firmware

On the keyboard's **factory preset**. No APC needed.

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

Press: record. Press: finish and play. Press: mute or unmute. Hold 1 s on a loop: erase (over Bluetooth about 2 s).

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
| **DUB** | **BUILD** | **CLOUD** | **GATE / radio** | **STOP ALL** | **quantise** | **PLAY (clear all)** | **SHIFT** |

## Two hands

| do | get |
| --- | --- |
| **SHIFT + PLAY** | **undo** the last clear or erase |
| STOP ALL | stops every loop and the pattern at once and keeps them |
| hold GATE + a shuffle pad | gate mode 1 to 4 |
| SHIFT + CLOUD | the synth on the keys and knobs |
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

## Factory Bluetooth, first time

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
- SMK-dee: its source, [djStrombo/SMK-dee](https://github.com/djStrombo/SMK-dee) 1.6.1.
- SMK37 OPEN: its source and guide, [m-vave/smk37_open](https://github.com/m-vave/smk37_open) V01. USB id, names and "no passkey" are read from its prebuilt library, not from a keyboard.

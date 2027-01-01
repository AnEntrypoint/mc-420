# Controls — the real, current control surface

The control surface is implemented in `src/control/apc_grid.cpp` and driven by
an APC Key25-class MIDI grid controller. Every binding still goes through the
same name-keyed `ParamStore`/Faust-zone mechanism the project started with —
re-mapping a CC or note is a config change, not a recompile — but the gestures
each pad/knob drives have grown well past plain rec/play/vol. This document is
the user-facing summary; `AGENTS.md`'s "Control Surface" section has the
byte-level detail and the bug history behind each rule below.

## Looper pads: a real press cycle, not a toggle

Each looper pad drives one of 20 independent loopers through a state cycle,
not a simple record/play flag:

```
empty → ARM (rec=1, held) → FINISH (rec=0, play=1) → pause (play=0) → resume (play=1) → ...
```

- **ARM and FINISH fire on press**, not release — both are instants that must
  land precisely.
- **A press on a loop with content mutes or unmutes it on the press.**
- **Long-hold erases** a looper's content after 2 s (the pad blinks for the second one), only while no dial moves, and only when the press
  was a plain mute press: never after an ARM or FINISH press. Any other
  control press (grid pads, arrangement buttons, SHIFT, 65, 66, the FX banks,
  REC, PLAY), letting go of the pad, or the controller going away cancels it;
  keybed keys do not, so a loop can be erased while playing. If it was the last
  looper still holding content, the erase resets the shared master phrase
  length so the next recording re-establishes it from scratch (ADR-133).
- **CLEAR_ALL** (PLAY) acts on the press and zeroes every looper's `play` and
  `rec` in one gesture. Every loop fades out over 240 samples (5 ms) before its
  content is freed, as a stop or a long-hold erase does (ADR-088). Its release
  does nothing; SHIFT+PLAY is undo (below).
- Every take action (ARM, FINISH with its length, erase, CLEAR_ALL) is one
  command on a queue the audio thread reads at the top of its next block, so
  an audio stall delays it but never loses or merges it (ADR-114). A take that
  never reaches its length is given up 5 s after it is due, and the pad
  answers again.
- A controller that re-sends note-on for a held pad (real APC Key25 hardware
  does) has the repeat dropped before the grid sees it, so it cannot restart a
  hold or re-trigger ARM/FINISH. When a controller is unplugged or a network
  client drops, every key it held is let go and any hold or double tap it
  started is abandoned: nothing is erased or cleared by a lost cable (ADR-112).
- **Lights:** a loop with content is steady green while it plays and blinks
  yellow while paused; a recording blinks red and a take running on to its
  length shows red and green in turn on the beat. A pad held to
  erase turns steady red for the last half second. While a take runs, the
  three pads above the metronome show in red what a press now would give: none
  up to 1 bar, one for 2 bars, two for 4, three for 8, three blinking for 16.
  The level colours show only while SHIFT is held, so
  playing loops send no light traffic (ADR-136).
- **Every loop lands on a power-of-two length.** When a recording stops, its
  length goes to the nearest value in 0.25, 0.5, 1, 2, 4, 8, 16, 32 and 64
  beats (a 16th up to 16 bars) of the first loop's tempo, measured from live
  `writeIdx` telemetry, never wall-clock time. A take nearer a longer value
  keeps recording to it; nearer a shorter value it is cut back; an exact tie
  takes the shorter value. Playback carries on without any shift. The first
  loop is never cut: it sets the tempo, and its beat count is the power of two
  (1 to 64 beats) that puts the tempo nearest 120 BPM.

## Undo: SHIFT+PLAY

SHIFT+PLAY throws a running take away. Otherwise it undoes the newest step,
one step per kind (ADR-134). If that step is a finished take, the take is taken
off, and while SHIFT is held its pad blinks green: a press there brings it back.
A running take that was thrown away comes back the same way: hold SHIFT and press its green blinking pad. It is as long as a press at that moment would have made it, until its pad is armed again or the memory is needed.

| undone | it brings back | until |
| --- | --- | --- |
| a finished take | the loops as they were before it; its own pad, with SHIFT held, brings the take back | that looper is armed again, CLEAR_ALL or a load |
| CLEAR_ALL | every loop in phase, their mutes, sidechains, the master length and tempo, the arrangements, the shuffle mode, every loop's and the live input's volume effects with their moves, AUTOMATION, and a running pattern | the next ARM, CLEAR_ALL or performance load |
| a long-hold loop erase | the loop in phase, with its mute, sidechain, arrangement bits, volume effects and their moves | that looper is armed again (any looper, if the erase left no loop), CLEAR_ALL or a load |
| a pattern clear (SHIFT + pad 38) | the pattern | the next pattern clear or a load |
| a drum clear (66 double tap) | all 25 drums | 65, a drum recorded with 66, a switch to another state, the next drum clear, or a load |
| an arrangement overwrite, or a hold-clear of an arrangement button | what the button held: its arrangement, drum, state and state pattern | the next change to any arrangement button, the button being filled again, or a load |
| a performance delete | the performance on its button | the next save |
| a move of the synth, or taking one back | the dial and its move as they were | the next such move, or a load |
| a move or setting of a loop (level and the rest under its held pad) | the value and move of every loop that turn reached | the next such turn, CLEAR_ALL or a load |
| a volume effect turned on loops or the live input | the values and moves of every loop and input that turn reached | the next such turn, CLEAR_ALL or a load |
| back to base (SHIFT + DUB held for 1 s) | every effect dial, every move of the synth, the volume effects and AUTOMATION, the keys' chord and scale, and the level of both inputs | the next back to base |

Restored loops share the recorded audio they had, so nothing is copied, and
they land on the beat they would have been on had they never stopped. Loops
kept for undo give their memory back if fewer than an eighth of the loop
memory stays free. The drum undo keeps the drums in a free hidden state slot of
the left column; with all five of those holding states, a drum clear has no
undo. While SHIFT is held the PLAY light is green when there is something to
undo, and dark otherwise.

## Arrangement bank (the ten buttons left of the loopers)

Each button can hold a pause arrangement (which loops play), a stored drum, or a sampler state (ADR-103).

| gesture | what it does |
| --- | --- |
| **sustain** held, press | stores the sampler as it is now: the keys sample, all 25 drums, the envelopes and how the keys play grains |
| press on a stored sampler state | switches to it on the press; sounding voices fade over 10 ms and held keys carry on in the new sound |
| press on a pause arrangement | applies it on the press |
| double tap | exactly two taps within 0.4 s and no third: 0.4 s after the second tap it stores the loops that were playing before the first tap, and puts that mix back |
| double tap with a loaded drum key held at the second tap | stores that drum; a later tap plays it on the press |
| hold for 1 s | clears everything on the button, but only when the press changed nothing (no switch to another state, no change to the playing loops); any other press cancels it. A drum button is the exception: its press plays the drum, and its hold still clears |

| light | what the button holds |
| --- | --- |
| dark | nothing |
| yellow | tapped once, nothing stored |
| red | a pause arrangement or a drum |
| green | a sampler state |
| blinking green | a sampler state and a pause arrangement: the press switches the sampler and applies the arrangement |

Storing a state on a button with a drum replaces the drum. A drum is never stored over a state. Storing with sustain while the sampler is empty and the granulator is off does nothing. A drum button never takes the double-tap store: to put an arrangement there, hold it to clear it first. To clear a button whose state or arrangement is not the one playing, tap it once (it applies), then hold it. Three or more taps at musical rates store nothing (ADR-135).

### Factory kits

The five factory drum kits (EDM, psytrance, lo-fi, boom bap, percussive) are sounds only: the image reads them, and at power-on no arrangement button is filled and none is loaded into the keys. The ten arrangement buttons stay dark until the player stores something or calls up a saved performance that uses a kit. Sources and licences: `assets/factory-kits/CREDITS.md`.

Clearing loops keeps every sampler state and stored drum. A cleared loop leaves every pause arrangement, and an arrangement with no loop left goes dark; clear all removes every arrangement.

## REC: save the whole performance to USB

A press of REC with a USB drive fitted saves everything that can be played: the loops, the current sampler, and every sampler state, drum and pause arrangement on the arrangement buttons (ADR-104). Playing goes on as before. A paused loop is saved too. A loop still running on to its length after its stop press is waited for; a loop still being recorded is left out.

| REC light | meaning |
| --- | --- |
| blinking red, once a second | saving: the longer it stays lit in each second, the further the save is, in seven steps |
| steady red for 3 s, and the whole grid green for 1.2 s | saved |
| fast red blinking for 3 s, and the whole grid red for 1.2 s | failed: no drive, a drive more than half full, nothing to save, or a write error |

A second press during a save does nothing. Each save gets its own folder on the drive:

```
aloop-performances/20261222-153000-0007/
  performance.json        tempo, loop positions, buttons
  loops/                  looperNN.wav (32-bit float, one full cycle at full level), aloop-clips.als, aloop-clips.flp
  sampler/current/        kit.json, keys.wav, drum-00.wav to drum-24.wav (16-bit)
  sampler/slot-00/ ...    the same for each arrangement button with a sampler state, or drum.wav for a stored drum
```

A loop played at another speed than it was recorded at also gets `looperNN-take.wav`, the take as recorded. The date comes from the device clock, which is not set without a network; the four digits at the end count the saves, so they always sort in order. The folder is written under a hidden name and renamed when it is complete, so pulling the drive or the power halfway leaves every earlier save intact.

## SHIFT and the arrangement buttons: load or delete a saved performance

While SHIFT is held, the ten arrangement buttons show the performances on the USB drive instead of their own contents (ADR-109).

| gesture | what it does |
| --- | --- |
| **SHIFT** held | saved performances light **yellow**; the drive is read again at each press of SHIFT |
| SHIFT and a press on a saved performance | arms it: the button blinks green for 3 s; SHIFT may be let go |
| a second press of the same button within 3 s | loads that performance on the press; the button blinks yellow until it plays. Any other press disarms it |
| SHIFT and a hold of 1 s | deletes that performance from the drive; the button goes dark. Letting go of SHIFT, any other press or the controller going away cancels the hold. SHIFT+PLAY brings it back on its button until the next save |

What is playing carries on while the files are read. Then it fades out over a few milliseconds and the loaded performance starts at the top of its phrase, with its own tempo, loops, volumes, sampler, patterns and arrangement buttons. Loops that were paused when it was saved stay paused. The effect dials stay where they are. If a file is missing or damaged the whole grid flashes red and nothing changes.

A new save takes the lowest free button. With all ten taken it takes the button of the oldest one shown; the older performance stays on the drive and appears again when the newer one is deleted.

## Quant pad 6: exponent list or accept all beats

Pad 6 sits in the bottom row directly under the input pads 14 and 22. It
lights **green** while the default exponent list above is active, and
**yellow** while **accept all beats** is active. Accept all beats is the older
rule: the first loop takes any beat count from 1 to 128 (so 3, 5, 6 and 7 beat
phrases are possible) and later loops fold to halves and quarters of that
phrase. Each press toggles the mode. The mode is written to
`/run/aloop/quant_mode`, so it survives a service restart and CLEAR_ALL; a
reboot returns to the exponent list. Telemetry reports `quant_all_beats`.

## Pad 30: free play, note repeat and arp, or sequence

Pads 30 and 38 are in the same column as the quant pad, above input pad 22 (ADR-105). Each press of pad 30 steps to the next mode:

| light | mode | what the keys do |
| --- | --- | --- |
| red | free play | play as always |
| yellow | note repeat and arp | held drum keys strike together on every step; held keys of the keys sample, the granulator or the synth are played one after another |
| green | sequence | play at once and are recorded into a 16-beat pattern, which then repeats; more keys add to it |

A tap stays in the new mode. **Held** while keys are played, the pad is a visit: letting go returns to the mode before, so note repeat lasts as long as the finger.

The pattern goes on playing in red and yellow, so an arp can be played over it. Only green records keys and sound dials. While the pattern is stopped the light blinks, and the next press starts the pattern again without changing the mode.

Steps and patterns follow the first loop, as every other loop does. Before there is a loop they follow the Link beat. Drums, the keys sample and the granulator start on the exact sample; the synth starts within 16 samples (0.3 ms), because it renders in blocks of 32. Keys that would drive pitch-lock (no synth, no sample on the key, granulator off) are not repeated or recorded.

STOP ALL stops every loop and the pattern at once and keeps them; a loop still recording is finished to its usual length first. The same button takes it back: with nothing playing, STOP ALL starts again what its last press stopped, all from the same beat. It does so from half a second after the stop, so hitting it twice ends a song, and only until a loop pad or an arrangement is pressed. Loops muted one by one stay muted. SHIFT + STOP ALL only ever stops. CLEAR ALL stops the pattern and keeps it. A sampler state stores the pattern with its dial settings, and switching to a state brings its pattern back; a state stored without a pattern stops the one that plays.

## Pad 38: the dials set the arp and the pattern

A tap puts the eight dials on the parameters below, and another tap gives them back; held while a dial is turned, the pad is a visit, and letting go returns to the dials before; so does any FX bank pad or the synth gesture.

| dial (CC) | in yellow, and in red with no pattern | in green, and in red with a pattern |
| --- | --- | --- |
| 1 (48) | rate: 4, 2, 1, 2/3, 1/2, 1/3, 1/4, 1/6, 1/8, 1/12, 1/16 beat; starts at 1/4 beat (sixteenths) | length: 1, 2, 3, 4, 6, 8, 12, 16 beats; starts at 16 |
| 2 (49) | gate: how much of the step a note lasts, 5 to 100%; starts at half | note length: a quarter to four times as played; the centre is as played |
| 3 (50) | swing: every second step later, up to full triplet swing | swing |
| 4 (51) | octaves, 1 to 4 | quantise strength, from as played to exactly on the grid; starts at as played |
| 5 (54) | direction: up, down, up and down, random, as played | quantise grid: 1, 1/2, 1/3, 1/4, 1/6, 1/8 beat; starts at 1/4 |
| 6 (55) | latch (upper half): released keys go on until the next chord | record on (upper half) or off |
| 7 (57) | accent: notes off the beat get quieter | accent |
| 8 (53) | transpose, 24 semitones down to 24 up; the centre is none | transpose |

Drum keys ignore octaves and transpose. Quantise, swing, note length and transpose change how the pattern plays and never what was recorded, so turning them back restores it.

Outside green, a dial of the synth turned while a loop plays repeats with that loop until it is touched again, and so does everything turned on a held loop pad. The stations' dials follow the hand and do not repeat; see `docs/PRESSES.md`.

Dial moves are recorded too, and repeat with the pattern. In green that is every sound dial of every FX bank and of the synth. On the parameters page it is every dial except latch, length and record, whenever a pattern plays. Turning a dial that has a recorded move replaces the move from there on, for as long as the dial is turned. A pattern holds 512 notes and 1024 dial positions.

**SHIFT + pad 38** stops the arp, empties the pattern and sets every parameter back to its default, at once. SHIFT+PLAY brings the pattern back. Pressed again with nothing left to empty, it does nothing, so the way back stays.

Light: yellow while the dials are on this page, green while a chord is on, red while a scale is on. Two or three of them take turns, half a beat each. While neither chord nor scale is on and a pattern plays, it also flashes red on the pattern's first beat and green on every fourth beat after it.

## Pad 38 also gives the keys chords and scales

| on pad 38 | does |
|---|---|
| held + one of the twelve lowest keys | a chord on every key above them; the same low key again switches it off |
| a second tap within 0.4 s | a scale, on or off; the first tap is taken back, so page and dials are as before |
| the second press held + a low key | that key is the scale's root |
| the second press held + dial 1 | one of the eight scales |

Every press acts at once and none waits for a second. A third tap in time takes the second back, so three taps end where one ends. Holding the pad for a chord or a dial is no tap.

| low key | chord | low key | chord |
|---|---|---|---|
| C | minor | F# | sus 4 |
| C# | major | G | diminished |
| D | minor 7 | G# | fifth |
| D# | major 7 | A | octaves |
| E | minor 9 | A# | fourths |
| F | sus 2 | B | dub minor |

Dial 1 from left to right: minor, phrygian, dorian, harmonic minor, pentatonic, major, blues, whole tone. A wrong key sounds as the next right one below. With both on, the key goes to the scale first and the chord is built on it. Both are off after switching on, with C minor chosen.

They work for the synth and the keys sample, on the keys above the lowest twelve. Drums and pitch lock never change, and a chord leaves out a note that would strike a recorded drum. The arp and the pattern get the notes as they sound. A chord changed under held keys ends with those keys. An SMK-420 has its own chords and scales, so its keys are left as they come. The displays name both, for example `C PHRYGIAN + MINOR 7`; where that is too long for the line, they take turns on the beat.

## Drum button: a double tap clears all 25 drums

Exactly two presses of the drum button (note 66) within 0.4 s, with no drum recorded in between and no third press, empty all 25 drum slots 0.4 s after the second press. Three or more taps at musical rates, or a controller's repeated note-on, clear nothing. A drum that is sounding fades out over 10 ms. The keys sample, stored sampler states and stored drums stay. SHIFT+PLAY brings the drums back.

## Input pads 14 and 22: processed-and-looped or passthrough-only

Pads 14 (input 1, the beeper) and 22 (input 2) sit immediately left of the beat pads, beside the metronome at 15. Each press toggles that input between:

- **processed and looped** (recordable): the input goes through the input effects and into the take;
- **passthrough-only**: the input is unprocessed, not recorded, and monitored to master and cue.

**Its level: hold the pad and turn any knob.** The middle is 0 dB, the right end +12 dB, the left end silence, and a knob on its way past the middle stands at 0 dB for one step. With both pads held both move. The switch acts on the press, and the first turn puts it back; while a take is running it waits for the release and stays away if a knob was turned, so no hole gets into the take. A loop holds the level that was heard. Both inputs are at 0 dB after every start and after back to base, whose undo brings the levels back. CLEAR ALL and saved performances leave them alone.

The mode is written to `/run/aloop/input_modes`, so it survives a service restart. At boot it comes from `[inputs]` `input1_mode` and `input2_mode` in `/etc/aloop.conf`, so it survives a reboot. CLEAR_ALL keeps the current mode. Telemetry reports `input_recordable` and `fx_bank`.

**KO2 device roles.** `ko2_device_match` in `/etc/aloop.conf` names the KO2 card. The KO2 always receives MIDI clock when it is plugged in, whatever else is connected. It is the audio interface only when it is the sole plugged-in full-duplex audio interface (the onboard codec does not count, ADR-070, nor does an SMK-37 keyboard's own audio unless `instrument_device` or `instrument_device_match` names it): with another audio interface, such as the AIR 192, plugged in with it, the KO2 is skipped for audio and that interface is used. The choice follows plug and unplug while audio runs (checked every 2 s), and the inputs follow it. With no interface at boot, aloop keeps checking the card list until one opens (ADR-067). A named `instrument_device` such as `hw:AIR192,0` is used when that card is present, ahead of `instrument_device_match` and auto selection, but never as the KO2 while another audio interface is plugged in (ADR-068). While the KO2 is the instrument, both inputs stay processed-and-looped at boot and on every press of pads 14 and 22, and its capture is recorded into the loops only while SHIFT is held (ADR-079), into the sampler and USB always, and never reaches master or cue (ADR-073, ADR-076), so the KO2's own return is never heard. A press while the KO2 is attached leaves `/run/aloop/input_modes` unchanged. (ADR-066) The control reader binds every controller it has a profile for and every MIDI interface, but never the KO2's MIDI port (ADR-071). The KO stands still after power-on and starts with the first loop, on that loop's top; clear-all, undo and a new take never restart it (ADR-168).

**MIDI clock lead.** The KO gets its clock 24 ms early without any setting, because an EP-40 sounds that much after its pulse (archive#ko-clock-lead-pi4-2026-12-22). `midi_clock_lead_us` in the `[midi]` section of `/etc/aloop.conf` replaces that and sends every MIDI clock pulse to every device that many microseconds early, so a receiver that answers late still lands its kick on the loop beat. Without the setting other devices get each pulse on its Link time. Set it from the measured offset of the receiver's kick against the loop beat, then measure again: it should read about 0 ms. The step is absorbed by the follower's 2/3 to 3/2 interval clamp, and nothing delays playback (ADR-091).

## Cue and master outputs

The **cue** output (the artist) always plays every input: effected inputs and passthrough inputs, whatever shift-sus is. The **master** output (the audience) is gated by shift-sus, the sustain latch set with SHIFT+sustain: with it off the audience hears nothing from the performance, and with it on master carries the effected and passthrough inputs. Pads 14 and 22 only choose effected or passthrough per input and never change either gate. Clips and loops record from the record tap, which is not gated, so they still record while master is silent.

## Verified final rig state

Shift-sus (SHIFT+sustain) gates **only** the audience/master output. It does not gate cue, record taps, clips or loops. The cue output (the artist) always plays every input: effected inputs and passthrough inputs. With shift-sus off the master output is silent; with it on master carries the effected and passthrough inputs.

Pads 14 and 22 set each channel to effected/loopable (`recordable`) or passthrough-only. They never change the output gates. The record tap depends only on the per-channel mode, not on shift-sus.

Boot defaults are: latch on, both inputs processed-looped, FX bank Dub. A controller without lit input pads gives no way to see a passthrough input, so neither input starts in passthrough (ADR-039). The AIR192 USB/Direct knob is already fully USB (there is no ALSA control for this knob). Latch-off clipping on Focusrite channel 2 comes from the high mic/beeper gain used for the timing test, not a hardware direct-monitor loop. `focusrite-input2-guard.service` (Line In 2 Pad on, Air off, Level Line, with its udev rule) is the mitigation, and lowering the mic gain after the test removes the condition. The Focusrite input-2 guard re-applies `Line In 2 Pad = cap`, `Line In 2 Air = off`, `Line In 2 Level = Line` at boot and on Focusrite USB re-enumeration.

Measured on the final tree with the local Pi ticker: first-loop arm offset mean -0.65 ms, stdev 1.81 ms over five bar-aligned trials; computed audio path 256 frames / 5.333 ms from 48 kHz, 64-frame block and a 2-period playback buffer; measured ALSA round trip 3.371-3.619 ms. Numeric evidence: archive#final-rig-timing.

## Other controllers

The APC Key 25 is the reference surface. Over 70 other profiles covering about 60 controllers (Akai APC mini/mk2, APC Key 25 mk2, APC40 mkII, APC64, Fire, MPK Mini/Plus/IV, MPK225/249/261, MPD218/226/232, LPD8; Novation Launchpad mk1 to Pro MK3, every Launchkey from MK1 to MK4, FLkey, Launch Control/XL/XL 3/3; Korg nanoKONTROL2, nanoPAD2, nanoKEY2, microKEY; Arturia MiniLab mkII/3, KeyLab Essential/mkII, BeatStep, KeyStep; Behringer X-TOUCH MINI; Ableton Push 1/2; M-Audio Oxygen Pro, Hammer 88 Pro, Code, Keystation; Alesis V/VI; Roland A-PRO; Native Instruments Komplete Kontrol A/M; Nektar Impact/GX/SE) are detected by USB id or card name. Each one is opened alongside the others, so a grid and a keyboard work together. The device that receives the MIDI clock (the KO, `ko2_device_match`) is never opened as a controller (ADR-071).

A MIDI interface carries DIN MIDI as an ALSA raw MIDI port: Blokas Pisound, class-compliant USB MIDI interfaces and cables (Roland UM-ONE, M-Audio MIDISPORT and Uno, CH345 cables, iConnectivity mio, ESI M4U, Yamaha UX16, MOTU micro lite and MIDI Express), and audio interfaces with DIN sockets (Focusrite Scarlett 4i4 to 18i20, Behringer UMC204HD/404HD/1820, Steinberg UR). Whatever is plugged into DIN in plays the keybed: notes on every channel, the sustain pedal, and pitch bend as the mod wheel, so a drum machine or keyboard on DIN can never reach a looper, clear or delete. DIN out receives the MIDI clock and transport the same way the KO's USB port does, so a KO or drum machine on DIN follows the loops. Its messages are rewritten to the APC messages above and the APC LED state is redrawn on its own LEDs. The per-device layout, the shared 8x8 layout and the LED colours are in [CONTROLLERS.md](CONTROLLERS.md) and drawn per controller on the site (`docs/controllers/`), both generated from the tables. Every table except the APC Key 25 is assumed from public documentation and not yet captured from a real unit (see docs/PENDING_VALIDATION.md).

## Operator checks before a set

- `node tools/stage-readiness/check-stage.mjs --askpass <script that prints the Pi password>` reads Pi telemetry, the ESP status (including the sidechain pot, `pot0`), the Focusrite input-2 guard and a 10 s capture of Focusrite channel 2, then prints one `STAGE_READY PASS|FAIL` line for the clock and audio, and a `WARN` line when clip storage is not a real block-backed USB drive. `--self-test` shows it failing on a known-bad latch value without touching the rig.
- `node tools/press-latency/press-latency.js --run --record-note 2` presses the looper 0 record pad over MIDI and measures press to beep on Focusrite channel 2. Its numbers are quantisation to the next beat, not device latency (archive#final-rig-timing).

## Stations: DUB, BUILD and CLOUD

A station is one job, complete under the eight dials. DUB (note 67) throws echoes and space around what comes in. BUILD (68) builds tension on everything that plays, loops included, and drops back to clean. CLOUD (69) lets what just played hang in the air as a pad or drone.

| Knob (CC) | DUB | BUILD | CLOUD |
|---|---|---|---|
| 1 (48) | Reverb | **Reverb**: a wash over the whole mix; from the middle up it takes over from the dry sound | **Reverb**: the same reverb as on DUB |
| 2 (49) | Delay | **Roll**: off, then the last half beat, beat, two beats or three beats of every four repeat, then all of them | **Blend**: off, then the frozen sound fades in as the dry sound fades out, at one loudness; fully forward only the cloud is left |
| 3 (50) | Delay time | **Time**: the length of a repeat and of a gate step: 1/8, 1/6, 1/4, 1/3, 1/2, 1 or 2 beats, longer forward | **Time**: grain length, 35 to 900 ms, longer forward |
| 4 (51) | High-pass | the same | the same |
| 5 (54) | Resonance | the same | the same |
| 6 (55) | Low-pass | the same | the same |
| 7 (57) | **Pitch** of what is played live: -12 to +12 semitones, untouched in the middle; the pitch wheel bends from there | **Gate** on the beat grid | **Pitch**: -12 to +12 semitones, unison in the middle |
| 8 (53) | Formant | **Pump**: everything dips after the kick and comes back | **Shimmer**: more and more grains an interval higher |

**One filter.** Dials 4, 5 and 6 are DUB's filter on all three stations: the same filter, range, slope and value, so going to another station changes nothing in it. It works on what is played live and on the cloud, and with SHIFT held on the loops, as it always did on DUB.

**Where a dial rests.** LOWPASS rests fully open at 1 and PITCH in the middle. TIME stands where it sounds good at the first touch. Everything else rests at 0. With both stations at rest the sound is untouched, bit for bit.

**Tap and hold.** The same on every station:

- A tap selects the station. A tap on DUB does nothing more: it never cleans. SHIFT + DUB held for 1 s brings every effect to its base.
- A tap on BUILD or CLOUD while it is selected **drops it to clean as you let go**. The dials and the filter go to their base, recorded moves of them stay silent, and reverb tails ring out. CLOUD leaves DUB's reverb as it is. The next tap brings everything back. Turning a dial instead starts again from clean. So the drop is the moment of letting go: press early, release on the one.
- Holding the pad lends the dials its second layer, and each dial refines the one that sits in the same place. Let go and you are back where you were. A hold with a turned dial or a pressed loop pad never counts as a tap.

| Knob | DUB held | BUILD held | CLOUD held |
|---|---|---|---|
| 1 | **Tail** of the reverb | **Tail**: 0.6 to 14 s | |
| 2 | **Feedback** of the delay; past the edge only while the pad is held | **Rise**: the repeats climb, up to an octave | **Feed**: new sound flows into the frozen one |
| 3 | **Mod rate** | **Gate rate**: a quarter, half, one, two or four times TIME | **Density**: 3 to 16 grains at once |
| 4 | **Tone** of the echoes | **Noise**: hiss that gets louder and brighter | **Keys**: off, then the keys play grains, from Glass over Cloud and Chop to Shatter |
| 5 | **Phaser** one way, **flanger** the other | **Tone** of the drive, dark to bright | **Scatter**: from one held moment to the whole last 2.7 s |
| 6 | **Drive** | **Drive** of the whole mix at an unchanged loudness | **Reverse**: share of grains that run backwards |
| 7 | **Warble** | **Gate shape**: soft swell to short stab | **Spray**: detune, up to a semitone |
| 8 | | **Pump shape**: how late the sound is back | **Scale** of SHIMMER: octave, two octaves, fifth and octave, minor triad, minor pentatonic |

**Moments.** While a station pad is held, the twelve lowest drum keys (from the first C) are moments. Each lasts as long as its key is down, also after the station pad is let go:

| key | moment | key | moment |
|---|---|---|---|
| C | throw to the reverb | C# | repeat one beat |
| D | throw to the delay | D# | repeat half a beat |
| E | freeze | F# | repeat a quarter |
| F | low cut | G# | repeat an eighth |
| G | sweep up | A# | repeat a sixteenth |
| A | gate in sixteenths | | |
| B | tape stop | | |

The keys above go on playing. Whoever struck one of the twelve in the half second before the station pad keeps drumming for the first 0.2 s of the hold, so a tap on a station takes no drum away; a key that is already down stays what it was. SHIFT + key stays the pitch lock, and while a drum is being recorded the keys stay drums. On a grid without keys the twelve lowest pads of its key rows do this; a pad controller with no keys at all lends its hold to a connected keyboard, never to DIN.

**Cut.** With a station pad held, STOP ALL held silences the loops and what is played, while echoes and reverb ring on; let go and everything is back in its place.

**From the top.** With a station pad held, the metronome pad (15) starts every loop at its beginning on the next beat.

**Tap tempo.** SHIFT and the metronome pad, four taps before the first loop, set the tempo. Once there is a loop it does nothing.

Moments, the cut and from the top are never recorded as moves, a hold that used one is no tap, and a controller that is pulled out lets go of all of them. What is held belongs to the finger on it: CLEAR ALL, undo, back to base, a dropped station and a saved performance neither end it nor keep it, and with nobody holding it is always at rest. By Bluetooth, where a release can get lost, a held station lends only its dials and STOP ALL always stops.

**Lights.** BUILD and CLOUD are lit while they change the sound.

**A build that drops by itself (ADR-201).** Hold BUILD and press a pad of the right column: 23 is 4 bars, 31 is 8, 39 is 16 (they light yellow). Lows thin out, the room opens, noise rises, a roll quickens, the last beats fall silent, and everything opens on the first beat of the bar. The three pads count down in red and blink in the last bar; screens show DROP and the bars left, the page `Drop in 3`. A tap on BUILD drops at once. BUILD held and a length pressed during a build puts the drop off. The stations' dials stay yours meanwhile. It needs a loop, since it counts that loop's bars.

**Several loops on the next bar (ADR-201).** Hold QUANT, tap the loops to start or stop, or an arrangement, and let go: all change together on the next bar, or at the drop while a build runs. Green blinking will start, yellow will stop. A second tap takes one back. With no loop playing it happens at once. QUANT alone still switches the lengths.

**Sidechain.** With BUILD held, a loop pad makes that loop a sidechain source instead of arming or pausing it: the other loops duck with its level. Erasing the loop clears it. PUMP needs no source: it follows the beat and lets the first tenth of the beat through, so a kick in the mix keeps its punch.

**Playing CLOUD.** Turn BLEND up and the last 2.7 seconds stay in the air; the liveliest moment of the last second is where SCATTER starts from. Back at 0 it listens again. The cloud enters before the DUB effects, so it can be thrown into the echo, and a loop recorded while BLEND is fully forward holds only the pad: that is how a loop becomes a drone. Bass below 110 Hz stays out of the cloud.

**SHIFT and BUILD** selects the sampler's envelopes: filter attack, decay, sustain, release, then the same four for the level. SHIFT and CLOUD is the synth (below). The low-pass slope is dial 8 of DUB's second layer.

ADR-166 has the reasons and the measurements.

Real key velocity
scales overall voice loudness for both instruments, and (for granular voices
only) grain spawn density, so a harder key press plays louder — and for the
granulator, spawns a denser, brighter grain cloud.

### Playing grains from the keys (ADR-052)

Hold CLOUD and turn KEYS up: every key plays a grain cloud, even when
nothing is recorded: the keybed reads the live-source ring, transposed from
C4, instead of handing the key to the live pitch shifter. The dial goes through the
four grain sets Glass, Cloud, Chop and Shatter; at 0 the keys play normally. DENSITY,
REVERSE, SPRAY and SCALE shape these grains too once they have been turned. A recorded chromatic
take or drum slot is used in its place when present. A granular note fades in
over at least 8 ms and, after the key is released, keeps spawning grains while
it fades out over at least 450 ms (longer if the sampler release dial asks for
it), so a cloud tails off instead of stopping dead. A granular drum slot sounds
while its key is held and fades out after release; before, it never stopped
until a later note took its voice. The sustain pedal (without SHIFT) holds
sampler and granulator notes after key-up and releases them when lifted,
exactly as it does for the synth; replaying a held note restarts it rather
than stacking a second voice.

## Surge synth: SHIFT + CLOUD, keybed, 8 dials with a SHIFT layer (ADR-046)

SHIFT plus the CLOUD pad engages the synth: the keybed plays it and the 8 knobs
become its dials. Pressing any station pad (DUB, BUILD, CLOUD) hands the knobs back
to that station while the keybed keeps playing the synth; SHIFT plus CLOUD brings
the knobs back to the synth, and SHIFT plus CLOUD again with the knobs already on
the synth releases it (notes stop, the keybed returns to the pitch-lock voices).
While the synth is engaged the keybed does not drive pitch-lock.

The synth is Surge XT's engine (no factory patches or data) running one Twist
oscillator (16 synthesis models), a filter, a waveshaper, an LFO and reverb and
delay sends. Turning a knob plays the plain layer through the current patch's
bank; turning it while SHIFT is held plays the SHIFT layer. Each layer keeps its
own value, and a knob moves its value from where it is toward the end it is
turned to, so switching layers or sounds never jumps. The same eight physical
knobs, moves, undo, automation and stored performances follow whichever dial
the current sound's bank puts on each knob.

Every sound carries its own bank of eight dials (`src/dsp/synth_patch.h`,
`tools/shelf-bank/banks.json`, `tools/sweet-spots/banks.py`), so a bass opens on
its timbre, filter and drive, a lead on its glide and bite, a pad on its attack,
release and motion. Cutoff is the fifth knob wherever a sound has one. Dial names
on the portal change with the sound. OFF BEAT keeps Engine on K1 and Cutoff, Resonance,
Contour and Space on K5 to K8, with Morph, Shape and Decay on K2 to K4:

| Knob (CC) | Plain on OFF BEAT | With SHIFT held (always these dials) |
|---|---|---|
| 1 (48) | Engine: 16 models (waveforms, waveshaper, 2-operator FM, formant/PD, harmonic, wavetable, chords, vowels/speech, granular cloud, filtered noise, particle noise, inharmonic string, modal resonator, analog kick, snare, hi-hat) | Filter model: vintage ladder, OB-Xd 24, diode, K35 low, band 24, K35 high, notch, comb |
| 2 (49) | Morph | Filter envelope amount (centre is none) |
| 3 (50) | Timbre | Drive into the saturator |
| 4 (51) | Decay | Motion rate (LFO 0.05 to 20 Hz) |
| 5 (54) | Cutoff | Motion depth (LFO into morph, timbre and cutoff) |
| 6 (55) | Resonance | Aux: the model's second output mixed in |
| 7 (57) | Contour: pluck, then keys (full sustain from about a third), then pad with slow attack and long release (amp and filter envelopes together); starts at keys | Voice: poly below half, mono legato with rising glide above |
| 8 (53) | Space: reverb, then delay past half | Octave -2 to +2 |

The SHIFT layer and the numbered dials below remain ordinary flows: any of the
fifty dials can still be reached by its number, whatever bank the sound uses,
and turning a patch dial moves the physical knob that currently points at it.

### Inside the sound (ADR-167)

The sixteen dials above are part of fifty, each with a number that never changes,
a name and a value a screen can show (`src/dsp/synth_patch.h`). A keyboard reaches
them by number; notes that sound keep sounding while any of them moves.

| Number | Dial | Range |
|---|---|---|
| 0 WIDTH | detuned copies of the whole sound | 1 to 7 voices |
| 1 MOTION, 2 SPEED | depth of the motion, and its length on the beat | 0 to 100 %; 8 bars to 1/32, or free |
| 17 to 23 | where the motion goes: filter, shape, pitch, level, bite, width | on, off |
| 24 to 28 | its wave: sine, saw down, saw up, square, random | one of them |
| 3 ENVELOPE, 44 PITCH ENV | the filter's envelope on the cutoff and on the pitch | -100 to +100 % |
| 4 BITE | the second oscillator multiplied into the first | 0 to 100 % |
| 5 SUB NOISE | back a sine one octave down, forward noise | off in the middle |
| 6 INTERVAL | a second oscillator with the same engine | -24 to +24 semitones, detuned beside the middle, off in it |
| 7 GLIDE | back many notes, forward one note, further with glide | to 500 ms |
| 8 to 11 | ATTACK, DECAY, SUSTAIN, RELEASE; the filter's envelope moves along | 4 ms to 4 s, 5 ms to 10 s |
| 38 to 41 | the same four of the filter's envelope alone | the same |
| 12 CUTOFF, 13 RESONANCE, 34 FILTER, 42 KEY TRACK | the filter | 42 Hz to 20 kHz, eight types |
| 14 ENGINE, 35 HARMONIC, 29 SHAPE, 36 MORPH, 37 AUX | the oscillator | |
| 15 DRIVE, 16 LEVEL | into the saturator, out of the synth | off to +5.8 dB |
| 30 PITCH, 49 OCTAVE | | -24 to +24 semitones, -2 to +2 octaves |
| 31 REVERB, 32 DELAY, 33 DLY TIME | the two sends one by one, the echo on the beat | 1/32 to 1/2 with dots and triplets, or 250 ms |
| 43 VELOCITY | how much a harder key is louder and brighter | 0 to 100 % |
| 45 LENGTH | decay and release of both envelopes together | an eighth to eight times |
| 46 CONTOUR, 47 SPACE, 48 FREE RATE | the dials that set several of these at once, and the motion's own rate | |

256 sounds stand on four shelves, each of four families of sixteen (`tools/sweet-spots/places.txt`, ADR-198). LIVE held
opens them: the lowest loop row chooses the shelf, the right column the family, the sixteen loop pads above the sound.
Switching on gives OFF BEAT, the first. A screen shows the first ten letters of a name. The first shelf is the 64 sounds
that passed on the SMK-420, by the same numbers (`tools/shelf-bank`, ADR-192); the SMK-420 calls only those by number.
The synth map's next-sound note and sound CC (113) step through all 256 in the order of the pads, family CC (112) through
the sixteen families.

Rows of a family are basses, leads, stabs and plucks, pads. TOOLS is laid out by use: HITS are kicks, snares, toms and
hats; FX are rises, falls, signals and beds; VOICES and WORLD go from low to high and from struck to held.

| Shelf | Family | Sounds, a row of pads at a time |
|---|---|---|
| STYLES | PSY, 25 to 40 | OFF BEAT, BUNGEE, THREE EDGE, ELASTIC / TALKER, GLISS, TICK, CHATTER / REED GATE, STRUCK, SIDESTEP, BLOB / INHALE, SLOW BLOCK, SWEEP, WASH |
| STYLES | PSYDUB, 41 to 56 | ROUND SING, DEEP REST, LOW TIDE, FALLING / SCOOPED, DUB REED, DELAY WHIP, CHIRP / DUB ORGAN, CLAV COMP, ORGAN BUBB, SKANK / DEEP BANK, STEPPING, DUB VEIL, ORGAN BED |
| STYLES | ROOTS, 57 to 72 | ROUND, PLUMB, HOLLOW, SLIDER / SIREN, REED, CELLS, PLUCK / CHOP, BUBBLE, DEAD STOP, THROWN / LAST CHORD, WEATHER, HAZE, EDGE |
| STYLES | DEEP, 73 to 88 | SINGING, GROUND, TWO FLOORS, SKIN NOTE / FAR HORN, OCTAVES, VOICE, TINE / WORN KEYS, SHORT PAIR, WIDE STAB, SOFT PLUCK / STRINGS, LOW ORGAN, DUST, SLOW BUILD |
| CLUB | GOA | SAW ROLL, PSY BASS, PHASE ROLL, GOA BASS / GOA SWEEP, HAND SWEPT, SAW GRID, UNISON LED / LOOSE ARP, SUPER STAB, GOA PLUCK, GATED LEAD / HYBRID PAD, PULSE VEIL, ANTHEM, ACID TIDE |
| CLUB | FOREST | FIRST STEP, GNARL, NIGHT ROLL, SWAMP / SNAKE, CROAKER, FROG STEP, SHRIEK / WET SNAP, TWO DROPS, OFF KEY, FM GRID / UNDERTOW, COMB WIND, FROZEN RES, DREAD |
| CLUB | TECHNO | LOW PULSE, SLOW PUMP, PURE SUB, RUMBLE / TWIN PEAKS, FM DICE, ROBOTIC, GATE GROWL / BLOOM STAB, DARK CHORD, ACID GLTCH, DUB TECH / PALETTE, VOICINGS, FM CHOP, IRON HUM |
| CLUB | RAVE | SH101 BASS, SQUARE HOP, RUBBERY SQ, LOW VACUUM / RAVE BITE, RAVE DICE, VACUUM, SYNC LEAD / RAVE CHORD, WASH STAB, ACID PLUCK, HIGH WIRE / VOWEL STEP, BRASS TIDE, LOOSE BEND, HOLD CHORD |
| SLOW | HEAVY | WHOMPER, GROWLER, WARP TABLE, REESE DIVE / BASS SQLCH, CRUSH FORM, CPLX LEAD, CHEWY / WOMP, FRAME DICE, SCREECH, ARP SLICE / LOOSE WOB, WHEEL SAW, CLIMBER, STAGGR PAD |
| SLOW | WAVE | NEON BASS, SLAP BASS, CHROME SUB, TWIN BASS / NIGHT LEAD, FM STACK, SLIDE LEAD, SINE TUNE / GLASS KEYS, BRASS HIT, TIN TINE, BENT CHORD / SUNSET, STRING BOX, HORIZON, FM DREAM |
| SLOW | LOFI | UPRIGHT, DUB SLIDE, SOFT THUMB, OLD SUB / SAD LEAD, WHISTLER, MUTED HORN, TOY FLUTE / DUSTY KEYS, FELT KEYS, NYLON, PLECTRUM / WORN TAPE, LAMP LIGHT, SLOW DRIFT, VINYL AIR |
| SLOW | AMBIENT | DEEP FLOOR, SUB SWELL, CELLO LOW, DRONE TUBE / FAR LIGHT, GLASS LINE, SLOW BOW, TWINKLE / SOFT BELL, GLASS DICE, MODAL PLK, COMB PLUCK / AURORA, THROAT PAD, CLOUD GRAN, HERTZ GRAN |
| TOOLS | HITS | SHORT KICK, BALL KICK, RING KICK, 3LANE KICK / BODY SNARE, TIGHT SNR, BIG SNARE, NOISE PING / BENT TABLA, WOOD DRUM, PING TOM, LOOP PERC / NOISE HAT, OPEN HAT, METAL HAT, DICE HAT |
| TOOLS | FX | LASER RISE, SPIN UP, POWER UP, CLICK RUN / LASER FALL, LONG FALL, OVERLOAD, BOOM / BLEEPS, PICKUP, CLANG, MEGAPHONE / SURF, FOIL, LOW SWEEP, BACKWARDS |
| TOOLS | VOICES | MONK, GROAN, LOW CHANT, CREAKY / YELPING, SLOW YELL, WAILER, SCREECH UP / VOCAL CHOP, VOX GLITCH, ROBO MONK, SPOKEN / CHOIR, OPEN AAH, HUMMING, WHISPERS |
| TOOLS | WORLD | HELL HORN, DONK, TANPURA, BIG SKIN / PAN PIPE, WOOD FLUTE, SAND REED, BLACK PIPE / WOOD BAR, WOOD PIPE, ODD MALLET, GLASS BELL / MAGIC BEAM, SING BOWL, STRING SEA, NIGHT BUGS |

**Four shapes (ADR-199).** The lit pad pressed again gives the same sound in its next shape: PLAIN (green), BRIGHT (red),
SOFT (green, blinking), WILD (red, blinking), then PLAIN again. A shape is another place of the sound's own eight knobs, at
the same loudness, so every knob goes on from it. SHIFT + PLAY takes it back. A saved performance keeps it.

**The same knob does the same job.** On every sound the lower four knobs are brightness, resonance or envelope, drive, and
space; the upper four are the two that change the tone, then how a note begins or slides, then how it falls. A dial that a
sound does not answer to is replaced by one it does.

**The good range (ADR-200).** Each knob's range where the sound stays audible, unbroken and moving was measured
(`tools/sweet-spots`). It fills the middle 70 % of the knob, and the ends still reach the whole dial. The page shows it as a
green arc. Dials in steps (ENGINE, SPEED, DLY TIME, INTERVAL, GLIDE) keep an even way.

The sounds after the first 64 are 27 from the patch catalog (`src/dsp/catalog_sounds.h`) and 165 lesson sounds
(`src/dsp/lesson_sounds.h`): known ways to make a sound, rebuilt on this engine. Each keeps its number inside the code, and a
saved performance finds its sound by name.

They are written as text in `tools/lesson-sounds/sounds.txt`: `family`, then for each sound its
`job`, the phrase it `plays`, its `keys`, the eight dials of its `bank`, what must be heard (`want`,
a measure with its lowest and highest value) and its dials with the units of `tools/patch-bench`.
`all` holds the dials every sound shares; `clicks` marks a sound that is made of clicks. After an edit:
`check.py --level` sets the LEVEL dials, `build.py` writes the header, `check.py --write` renders
every sound and fails on a wrong level, a peak, DC, a click, a tail over 12 s, equal tone for soft and
hard keys, a missed `want`, or two sounds nearer than the nearest two of the first 91; it leaves what
it measured in `measured.tsv`. `check.py --bank` turns each bank dial a little and further, and names
those that do nothing or jump. New sounds go at the end of the file, or numbers in use move.

The synth is mixed into the live input after the SHIFT fold, so it stays audible
while SHIFT is held, records into loops like the instrument inputs, and goes
through the input effects. Turning a synth knob while SHIFT is held cancels
SHIFT's loop-resample fold for the rest of that hold, so reaching the second layer
does not mute the live input; SHIFT alone still folds, with the synth on top.

While the synth is engaged the sustain pedal holds its notes (SHIFT plus sustain
still toggles the latch and holds nothing), the pitch wheel or strip (absolute
pitch, CC 52; the crossfader on the APC40) bends it up to two semitones either way
instead of bending the pitch-lock stage, and the mod wheel (CC 1) opens its cutoff
and timbre. Releasing the synth lets go of the pedal and centres the bend.

## 6-voice polyphonic pitch-lock (SHIFT + keybed)

Holding SHIFT and pressing keys drives a 6-voice polyphonic pitch-lock engine
(`multitranspose.dsp`) — a Whammy/Manipulator-style harmonizer where the
output lands on the exact held key regardless of the input's actual pitch.

- Each held key claims one of 6 voice slots (reuse-own-slot / prefer-unheld /
  oldest-steal allocation).
- The transpose window is pitch-synchronous (sized from the detected input
  period, capped at 20ms), not a fixed window, so large shifts track
  correctly and rapid retriggers stay click-safe.
- SHIFT alone (no key held) is a separate gesture — the native fold mechanism
  that lets the previous block's loop content bleed into the live input.
- SHIFT + `fx/monitorfold`'s **free-transpose** mode redirects the whole
  tracking/shifting engine onto the loop content itself instead of the dry
  input — a live "pitch-shift the loop" gesture on the same voice engine.
- Locked pitch **replaces** the original signal — a dry/pitch-lock crossfade
  gate closes as voices gate, so this is a lock, never a harmonizer sitting on
  top of the unshifted signal.

## Grid-beat visualization

The top-right pad at note 15 (`kApcBeatPadNotes[0]`) is the metronome: one
light that flashes once per Link beat over a background colour. The flash
starts 30 ms before the beat (`kBeatLeadMs`, held to within about 50 µs by a
short spin before the poll wake) and lasts 100 ms (`kApcBeatFlashMs`). The
flash and background colours come from `kMetronomeStates` in
`src/control/apc_leds.h`, a 16-entry table indexed by the Link beat modulo 16, in four
stages of four beats: beats 0-3 red over black, beats 4-7 red over green,
beats 8-11 red over yellow (APC velocity 5), beats 12-15 green over red
(background red). Black is APC velocity 0. The flash is on every beat. A
flash whose colour equals the lit background (beat 0: red over beat 15's red)
is preceded by a 15 ms black gap, so every beat is a visible change. The LED
state is a pure function of the Link clock (`beatPadVelocity` in
`src/control/apc_leds.h`): it depends on the Link beat and the tempo only,
never on the peer count or on a take. `tools/loop-quantization-sim/led-flash-schedule.js`
models the gap and asserts all 16 beats visible. `test/led-beat-pad` (a host check in CI) drives the real `ApcLeds` on a simulated clock through a
join and a leave, and dumps every note-15 message.
The metronome runs whenever the Link object exists and its tempo is above 1
(`beatPadClockFrom` in `src/control/midi.cpp`), with or without peers and with
or without a take, so a join or a leave never stops it. The other three pads of
that row stay dark unless the shuffle display is active.

## The knob row

The knob row is one shared set of 8 CCs — {48, 49, 50, 51, 54, 55, 57, 53},
with CC53 double-duty as Formant on the Dub page (off at the centre and one
step beside it, ADR-161) — whose target table depends
on which station is selected — **DUB**, **BUILD** or **CLOUD**
(above) — or the synth's dials once SHIFT plus CLOUD has handed
them to the synth.
Selecting a station only changes what the knobs reach; it never changes the sound.

## Config-file remapping (unchanged mechanism)

Every control still ultimately binds through `/etc/aloop-controls.conf` (see
`config/controls.conf` for the format): a plain `<midi> <target>` line per
binding, parsed by the MIDI thread and written into the name-keyed
`ParamStore`, which the audio thread reads by name into the matching Faust
control zone. Nothing is hardcoded — the map is the single source of truth for
which physical control reaches which target, and re-mapping needs no
recompile. What has changed since this file's original scope is the *behavior*
layered on top of individual pads (the gestures documented above) — the
underlying binding mechanism is untouched.

## AUTOMATION: volume effects on a loop, an input or the live input

AUTOMATION is pad 7 (bottom right). Eight dials, each one effect from nothing to full: PUMP, GATE, OFFBEAT, GALLOP, TREMOLO, SHORTEN, SWELL, DROPS. They multiply and never make a sound louder than it is. The APC Key 25 has no dial 7, so there its fifth knob is SWELL as long as the eight are in hand.

| hands | the eight dials work on |
| --- | --- |
| AUTOMATION held, then one or more loop pads held | those loops. The pads press nothing: no mute, no arm, no erase. A pad stays meant until it is let go, also when AUTOMATION is let go first |
| AUTOMATION held, then an input pad (14, 22) held | that input alone |
| AUTOMATION tapped | the live input, until the next tap takes the effects off. The pad is green meanwhile |
| AUTOMATION held for 0.6 s or more, or used | nothing is switched on release |

- A turn repeats with the loop, over exactly its length, from where the hand began. After the hand rests, its last value holds until that place comes round. The live input and the inputs follow the newest playing loop; with no loop a turn only sets.
- With SHIFT held a turn sets the whole loop to one value and takes that dial's move away. Press SHIFT after the pads. SHIFT + PLAY brings the move back. QUANT held does the same as SHIFT.
- A take made under live effects is recorded without them and gets the same effects and moves as its own, at the same places. What was turned on an input's pad alone is not passed on.
- CLEAR ALL, erasing a loop, undo and a saved performance carry what a loop has. After a crash it comes back with the loops. The live input's own is not kept.

## Bluetooth keyboards (Raspberry Pi boards)

A Bluetooth MIDI (BLE-MIDI) keyboard plays like a USB one, through the same profile. **Any other Bluetooth MIDI keyboard works at once too:** its keys, both wheels and the pedal play, and nothing else on it does anything, so no knob or button can touch a loop by surprise. Give its other controls a job on the portal page under Map (each keyboard keeps its own). The Orange Pi Prime has no Bluetooth support. Design: ADR-152.

**The radio pad** is the AUTOMATION pad (note 7, bottom right) with SHIFT held first. Without SHIFT the pad is only AUTOMATION, however long it is held.

| SHIFT and hold | light | does |
| --- | --- | --- |
| 1 s | green | wakes Wi-Fi |
| 3 s | blinking yellow | pairs: looks for a keyboard for up to 30 s and takes the strongest one |
| press while it blinks yellow | | cancels |

Any other press during the hold cancels it. Green for 3 s: paired. Red for 3 s: nothing found, or refused. Afterwards the keyboard reconnects by itself, also after a restart (a Pi that boots from the network with no SD card or USB stick forgets it at a reboot); up to eight are remembered and four play at once. A keyboard that drops out lets go of every key it held. A remembered keyboard must prove itself with its saved key; one that has lost it (a factory reset) is tried only once a minute after three refusals, until it is paired again with the 3 s hold.

**Passkey.** An SMK-37 on its factory firmware is tried with 123456; on SMK-dee, SMK37 OPEN and SMKSYNTH no passkey is expected. If that is wrong, or another keyboard wants a passkey, the grid becomes a phone keypad for 90 s: type six digits, and the bottom row counts them in green. The AUTOMATION pad cancels. The portal page takes the same six digits.

```
row 5     1  2  3        (notes 34 35 36)
row 4     4  5  6        (notes 26 27 28)
row 3     7  8  9        (notes 18 19 20)
row 2        0           (note 11)
row 1  progress          AUTOMATION pad: cancel
```

**A keyboard that does not say it sends MIDI** is never taken by itself. On the portal page press Pair a keyboard: such devices appear by name after a few seconds (up to twelve). Choose yours.

**A browser asking to pair with the portal** makes the AUTOMATION pad blink green. Hold that pad alone for three seconds, until it stops blinking and stays green, then let go: that approves it. So does **Forgot it** on the Access page, which sets the password to mc420 again; only a hand on the device counts there. On a keyboard without pads, hold the three keys the page shows together for three seconds, then let go. Playing never approves and nothing you play is taken away: a tap or a short hold of the pad does what it always does, and any other press, dial turn or SHIFT during the hold calls it off. A browser whose requests nobody approves has to wait longer before each new one, from 10 s up to 10 minutes.

**In the portal, Clear all, Load, Delete and Record keys need a half-second hold**: the button fills, and letting go early cancels. Record keys records from the press and replaces the old sample only once the button has filled. The controller's own buttons act as before.

Settings in `/etc/aloop.conf`: `ble_midi = off` switches it off, `ble_midi_dejitter = off` plays notes as they arrive, `ble_midi_interval_ms` (7.5) is the shortest interval asked for, `keyboard_follows_our_clock = on` sends our clock to an SMK-dee keyboard (off by default: following can overwrite the tempo saved in its project, see [SMK-37-OTHER-FIRMWARES.md](SMK-37-OTHER-FIRMWARES.md)). Status: `ble_midi`.

## Tap tempo and KO start/stop

Two actions that the APC grid has no pad for; the SMK-37 profile has them ([SMK-37-OTHER-FIRMWARES.md](SMK-37-OTHER-FIRMWARES.md)), and the portal can assign notes 88 and 87 to any pad (ADR-153).

- **Tap tempo (88):** from the fourth steady tap the session tempo follows the taps, 40 to 240 BPM. It does nothing while a loop exists or records, because the first loop owns the tempo. The first loop recorded after tapping is read as beats near the tapped tempo instead of near 120.
- **KO start/stop (87):** every device that receives MIDI clock stops at the next clock pulse, and starts from the top on the next bar at the next press. At power-on they have the clock and stand still; the first loop starts them at the press that ends its take (ADR-168). With no such device plugged in the pad does nothing. The clock keeps running in between. Link and the loops are not touched.

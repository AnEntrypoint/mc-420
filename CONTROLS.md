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
- **Long-hold erases** a looper's content and, if it was the last looper still
  holding content, resets the shared master phrase length so the next
  recording re-establishes it from scratch.
- **CLEAR_ALL** zeroes every looper's `play` and `rec` in one gesture.
- Real APC Key25 hardware re-sends note-on for an already-held pad; a press
  guard treats the repeat as a no-op so it can't reset a hold timer or
  re-trigger ARM/FINISH mid-recording.
- **Every loop lands on a power-of-two length.** When a recording stops, its
  length goes to the nearest value in 0.25, 0.5, 1, 2, 4, 8, 16, 32 and 64
  beats (a 16th up to 16 bars) of the first loop's tempo, measured from live
  `writeIdx` telemetry, never wall-clock time. A take nearer a longer value
  keeps recording to it; nearer a shorter value it is cut back; an exact tie
  takes the shorter value. Playback carries on without any shift. The first
  loop is never cut: it sets the tempo, and its beat count is the power of two
  (1 to 64 beats) that puts the tempo nearest 120 BPM.

## Quant pad 6: exponent list or accept all beats

Pad 6 sits in the bottom row directly under the input pads 14 and 22. It
lights **green** while the default exponent list above is active, and
**yellow** while **accept all beats** is active. Accept all beats is the older
rule: the first loop takes any beat count from 1 to 128 (so 3, 5, 6 and 7 beat
phrases are possible) and later loops fold to halves and quarters of that
phrase. Each press toggles the mode. The mode is written to
`/run/aloop/quant_mode`, so it survives a service restart and CLEAR_ALL; a
reboot returns to the exponent list. Telemetry reports `quant_all_beats`.

## Input pads 14 and 22: processed-and-looped or passthrough-only

Pads 14 (input 1, the beeper) and 22 (input 2) sit immediately left of the beat pads, beside the metronome at 15. Each press toggles that input between:

- **processed and looped** (recordable): the input goes through the input effects and into the take;
- **passthrough-only**: the input is unprocessed, not recorded, and monitored to master and cue.

The mode is written to `/run/aloop/input_modes`, so it survives a service restart. At boot it comes from `[inputs]` `input1_mode` and `input2_mode` in `/etc/aloop.conf`, so it survives a reboot. CLEAR_ALL keeps the current mode. Telemetry reports `input_recordable` and `fx_bank`.

## Cue and master outputs

The **cue** output (the artist) always plays every input: effected inputs and passthrough inputs, whatever shift-sus is. The **master** output (the audience) is gated by shift-sus, the sustain latch set with SHIFT+sustain: with it off the audience hears nothing from the performance, and with it on master carries the effected and passthrough inputs. Pads 14 and 22 only choose effected or passthrough per input and never change either gate. Clips and loops record from the record tap, which is not gated, so they still record while master is silent.

## Verified final rig state

Shift-sus (SHIFT+sustain) gates **only** the audience/master output. It does not gate cue, record taps, clips or loops. The cue output (the artist) always plays every input: effected inputs and passthrough inputs. With shift-sus off the master output is silent; with it on master carries the effected and passthrough inputs.

Pads 14 and 22 set each channel to effected/loopable (`recordable`) or passthrough-only. They never change the output gates. The record tap depends only on the per-channel mode, not on shift-sus.

Boot defaults are: latch on, input 1 passthrough, input 2 processed-looped, FX bank Dub. The AIR192 USB/Direct knob is already fully USB (there is no ALSA control for this knob). Latch-off clipping on Focusrite channel 2 comes from the high mic/beeper gain used for the timing test, not a hardware direct-monitor loop. `focusrite-input2-guard.service` (Line In 2 Pad on, Air off, Level Line, with its udev rule) is the mitigation, and lowering the mic gain after the test removes the condition. The Focusrite input-2 guard re-applies `Line In 2 Pad = cap`, `Line In 2 Air = off`, `Line In 2 Level = Line` at boot and on Focusrite USB re-enumeration.

Measured on the final tree with the local Pi ticker: first-loop arm offset mean -0.65 ms, stdev 1.81 ms over five bar-aligned trials; computed audio path 256 frames / 5.333 ms from 48 kHz, 64-frame block and a 2-period playback buffer; measured ALSA round trip 3.371-3.619 ms. Numeric evidence: archive#final-rig-timing.

## MPK Mini mk3 profile

When the first rawmidi card with USB id `09e8:0049` opens, `src/control/controller_profile.h` rewrites each incoming message to the APC message the existing handlers already take, and drops anything unmapped. The APC (`09e8:0027`) is untouched. The table is data (`kMpkMiniMk3Rows`); every number below is the table's value, **assumed from the public factory preset and not yet captured from a real unit** (see docs/PENDING_VALIDATION.md).

| MPK control | Message assumed | Becomes |
| --- | --- | --- |
| 25 keys, any octave | note on/off, channel 1, notes 0-127 | keybed notes on the APC keybed channel (the MPK's own octave buttons shift the range) |
| Pads, bank A 1-8 | channel 10 notes 37 36 42 82 40 38 46 44 | looper pads 0-7 |
| Pads, bank B 1-8 | channel 10 notes 48 47 45 43 49 55 51 53 | Dub FX, Guitar FX, LofiFx, SHIFT, stop all, clear all, live engage, quant mode (pad 6) |
| Knobs K1-K8 | CC 70-77, any channel | the eight FX knob CCs (48 49 50 51 54 55 57 53) |
| Joystick X | pitch bend | absolute pitch (CC 52) |
| Joystick Y | CC 1 | mod wheel |
| Sustain | CC 64 | sustain pedal |

Pad LEDs are not driven. Loopers 8-19 are reachable only on the APC. Program Change pad mode and the Arp, Tap Tempo, Note Repeat, Full Level and 16 Level buttons are not mapped.

## Operator checks before a set

- `node tools/stage-readiness/check-stage.mjs --askpass <script that prints the Pi password>` reads Pi telemetry, the ESP status (including the sidechain pot, `pot0`), the Focusrite input-2 guard and a 10 s capture of Focusrite channel 2, then prints one `STAGE_READY PASS|FAIL` line for the clock and audio, and a `WARN` line when clip storage is not a real block-backed USB drive. `--self-test` shows it failing on a known-bad latch value without touching the rig.
- `node tools/press-latency/press-latency.js --run --record-note 2` presses the looper 0 record pad over MIDI and measures press to beep on Focusrite channel 2. Its numbers are quantisation to the next beat, not device latency (archive#final-rig-timing).

## Guitar-FX held: sidechain-source toggle

While the Guitar-FX pad is held, a looper-pad press is redirected entirely — it
toggles that looper as a sidechain-pump source instead of touching its
ARM/FINISH state. The designation auto-clears when that looper's content is
wiped.

## The LofiFx / granulator pad

This pad (note 69) always switches the active knob bank to LofiFx and always
fires instantly on the press edge. A tap flips a *latched* granulator state the
instant the pad goes down. This turns the grain engine into a persistent,
backgrounded texture layered under everything else; a second tap flips it back
off. The latch survives release regardless of how long the press turns out to
last. SHIFT plus this pad is unassigned.

The knob bank latches on LofiFx permanently on press, matching Dub/Guitar (no
revert-on-release). LED feedback on the pad itself: solid green while the
granulator is latched on in the background, off otherwise.

### Granulator: named patches, blended, never raw sliders

Knob slots 1–4 are the blend weight of one of
4 fixed named grain patches — **Glass, Cloud, Chop, Shatter** — each a full
point in grain-size/density/pitch-spray/position-jitter/scan-rate/reverse-probability/envelope-shape/live-source space
representing a distinct musical character. The eighth dimension, **live
source**, is how much of the grain stream is drawn from a continuously
refreshed ring of the live signal rather than from the key's own captured
buffer — so the granulator makes sound the instant it is latched on, with
nothing recorded yet, and the captured material still layers in as it
accumulates. The surface uses a convex-combination discipline: turning up multiple patch dials together produces a
coherent blend, never independent raw parameters fighting each other, and all
weights at zero falls back to the first named patch (Glass) rather than dividing by zero. Turning the scan-rate
dial (slot 5) fully counter-clockwise freezes the granulator: the live-source
ring stops being written and every grain is drawn from the held 2.7-second
snapshot, so the cloud holds a static spectrum (measured spectral correlation
first-half vs second-half 0.986 vs 0.784 unfrozen, centroid shift 6 Hz vs
291 Hz). Freeze is a gesture, not one of the four named patches, and it works
on every patch; turning the dial back up releases it.

The spray dial (slot 7) carries three bands, bottom to top:

- **bottom half** — continuous random pitch spray, 0 to 1200 cents. This is
  what shipped before; the lower half is unchanged.
- **middle three eighths** — deterministic **grain transposition** in integer
  semitones, −12 to +12, unison at the band centre (~1.9 MIDI steps per
  semitone). Measured on Glass at 4 voices, N=64, 5 s, piano C4 through the
  live ring: spectral centroid 450.5 Hz at −2400 cents rising monotonically
  through 753.7 / 1414.5 (unison) / 2742.7 to 5185.0 Hz at +2400 — an 11.5x
  span — at 17.652 / 17.786 / 17.504 / 17.515 / 17.252 µs per block, i.e. flat
  within noise, because transposition is one float add inside a `pow` that
  already runs per grain spawn (~0.037 spawns/block).
- **top eighth** — the four interval sets (Octaves / Fifths / Minor Triad /
  Minor Pentatonic), all still reachable, now at 4 MIDI steps each instead of
  16.

**Tape is a dial position, not a patch row:** patch Cloud with the spray dial
at −12 semitones. Measured: centroid 1794.2 → 1204.4 Hz, sub-500 Hz band
energy 0.607 → 0.913, 10.182 → 10.435 µs/block. A fifth named "Tape" row was
measured and rejected — eight swept candidate points (grain 180–400 ms, rate
4–10 Hz, spray 0–14 c, jitter 0–25 ms, scan 0.25–0.50, env 0–0.20, live mix
0.35–0.55) all land at centroid 1440.2–1561.9 Hz and flux 0.0874–0.0967,
inside the shipped four's measured 1308.7–1794.2 Hz (and inside the earlier
session's 1079.5–1868.8 Hz / 0.0930–0.3348 on the same harness). The
granulator has no filter, so grain size and rate move the centroid by only about ±20%; no patch row can be *warm*. A
second LofiFx patch page was rejected for the same reason — it buys only
transposition, and a hidden mode collides with ADR-023's press-edge latch
toggle.

Real key velocity
scales overall voice loudness for both instruments, and (for granular voices
only) grain spawn density, so a harder key press plays louder — and for the
granulator, spawns a denser, brighter grain cloud.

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
models the gap and asserts all 16 beats visible. `test/led-beat-pad` (CI
`test-led-beat-pad`) drives the real `ApcLeds` on a simulated clock through a
join and a leave, and dumps every note-15 message.
The metronome runs whenever the Link object exists and its tempo is above 1
(`beatPadClockFrom` in `src/control/midi.cpp`), with or without peers and with
or without a take, so a join or a leave never stops it. The other three pads of
that row stay dark unless the shuffle or gate-mode displays are active.

## 3-bank FX knob surface

The knob row is one shared set of 8 CCs — {48, 49, 50, 51, 54, 55, 57, 53},
with CC53 double-duty as Formant on the Dub page — whose target table depends
on which bank is active — **Dub**, **Guitar**, or **LofiFx**
(granulator, above).
A bank-select press only flips which target table the next knob CC reaches
and starts a brief LED flash; it never re-pushes state to the DSP.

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

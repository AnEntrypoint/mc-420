# Command surface

How a control reaches the engine. What the player does and sees is in docs/CONTROLS.md.

## Loop commands

| Action | Path |
|---|---|
| record, finish, erase one looper | a `LooperCommand` from the control thread, applied by `LooperDesk` on the audio thread, at most one per looper per block, in order (ADR-114). Recording replaces the loop; there is no overdub. |
| clear all | a `LooperCommand` that wipes all 20 loopers |
| play, pause | `looper<i>/play` |
| stop all | note 81 on channel 1, `ApcGrid::onStopImmediate`: finishes open takes, clears every `looper<i>/play` and stops the pattern |
| half and double speed | `cmd/halfspeed` and `cmd/doublespeed`, held (notes 70 and 71); a take keeps the punch held at its stop press (ADR-102) |
| loop length | the quant list (ADR-037), at most 59.995 s (ADR-170) |

looper's mark point (set or clear a loop start, jump to it) is not there.

`config/controls.conf` binds four controls: `note81 cmd/stopall`, `note70 cmd/halfspeed`, `note71 cmd/doublespeed`, `cc56 fx/lpslope`. The grid takes note 81 on channel 1 itself; `cmd/stopall` from another control only silences the loops while it is held. The rest of the pad and knob decoding is C++.

## APC Key25 controls (the exact mapping — src/control/midi.cpp)
- CC48/49/50/51/54/55/57/53 → the eight fx knobs (see the bank tables
  below); all normalized `data2/127`.
- CC53 → formant depth on the DUB page (`ApcGrid::applyFormantDial`), without a hole around the centre (ADR-161).
- CC52 / keybed / mod-wheel → live pitch semitones
- notes 82–86 → microrepeat divisors {1,2,4,8,16}
- notes 70/71 → global speed-scrub (varispeed)
- SHIFT (note 0x62/98, channel 0 only) → held state driving the
  loop-fold/monitor routing: while held, the running loops are folded INTO the
  effect input (`fx/monitorfold`) with the dry loop contribution complementarily suppressed, so the
  loops are heard once, through the effects — `ApcGrid::onShiftPress/Release`,
  `AudioThread::Telemetry::monitorMode`. Drum-record-mode IS ported: holding
  note 66 (`ApcGrid::onSamplerBtn66Press`) sets `m_drumRecordMode`, and each
  keybed key press records into that key's drum slot (`EV_REC_START` with the
  key index); releasing note 66 sends `EV_REC_STOP`. See `docs/manual.html`.
- the 8×5 grid → track/clip select + state display
- LIVE (64) held → the sound shelf (`ApcGrid::pressesTheShelf`): notes 2 to 5 the shelf, 39, 31, 23, 15 the family, the
  sixteen pads above the sound, the lit one again its next shape. Places are in `src/dsp/sound_places.h`, shapes and good
  ranges in `src/dsp/sweet_spots.h`, both written by `tools/sweet-spots`.
- QUANT (6) held with loop or arrangement pads → `Landing` (`src/control/landing.h`): one `applyMask` 7 ms before the next
  bar, or the drop.
- BUILD (68) held with notes 23, 31 or 39 → a build of 4, 8 or 16 bars: `RideClock` counts on Link's beats and sends
  `build/ride` (a serial number and the beats left) to `BuildRide` (`src/dsp/build_ride.h`), which counts samples from there
  and opens on the beat itself. `cmd/bars_to_the_drop` tells the screens.

## Stations: DUB, BUILD, CLOUD (src/control/apc_grid.h/.cpp, midi.cpp)
What the player sees is in docs/CONTROLS.md, "Stations"; the reasons are in ADR-166. The wiring:

- **DUB** = note 67, **BUILD** = 68, **CLOUD** = 69, channel 0, read off a real APC Key25. `onDubFxPress`, `onBuildPress`/`onBuildRelease` and `onCloudPress`/`onCloudRelease` select the station; values are never sent again on selection.
- CC48/49/50/51/54/55/57/53 reach `ApcGrid::onFxKnobCC` ahead of `config/controls.conf`, which binds none of them. The names of all dials are in `dial_names.h`, one row per page.
- A page is a `SoundBank`: DUB 0, DUB's second layer 1, BUILD 2, the sampler's envelopes 3, CLOUD 4, the synth 5 and 6, the pattern dials 7, BUILD held 8, CLOUD held 9.

| CC | DUB | BUILD | CLOUD | BUILD held | CLOUD held |
|---|---|---|---|---|---|
| 48 | `fx/reverb` (scale 2.0) | `build/reverb` | `fx/reverb` (scale 2.0) | `build/tail` | |
| 49 | `fx/delay` | `build/roll` | `cloud/blend` | `build/rise` | `cloud/feed` |
| 50 | `fx/time` | `build/time` | `cloud/time` | `build/gaterate` | `cloud/density` |
| 51 | `fx/hp` | `fx/hp` | `fx/hp` | `build/noise` | grain sets on the keys |
| 54 | `fx/lpres` | `fx/lpres` | `fx/lpres` | `build/tone` | `cloud/scatter` |
| 55 | `fx/lp` | `fx/lp` | `fx/lp` | `build/drive` | `cloud/reverse` |
| 57 | `fx/pitch` | `build/gate` | `cloud/pitch` | `build/gateshape` | `cloud/spray` |
| 53 | formant | `build/pump` | `cloud/shimmer` | `build/pumpshape` | `cloud/scale` |

`fx/*` are slots of the parameter store. `fx/pitch` holds whole semitones from -12 to 12, 0 in the middle of its dial; the others hold the dial's place. `build/*` and `cloud/*` are cells of `BuildStation` and `CloudStation` (`src/dsp/build_station.h`, `cloud_station.h`), bound into the LV2 control lookup by `bindInternalControl`. All stations run at once; selecting one only changes what the knobs reach. A dial that is the same on two stations is one dial: `dialHome` sends the three filter dials of BUILD and CLOUD, and CLOUD's reverb, to DUB, so there is one parameter, one value and one recorded lane.

BUILD works on the finished mix, after the loops, the live path and the passthrough inputs are summed, so nothing of it is recorded into a loop. CLOUD adds its sound to the live path before the DUB chain, so it passes the DUB effects and is recorded; it listens to the live path and the loops, never to itself.

**Sidechain.** With BUILD held, a looper pad toggles that looper's `fx/looper<N>/sidechainsrc`. Several loops may be sources at once, and the choice stays after release. The audio thread takes the loudest source's level (`g_telem.looperLevel`) as the envelope, and the loop engine lowers every loop that is no source by it. Erasing a loop clears its choice.

## Link

The first loop sets the session's tempo and phase; later loops land on its grid. Start and stop are never shared. The rules are in AGENTS.md, "Loop timing invariant".

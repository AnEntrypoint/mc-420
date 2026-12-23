# aloop architecture

How aloop is put together now. Why each part is so is in [`DECISIONS.md`](DECISIONS.md); the rules for changing it are in `AGENTS.md`.

## Cores

On a four-core board (`kernel/cmdline.txt`, `kernel/rt-tune.sh`, ADR-120):

| Core | Work |
|------|------|
| 0 | Wi-Fi, Ethernet and SD interrupts, the browser portal |
| 1 | the audio thread, `SCHED_FIFO` 95, isolated |
| 2 | control: main loop, MIDI, Link, telemetry; USB host interrupt threads at `SCHED_FIFO` 90 |
| 3 | the synth's worker (ADR-078), isolated; idle once the synth renders inline (ADR-128) |

Boards with fewer cores get a layout from `src/main.cpp` at start. The Pi 4's xHCI interrupt refuses to move and stays on core 0 (ADR-120).

## The audio thread

One thread runs the whole chain, one block of 64 frames at a time, without locks, allocation or waiting on another thread. In order:

1. `Sampler` (drums, keys, granulator) and `SurgeSynth` add to the live input.
2. `CloudStation` adds its sound, then the user's LV2 bundles from `/effects/user` run.
3. `LoopEngine` (`loop_engine.cpp`): 20 loopers on the shared sample pool (ADR-040).
4. `PreStage` (`pre_stage.h`): pitch shift, pitch lock with six voices, the lead pitch tracker.
5. The DUB chain: `Swirl` (`swirl.h`, phaser or flanger), `DubSpace` (`dub_space.h`, delay and reverb) and `PostStage` (`post_stage.h`); each rests at almost no cost.
6. `BuildStation` and then `MixPunch` (`mix_punch.h`: one filter, low cut, sweep, tape stop) on the finished mix, then the soft knee on master and cue.

The `.dsp` files in `dsp/` are references the C++ is compared with in CI; none is linked into aloop (ADR-127).

Controls reach the audio thread through `ParamStore` (atomic slots looked up before the first block) and through queues: `LooperDesk` applies looper commands in order, at most one per looper per block (ADR-114).

## LV2, in process

Bundles are loaded by directory on a background thread and join the chain when ready (ADR-048). They run inside the audio callback: a graph host such as JACK or PipeWire would add a period (ADR-002). A plugin that crashes or overruns is switched off and the rest plays on. A new user bundle needs a restart of aloop.

## Sound cards

The route is a `capture|playback` pair chosen from the cards present (ADR-123): duplex, split over two cards, playback only or capture only. On boards with a gadget port (Pi 4, CM4, Zero 2 W) a UAC2 gadget mirrors the master while a host listens (ADR-143). How deep the playback runs is ADR-099 and, on a two-period ring, ADR-100 and ADR-155.

## Link

The official library, on the control thread, which alone commits the session state (ADR-145). The audio thread reads a sequence-locked snapshot. The session follows our loops, never the other way round (ADR-041, ADR-091). Start and stop are never shared.

## Wi-Fi

`src/net/autoap.sh` joins any visible `ticker` network and hosts it when it sees none; the MAC order sets who waits longest before hosting (ADR-064, ADR-065). aloop and `../esp-idf-link` share the SSID, address, channel and quantum: change both sides together. `net-idle` turns the radio off when nothing uses it (ADR-118, ADR-151). Acceptance of a two-device session is in `AGENTS.md`.

## Beside aloop

- `aloop-portal` (ADR-151): the browser pages, a process of its own that talks to aloop over a datagram socket.
- `supervise-daemon` and the hardware watchdog bring a dead or hung aloop back with its loops (ADR-116, ADR-150).

## Boot

Alpine runs from RAM out of a prebuilt read-only root (ADR-148). The order is in [`BOOT.md`](BOOT.md) and [`BOOT-TIME.md`](BOOT-TIME.md).

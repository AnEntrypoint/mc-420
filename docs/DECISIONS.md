# Decision log (ADRs)

A record of every non-obvious decision, with the rationale and the
**witnessed evidence** behind it — so insight is never lost as the build
progresses. New decisions append to the bottom. Each entry:

```
## ADR-NNN — <title>   (<date>, <phase/context>)
Decision: <what was decided>
Why: <the reasoning>
Evidence: <the witnessed fact — a file:line, a measurement, a doc reference>
Alternatives rejected: <what else was considered and why not>
Revisit if: <the condition that would reopen this>
```

The first block of ADRs is seeded from the feasibility study, which left the tree
when the migration was done (`git show d6ec45bd:docs/FEASIBILITY.md`); everything after
is decided during the build. An entry that no longer holds, in whole or in part, says so
in its first line and names what replaced it.

---

## ADR-001 — Target Alpine Linux + PREEMPT_RT on Raspberry Pi 4

**Partly replaced by ADR-043 and ADR-121:** five boards have an image (Pi 3, Pi 4, Pi 5, Zero 2 W, Orange Pi Prime), each with a pinned PREEMPT_RT kernel. Alpine stands.

Decision: Migrate the bare-metal Circle looper to Alpine Linux with a PREEMPT_RT kernel, on Pi 4.
Why: Linux gives a filesystem + dynamic linker (needed for hot-swappable LV2 effects) and a tested WiFi/USB stack; PREEMPT_RT keeps worst-case scheduling jitter in the tens of microseconds so 64-sample blocks survive; Alpine's diskless/RAM appliance mode gives near-bare-metal determinism.
Evidence: `FEASIBILITY.md` — the whole study; the four goals are impossible on bare metal (no filesystem/linker) but feasible on Pi 4 Linux.
Alternatives rejected: staying bare-metal (blocks hot-swap + carries the hand-rolled-driver maintenance); a full desktop distro (more background jitter than Alpine).
Revisit if: the project moves to Pi 5 (see ADR-006).

## ADR-002 — Effects are LV2 plugins hosted IN-PROCESS, never a JACK/PipeWire graph
Decision: `dlopen` the LV2 bundles and call `run()` inside aloop's own audio callback; do not use a graph host.
Why: A graph host schedules clients across period boundaries, adding one full audio period (~1.333 ms) of latency per hop — violating the no-added-latency goal. In-process calling adds zero latency.
Evidence: witnessed latency arithmetic (`FEASIBILITY.md`, Requirement 3): serial-in-process = 0 ms added; fork-join parallel = 0 ms; JACK graph = +1 period. Combined chain ~0.9 ms fits one 1.333 ms block.
Alternatives rejected: JACK2/PipeWire multi-client graph (adds a period); LV2 as just a static-linked struct with no swap (loses the moddability point).
Revisit if: the chain becomes CPU-bound beyond what fork-join across Core 1+3 can cover.

## ADR-003 — Reuse the dubfx verified Faust chain as the home-FX LV2

**Replaced by ADR-127:** the pre and post stages are C++. Delay and reverb are C++ too (ADR-173); only the player's own effects are LV2.

Decision: Package the dubfx Faust chain (pitch/delay/reverb/microrepeat/filters) with `faust2lv2` as the fixed home effects bundle; do not re-derive the effects.
Why: dubfx already reproduced looper's effects and A/B-verified them sample-for-sample against the real C++. That work is done and witnessed; reusing it is correct and saves rebuilding.
Evidence: dubfx `README.md` (10-preset A/B matrix, all pass); `faust2lv2` codegen witnessed producing a 69 KB LV2 architecture with LV2_Descriptor refs.
Alternatives rejected: rewriting the effects natively (wasteful; loses the A/B guarantee).
Revisit if: never — this is a strict reuse.

## ADR-004 — Live pitch = EngineSoladSnac (soladSnac), no signalsmith/RubberBand runtime dep

**Partly replaced by ADR-127:** the engine stands, but `PreStage` calls it directly, not through a Faust `ffunction`.

Decision: The live pitch stage links `EngineSoladSnac` (`soladSnacOctaver.h` + `grainFormant.h`) exactly as dubfx did via `ffunction`.
Why: looper's live pitch path uses ONLY EngineSoladSnac; the signalsmith/yinPsola/sincFormant engines are dead code removed from the wrapper. Matching looper means using soladSnac.
Evidence: `../looper/patches/RubberBandWrapper.h:10-17` — "ONLY EngineSoladSnac is in the live pitch path. The former embedded signalsmith / yinPsola / sincFormant engines were dead members."
Alternatives rejected: using signalsmith/RubberBand (not what looper ships; would change the sound).
Revisit if: looper's live pitch engine changes.

## ADR-005 — Ableton Link via the official library, over UDP
Decision: Delete the hand-rolled raw-Ethernet Link clone; use github.com/Ableton/link over ordinary UDP multicast 224.76.78.75:20808.
Why: The bare-metal clone existed only because there was no IP stack. Linux has one, so the maintained library is correct, RT-safe, and interoperable. It maps onto the same lock-free snapshot handoff the looper already used.
Evidence: `FEASIBILITY.md` R1; looper's clone (`abletonLink.cpp`, 938 lines) is pure overhead on Linux; Ableton Link's `captureAudioSessionState` is RT-safe.
Alternatives rejected: porting the raw clone (maintenance burden, no benefit).
Revisit if: never (the library is the standard).

## ADR-006 — Pi 4 only; Pi 5 reopens the no-glitch guarantee

**Replaced by ADR-043 and ADR-121:** the Pi 5 has its own image and kernel. Where interrupts run is ADR-120.

Decision: Target Pi 4. Treat Pi 5 as out of the current guarantee.
Why: The no-glitch guarantee depends on steering WiFi/network IRQs off the audio core. Pi 4 allows this; Pi 5's RP1 I/O controller has `PF_NO_SETAFFINITY` on force-threaded IRQ handlers, so those IRQs cannot always be moved.
Evidence: `FEASIBILITY.md` Pi-4-vs-Pi-5 caveat; raspberrypi/linux#7301.
Alternatives rejected: targeting Pi 5 now (risks R1's no-glitch claim without a mitigation).
Revisit if: the project must run on Pi 5 — then investigate RP1 IRQ handling / a mitigation before promising no-glitch.

## ADR-007 — WiFi = autoAP mode-switching (STA-or-AP), not simultaneous AP+STA

**Partly replaced by ADR-064:** a device joins any visible `ticker` host and hosts only when it sees none. One radio still does one or the other, never both.

Decision: Try station mode; host an AP only when no known network is available; switch back when one returns.
Why: The requirement is "AP when external unavailable" = mode-switching, a solved pattern. Simultaneous single-radio AP+STA is flaky on the Pi (`nl80211: Could not configure driver mode`).
Evidence: `FEASIBILITY.md` R4; looper already implements join-first-then-fallback-to-AP (`kernel.cpp:85-169`); the autoAP project.
Alternatives rejected: simultaneous AP+STA on one radio (flaky). If ever truly needed → USB WiFi dongle for a second radio (documented, not built).
Revisit if: a use case genuinely needs the Pi on home WiFi AND hosting a Link AP at the same time.

## ADR-008 — USB audio via kernel f_uac2 configfs gadget
Decision: Replace looper's hand-rolled UAC2 gadget (`dwusbgadget.cpp`) with the Linux `f_uac2` configfs gadget on dwc2.
Why: The kernel lays out isochronous USB packets correctly by construction, deleting the entire class of microframe-corruption bugs looper had to fix by hand. It is the hardest port but removes the most maintenance.
Evidence: `FEASIBILITY.md` USB section; looper's buzz/crackle history all traced to the hand-rolled decode.
Alternatives rejected: porting the hand-rolled gadget (carries the bugs forward).
Revisit if: f_uac2 cannot hit the latency target on-hardware (then measure and tune, don't revert).

## ADR-009 — Hardware-dependent verification is honestly marked, never faked
Decision: Rows that need a real Pi 4 to *measure* (RT jitter via cyclictest, f_uac2 round-trip latency, on-air Link no-glitch, AP multicast) are marked `blockedBy: [external, no-Pi4-in-session]` with the exact on-hardware test documented — never resolved as done from a dev host.
Why: A measurement claim without the measurement is false completion. The build (code/config/CI/docs) is fully reachable now; only on-device numbers are external.
Evidence: gm false-completion rule; these rows cannot be witnessed without hardware.
Alternatives rejected: asserting the numbers from analysis (dishonest).
Revisit if: a Pi 4 becomes available in-session — then run the documented tests and resolve with real output.

## ADR-010 — Loop engine is a Faust rwtable ring with independent read/write heads (TRUE varispeed); mark-point playhead remains rejected

**Replaced by ADR-040:** the loopers run in C++. `dsp/loop.dsp` is the parity reference.

Decision (superseded from the original `de.fdelay` design, see history below): each of the 20 loopers is now a `rwtable`-based ring (`dsp/loop.dsp`'s `oneLooper`) with a monotonic WRITE index (reset at ARM, counts up freely during recording, bounded by `MAXLEN`) and a genuinely INDEPENDENT fractional READ accumulator (`readPos ~ _`, advancing by `effSpeed` samples-per-sample, linearly interpolated between two `rwtable` reads) — this is what makes real tape-style pitch+duration varispeed possible (the manual half/double-speed buttons and Ableton Link tempo tracking both drive `effSpeed`). `wrapLen` (the loop-length modulus shared by both read and write) latches from the write index's own value at the FINISH edge (recording stop), not from any externally-supplied length at ARM — this avoids a cross-thread race with the native shell's post-hoc length computation. A SEPARATE buffer+playhead design with an ADDRESSABLE read head (for the hardware's mark-point commands, not for varispeed) was attempted and rejected — see Evidence.
Why: The original `de.fdelay` delay-ring design could only vary LOOP LENGTH (which changed duration but not pitch) — it had no independent read/write heads, so it could not do real varispeed. The rwtable redesign (this session) replaces it specifically to enable genuine pitch-changing playback, matching `../looper`'s actual `m_playPos`/`m_playRate` mechanism. The READ side only ever READS the table (two arbitrary-index lookups, floor/ceil for interpolation) and never writes back near where it read — this is NOT the same read-modify-write class that blocked the earlier addressable-mark-point playhead attempt (which needed to read a value and write the SAME read-back value into the SAME cell, to let a loop survive un-rewritten while not recording).
Evidence: rwtable-based TRUE varispeed compiled clean via CI (Faust `-lang cpp` codegen, e.g. run 29451659654) and is deployed + live-verified on hardware this session (status.json: `xruns:0`, `eff_speed` present and tracking manual/Link speed). Two real Faust compile failures were hit and fixed DURING this redesign, both genuine mutual-recursion issues (not the RMW class): `endless evaluation cycle of 19 steps` when `wrapLen`'s finish-latch and `writeIdx`'s idle branch referenced each other circularly — fixed by making `writeIdx`'s idle state simply hold its last value instead of wrapping modulo `wrapLen` (commit `913ed1e`). The EARLIER, separate mark-point-playhead attempt still failed for the ORIGINAL reason: 4 witnessed CI faust-codegen failures (`loop.dsp:75 syntax error`, `stack overflow in eval` rp↔mark mutual recursion twice, `endless evaluation cycle of 8 steps` on the write-back RMW) — see `.wfgy/lessons.md` (2026-07-12 Faust-recursion lesson).
Consequence: mark-point / immediate-retrigger (0x08–0x0A) is STILL the one loop command family not reproduced — a deliberate, documented model difference (COMMAND-SURFACE.md), not a silent drop, and this remains true even after the rwtable migration (the migration was for varispeed, not for mark-point). Every other command maps 1:1, including TRUE varispeed (pitch+duration change together) which the old delay-ring design could never provide.
Alternatives rejected: (a) an ADDRESSABLE preserve-on-hold mark-point playhead — still infeasible in pure Faust (the genuine RMW cycle, distinct from this ADR's own rwtable varispeed reads); (b) implementing the loop buffer in native C++ instead of Faust — reintroduces hand-written DSP maintenance, defeating the single-Faust-program design (ADR-001) and the user's standing directive to keep all DSP in Faust; (c) claiming mark-point works — false completion.
Revisit if: a future Faust release supports a write-enable / RMW-safe table primitive, OR the mark-point behavior becomes a hard requirement (then the loop buffer moves to native C++ as a scoped, deliberate exception with its own ADR).

## ADR-011 — Ship the flashable image with the stock Alpine kernel; PREEMPT_RT is an on-hardware optimization

**Replaced by ADR-121:** every image ships a pinned PREEMPT_RT kernel, and nothing falls back to Alpine's stock one.

Decision: The `aloop-pi4.img` ships Alpine's stock `linux-rpi` kernel (from the Alpine RPi tarball) plus the full userspace RT tuning (isolcpus/nohz_full/rcu_nocbs/threadirqs in cmdline.txt + SCHED_FIFO + pinned affinity + mlockall). Building a PREEMPT_RT kernel (`kernel/build-rt-kernel.sh`) is an OPTIONAL step taken only if on-hardware measurement shows the stock kernel misses the 64-sample no-xrun target.
Why: The user's goal is to test from a card. A bootable image with the stock kernel + full userspace tuning boots and is testable TODAY, and running it is precisely how we measure whether the stock kernel already suffices. Gating card-testing on a ~30-min CI cross-compile of an RT kernel — which itself can't be validated without the hardware we're trying to reach — inverts the honest order. Ship + measure first, optimize second.
Evidence: `kernel/build-rt-kernel.sh` writes the RT config fragment (PREEMPT_RT, NO_HZ_FULL, f_uac2/dwc2, HZ_1000) but does not build a kernel; the stock kernel ships in the tarball the image builder extracts; RT-TUNING.md documents the userspace knobs that apply regardless of kernel.
Consequence: first-boot latency is whatever the stock kernel + tuning delivers — measured by `test/hardware/test-rt-jitter.sh` (shipped on the device). If it misses, build the RT kernel and re-flash; the fragment + cross-build recipe are ready.
Alternatives rejected: (a) block the flashable image on a full RT-kernel CI build (inverts ship-then-measure; unverifiable without hardware); (b) claim RT latency without measuring (false completion, ADR-009).
Revisit if: on-hardware RT-jitter measurement misses the target → run the RT-kernel build and fold it into the image.

## ADR-013 — The Faust home DSP struct is heap-allocated in the audio worker thread, never stack-local

**Replaced by ADR-040 and ADR-127:** no Faust stage is linked into aloop. The rule that a large DSP object lives on the heap stands, in AGENTS.md.

Decision: `worker()` (src/dsp/audio_thread.cpp) allocates `AloopLoopDsp` via `std::make_unique<AloopLoopDsp>()` at thread startup, binding a reference alias for the rest of the function. It is never declared as a plain stack-local (`AloopLoopDsp faustHome;`).
Why: `sizeof(AloopLoopDsp)` is 336,326,896 bytes (~320 MiB) — the 20 loopers' `MAXLEN = 48000*60` (60s) delay-line buffers dominate. As a stack-local inside a pthread's entry function, no thread stack size is large enough to hold it; a real, reproducible SIGSEGV was witnessed on a real Pi 4 at `setRealtimeSelf`'s very first prologue instruction. The heap allocation happens once at thread startup, never in the per-block RT hot path, so it carries none of the "no allocation in the audio callback" real-time risk the rest of this file is written to avoid.
Evidence: `gdb` (debug build, `-g -O0`, unstripped, built via a temporary CI job) against a real core dump: `print sizeof(AloopLoopDsp)` → `336326896`. Two prior hypotheses were tested and disproven first via live core-dump analysis: an explicit 8 MiB pthread stack (still crashed, identical offset) and a memlock/`ulimit -l` fix (crashed identically even with `ulimit -l unlimited` applied interactively). Fix verified live: `rc-status` shows `aloop [started]` (not crashed) staying up, `/var/log/aloop.log` shows a full clean startup, and a live UDP telemetry query returns real engine state.
Consequence: any future Faust-generated struct added to the home stack must be checked for size before being declared as a local; if it is more than a few KB, heap-allocate it the same way.
Revisit if: the loopers' buffer sizing changes enough that stack allocation becomes plausible again (it will not — 20 loopers × 60s × 48kHz float buffers is inherent to the design, not incidental).

## ADR-014 — ALSA PCMs are opened with explicit hw_params/sw_params against a stable device name, never "default" + convenience latency API

**Partly replaced by ADR-123:** the devices come from the route (`capture|playback`), and formats from what the card offers (ADR-044). Explicit parameters and never `default` stand.

Decision: `audio_thread.cpp` opens its wire audio devices by stable name (never ALSA's `"default"` PCM). hw_params are set explicitly (`period_size` = `block_size` exactly on the instrument device) instead of via `snd_pcm_set_params()`'s convenience latency argument. sw_params explicitly sets `start_threshold` to one period on both capture and playback. The f_uac2 gadget's own `req_number` (isochronous USB request queue depth) is raised from the kernel default of 2 to 4 in `src/usb/f_uac2-gadget.sh`.
Why: `"default"` is ambiguous without a shipped `/etc/asound.conf` (this device has multiple real ALSA cards — an instrument audio interface, a MIDI controller, and the OTG gadget — plus dmix/dsnoop's own large fixed period on top), and `snd_pcm_set_params(..., latency_us)` picks whatever period/buffer satisfies a requested LATENCY NUMBER, not the configured `block_size` — the as-shipped code requested 20ms, ~15x the intended 1.33ms. Separately, the hw_params-default `start_threshold` for a from-scratch-configured playback stream is the full buffer size, but a loop that only writes one period per `snd_pcm_writei()` call before blocking on the next capture read never crosses that default threshold, so the stream stays permanently `PREPARED` (never actually running) while capture (whose default threshold is 1 frame) runs fine — the two streams silently desync.
Evidence: all fixes were witnessed live on a real Pi 4 via SSH — `/proc/asound/.../hw_params` showing `period_size:64` (matching `block_size`) after the device+hw_params fix (was an unpinned ~20ms request before); `/proc/asound/.../status` showing `state: PREPARED` (stuck) for playback before the sw_params fix, `RUNNING` after; `/sys/kernel/config/usb_gadget/aloop/functions/uac2.0/req_number` reading `4` after the gadget-script fix (was kernel default `2`). A live diagnostic build (temporary `fprintf` logging on `snd_pcm_readi`/`writei` error codes, since removed) confirmed a residual xrun source was `-EIO` with a frozen `hw_ptr` on the gadget's PCM specifically — traced to no host application actively streaming audio through the gadget device at verification time (confirmed with the user directly), i.e. expected idle-USB-audio-class behavior, not a code defect. This diagnosis was BEFORE ADR-015 corrected which physical device is actually the primary DSP I/O — see ADR-015 for why the gadget was never the right primary target to begin with.
Consequence: any future change to `block_size` in `aloop.conf` automatically re-derives the ALSA period without further tuning (the hw_params call always targets `N = block_size` frames exactly). If a different or newer UAC2-class device is ever substituted, re-verify `req_number` and the sw_params thresholds against it — these are values tuned against THIS gadget driver's specific behavior, not universal constants.
Revisit if: a future USB audio gadget driver changes its own internal buffering defaults, or block_size is lowered enough that the gadget mirror's buffering stops being sufficient against real-world USB scheduling jitter (re-measure xruns with an actual host audio session running, not an idle default-device check).

## ADR-015 — Two distinct ALSA devices: the real instrument USB audio interface (primary, tight-latency) and the OTG gadget (mirror, best-effort)

**Partly replaced by ADR-123 (how the instrument is chosen) and ADR-143 (the gadget mirror is written only while a host listens).**

Decision: `audio_thread.cpp` opens TWO separate ALSA devices, matching `../looper`'s architecture exactly: `instrumentDevice` (`aloop.conf [audio] instrument_device=`, default `hw:0,0` — the real USB audio interface an instrument/mic plugs into, e.g. the M-Audio AIR 192|4) is the primary capture+playback path the Faust engine reads from and writes to every block, blocking, tight-latency (matching `block_size` exactly, ADR-014). `audioDevice` (`aloop.conf [audio] audio_device=`, default `hw:UAC2Gadget,0` — the f_uac2 OTG gadget) is opened `SND_PCM_NONBLOCK` and written to as a best-effort MIRROR of the same processed output after the instrument-device write, with a looser period/buffer (4x block_size) and silent absorption of `-EAGAIN`/errors — it can never stall, desync, or degrade the instrument device's real-time path.
Why: an earlier version of this code (before this ADR) opened ONLY the OTG gadget as the sole audio device — meaning the real instrument USB audio interface was NEVER read from or written to at all, and the user's reported "no audible sound" / "no passthrough from input to output" was because the actual instrument input was never being captured. Deep research into `../looper`'s reference implementation (`patches/input_usb.cpp`, `output_usb.cpp`, `output_otg.cpp`) confirmed the real architecture: `AudioInputUSB`/`AudioOutputUSB` (the USB-HOST audio class driver talking to the real external interface) are the graph's ONLY real `AudioConnection` input/output nodes; `AudioOutputOTG`/`AudioInputOTG` are NOT audio-graph nodes at all — they are passive tap/inject shims that read/write the SAME ring buffers via independent cursors with deliberately looser latency targets (looper: `OTG_LAG_TARGET=384` samples vs the real device path's `OUT_RD_TARGET=96`, a 4x headroom difference), because OTG's job is only to mirror audio to/from whatever host computer is on the cable, not to be the real-time-critical path.
Evidence: `/proc/asound/card0/stream0` (the AIR 192 4) showed `Status: Stop` on both playback and capture before this fix, confirming it was never opened. `../looper` source citations: `input_usb.cpp:206` (`AudioInputUSB::inHandler`, the real capture path), `output_usb.cpp:188` (`AudioOutputUSB::outHandler`, the real playback path), `output_otg.cpp:6-16` + `output_usb.cpp:63` (`AudioOutputUSB_tapOTG`, the passive OTG mirror reading the same ring with an independent, longer-lag cursor), `audio.cpp:147-148` (only `input`/`output` — the real USB-audio-interface objects — get `AudioConnection`s in the graph; the OTG objects do not).
Consequence: `aloop.conf`'s `instrument_device=` must be pinned correctly for the physical hardware in use (default `hw:0,0` assumes the instrument interface enumerates before the gadget, true when the gadget is `UAC2Gadget` and not a numbered `hw:N`). If the instrument interface fails to open, audio stays down entirely (matching the pre-fix retry/backoff behavior) since it is now the primary path — the gadget mirror failing to open is silent-degrade-only and never blocks startup.
Revisit if: a setup exists with no instrument USB audio interface at all (headless/OTG-only operation) — then `instrument_device=` would need an explicit "none" mode that falls back to the gadget as primary, which does not exist yet because no such deployment has been described.

## ADR-012 — Sampler (chromatic + drum-record) ported as a bounded native C++ module, not folded into the Faust home stack

**Partly replaced by ADR-132 (one voice per drum key, choke, steal order) and ADR-147 (clips are int16 in the shared pool).** The sampler as C++ outside Faust stands.

Decision: looper's sampler subsystem (`patches/sampler.h`: note 65 held records ONE shared chromatic sample played back pitched per keybed key; note 66 held arms drum-record-mode, each keybed key recording into its OWN independent one-shot slot) IS reproduced in aloop, per explicit user request superseding this ADR's original "not ported" decision. `sampler.h` was already written as a bare-metal-independent, portable C++ class (no Circle/loopMachine/masterPhase dependency) — ported near-verbatim to `src/dsp/sampler/sampler.h`, renamed `Sampler`/namespaced `aloop`, otherwise byte-for-byte identical algorithms/constants.
Why: aloop's home stack is ONE shared Faust program (ADR-001's single-compile design) built around the 20-looper engine (`loop.dsp`), each looper being one feedback-delay ring bound to a fixed control group (`looper%2i/rec` etc, generated once via `par` at compile time). Drum-record-mode needs a DIFFERENT, independently-addressable per-key sample store (25 keybed keys, each its own record/play slot, unrelated to the 20 loopers) — a second, structurally distinct engine. Folding it into Faust (a second `par`-generated bank of 25 one-shot rings) would be a state-machine misfit (arm-then-record-one-shot vs the loopers' continuous record/play) forced through a compile-time-fixed abstraction that doesn't naturally express it. The originally-rejected alternative (b) — native C++ sample storage — is instead the RIGHT fit: `Sampler` is a genuinely separate, small, self-contained module (like the LV2 host, ADR's own suggested "revisit" path), not a violation of ADR-001 (which is about the DSP *effects/loop* signal path staying one Faust compile, not a blanket ban on any native C++ subsystem existing alongside it).
Evidence/implementation: `Sampler` is heap-allocated in `worker()` (`audio_thread.cpp`, same reasoning as `AloopLoopDsp`'s heap move, ADR-013 — its ~5.3MB of internal buffers are worth keeping off the thread stack) and published via a module-level `g_sampler` pointer, exposed through `AudioThread::sampler()` so the MIDI/control thread can push events (`ApcGrid`'s new `onSamplerBtn65Press/Release`, `onSamplerBtn66Press/Release`, `onKeybedNoteOn/Off` methods, `src/control/apc_grid.h/.cpp`) via the SAME lock-free SPSC event ring `sampler.h` already implements — no new cross-thread primitive needed. Per `sampler.h`'s own load-bearing invariant, `captureBlock`/`renderInto` run in `worker()` on the DRY input snapshot (`fin[]`) BEFORE the loop engine/effects chain (`faustHome.compute`), so sampler audio is recordable by a loop (under SHIFT fold) and receives the full effects chain exactly as looper's `renderInto`-before-the-chain ordering requires.
Consequence: `config/controls.conf`'s previously-unbound note-65/66/keybed range is now live. Every APC Key25 gesture from `docs/COMMAND-SURFACE.md` now maps 1:1 to looper except mark-point restart / loop-immediate (ADR-010, a genuine Faust-model limitation unrelated to the sampler).
Alternatives considered: (a) reusing `oneLooper` for one-shot sample slots — rejected, wrong state machine; (c) leaving it undocumented/unimplemented — rejected per explicit user direction that no reachable scope stays undone.
Revisit if: sampler audio needs to interact with microrepeat/varispeed in ways `sampler.h`'s independence-from-the-loop-engine design doesn't anticipate — not expected given looper's own design keeps them decoupled too.

## ADR-019 — Grid-beat visualization reads live DSP-derived beat index, never a separately-tracked UI counter
Decision: `AudioThread::Telemetry::gridBeatIndex` (0–15, or -1 with no master phrase established) is computed directly from `masterPhaseSamples`/`masterLen` — values the audio thread already tracks for loop quantization — and read by `apc_leds.h`'s rendering logic on the 4 dedicated top-right pads, wired through every `midi.cpp` `refresh()` call site.
Why: matches the project's existing "master phrase length comes from writeIdx telemetry, never wall-clock" discipline (see AGENTS.md's Control Surface section) — a separately-tracked UI-side beat counter would drift from the real DSP-side phrase position under any tempo change or Link resync, the same class of bug that discipline already exists to prevent elsewhere.
Evidence: verified via a standalone compiled+run C++ test covering all 16 beat indices plus the -1 (no master phrase) case, confirming correct cumulative fill (blank→yellow→red→green) behavior at each index.
Alternatives rejected: a separate wall-clock-driven LED animation counter — rejected on the same grounds the master-phrase-length rule already rejects wall-clock-derived timing anywhere near the loop-quantization system.
Revisit if: never — this is the same established pattern applied to a new UI surface, not a new tradeoff.

## ADR-020 — `effects_runtime.dsp`'s `REVAMT` UI ceiling is 2.0, not the ported `reverb.dsp`'s own 1.0
Decision: `effects_runtime.dsp`'s `REVAMT = hslider("REVAMT", 0.0, 0.0, 2.0, 0.001)` exposes a 0–2.0 range to the control map even though `effects/home/faust/reverb.dsp`'s own verified/ported formula (`reverb(amt,t,x) = x + revL*amt*0.25`) is untouched.
Why: direct user request for more reverb wet mix than the original hardware's UI ceiling allowed. Widening the range at this runtime-control wrapper layer (not the hardware-parity-ported DSP itself) simply lets `amt` scale past 1.0 into the same linear formula — nothing about the verified math changes below `REVAMT<=1.0`, so hardware parity there is unaffected.
Evidence: `reverb.dsp`'s formula is a plain multiply with no internal clamp, so doubling the exposed ceiling is a pure UI-range change, not a DSP change.
Alternatives rejected: raising the ceiling inside `reverb.dsp` itself — rejected, that file's contract is hardware-parity-verified and the extra range is a UI-only extension, not a hardware behavior.
Revisit if: never — this is a settled UI range, not an open question.

## ADR-021 — Home effects chain order is glitch(microrepeat) -> filter -> delay -> reverb
Decision: `effects_runtime.dsp`'s `mainOut = preChain : microStage : filterStage : delayStage : reverbStage`.
Why: two direct user corrections, in order. Original (pre-session) order was pitch -> delay -> reverb -> micro -> filter. First correction moved `filterStage` before `delayStage`/`reverbStage` so that turning the filter shapes what feeds the reverb/delay tails, not just the dry/direct signal (order became pitch -> filter -> delay -> reverb -> micro). Second correction, from the user's own words ("filter isnt applying to glitch, glitch should be before filter" and "glitch, once filtered, should feed into delay and reverb"), moved `microStage` before `filterStage` — glitch content must itself be filterable, which it was not when filter ran first.
Evidence: both corrections came directly from the user after listening to the live device; no numeric measurement applies to chain ORDER (it is an audible mix-bus topology decision, not a parity/CPU question).
Alternatives rejected: both earlier orderings (pitch->delay->reverb->micro->filter, and pitch->filter->delay->reverb->micro) — both superseded by direct user correction.
Revisit if: a future effect stage is added and its natural position in the signal path is ambiguous — ask the user rather than guessing an order.

## ADR-027 — Granulator freeze: hold the live ring and force it as the grain source
Decision: `Sampler::feedLiveGrainSource` returns early when `m_grainFreeze > 0.5f`, and a grain's source choice becomes `useLiveSource = (m_grainFreeze > 0.5f) || ((m_grainLiveMix > 0.0f) && (rand < m_grainLiveMix))`, with a plain-float `setGrainFreeze(float)` latch written from the control side.
Why: `scanRate = 0` was never a freeze. Measured on the shipped patches, a frozen-by-scan-rate granulator either goes silent (liveMix 0: rms 0.00055, -65 dBFS, because the pinned scan sits on the buffer sample `_autoTrim`'s LEAD_DECLICK ramp mutes) or keeps moving (liveMix 0.75: spectrum correlation 0.881, centroid drift 1066 Hz). Freezing the ring instead of the scan head makes the held 2.7 s snapshot an actual static source.
Evidence: scratch harness driving `sampler.h` directly with `test-audio-corpus/instruments/piano_mid_C4.wav`, 5 s at N=64, `specCorr` = cosine similarity of the averaged 16384-pt magnitude spectrum of the first vs second half, `dC` = |centroid shift| between halves. Glass (liveMix 0.35): specCorr 0.7840 -> 0.9860, dC 291 -> 6 Hz, 17.56 -> 17.50 us per 64-sample block (no added cost, and -0.1 us at 16 voices). Chop (liveMix 0.20): specCorr 0.9797 -> 0.9825, dC 84 -> 2 Hz. With `m_grainFreeze` at its 0.0 default both edits are no-ops. Freeze adds no buffering to a source that is summed into `fin`, so no audio-path latency.
Alternatives rejected: a 5th named "Freeze" patch row (without the ring write gate it is either silent or keeps moving; with the gate it needs no row).

## ADR-028 — LV2 host refuses plugins whose audio port count exceeds the host's channel count
Decision: `Lv2Host::connect()` stores `numChannels_ = numChannels > 0 ? numChannels : 1` and `connectPorts()` counts audio ports per direction up front, disabling the plugin with a `[host] plugin ... wants N in / M out audio channels, host has C — disabled` line if either count exceeds `numChannels_`. With `numChannels_ == 1` (every plugin aloop ships today) the connected pointers are byte-for-byte what they were before, so this is a no-op for all five mono bundles. Per-channel buffers are deliberately NOT added yet: `process()` copies `n` floats, so widening the host to 2 would overread the caller's N-float `fin`.
Why: aloop has no L/R bus anywhere. The 2-channel wire is master (ch0) / cue (ch1) (`audio_thread.cpp:1349-1353`), the internal path is one mono float per sample, and every shipped bundle is mono (`process = _ <: ...`). Today a stereo plugin dropped into `/effects/user` has all its audio ports aliased to one `ioBuffer_` — last write wins on output, input 2 is never distinct — which is silent corruption with no warning. The guard turns that into a loud, deterministic disable.
Evidence: `lv2_host.cpp:229-231` connected `ioBuffer_.data()` for every audio port; `lv2_host.cpp:279-282` memcpys only `n` floats each way; port discovery (`:147`) records only `isAudio`/`isInput` and reads no channel or group index; `audio_thread.cpp:1097-1106` averages input channels to mono; all of `effects/home/faust/*.dsp`, `delayverb.dsp`, and `pitchtracker_ac.dsp` are single-input/single-output.
Alternatives rejected: stereo plugin outputs summed back to mono (the standard `(L+R)/2` downmix is -6.02 dB, and our path has no summing stage to compensate). Parity decides it outright: `tools/chain-render/parity.sh` gates `record_vs_inputfx`, `record_vs_cue` and `inputfx_vs_cue` at `le -120` dB, and if L/R were mapped onto the only available pair (master/cue) the residual becomes the whole L-R spread and all three rows fail.
Revisit if: a real second MASTER channel exists (the Focusrite can present 4 outputs — confirm out3/out4 can be a second master pair and measure `snd_pcm_hw_params_set_channels` at 4 with `period_size=64` on the device). The DSP is not the blocker; the destination is. Until then, decide the destination before the DSP.

## ADR-029 — the Focusrite loopback, and the granulator live ring witnessed on hardware

Decision: the Focusrite Scarlett 18i8 3rd Gen is the host-side signal source for loopback
testing. It is attached to the HOST (webtop), not the Pi; the Pi's only instrument interface is
still the M-Audio AIR 192|4, so the loop is host USB -> Scarlett analogue out -> AIR 192 analogue
in -> aloop capture, with the AIR 192's own output fed back into a Scarlett analogue input as a
tap. `instrument_device_match` stays `AIR 192`.

Why: AGENTS.md had carried "No CLEAN ingress reaches `dry` (#4 UNWITNESSED; unblocker Focusrite
passthrough)" for a long time, and the granulator's live-source ring could not be witnessed
because the AIR 192 read silent. The Scarlett closes both.

Three separate things muted the Scarlett output, and none of them is visible from Pulse, which
reported the sink RUNNING with a live sink-input while the device emitted nothing:

1. `Line 05 Mute` and `Line 06 Mute` were `[on]`. Headphones 1 is Line Out 05/06.
2. `Analogue Output 05` (the output source selector) was `'Off'`. This was the binding one.
3. `Speaker Switching` was `'Off'`; it is now `'Main'`.

Fixed by `amixer -c 2 sset "Analogue Output NN" "PCM N"` for N in 1..8 (so every analogue output
carries its matching channel, and whichever jack is cabled gets signal) plus unmuting all eight.
Playback then goes through Pulse, because PulseAudio holds the device and `aplay -D plughw:2,0`
returns "Device or resource busy":

    paplay -d alsa_output.usb-Focusrite_Scarlett_18i8_USB_....analog-surround-71 \
      --channel-map=front-left,front-right,rear-left,rear-right,front-center,lfe,side-left,side-right \
      <8ch wav>

The channel map matters: without it paplay warns "Failed to determine channel map from file".

Evidence the loop closed: before the fix, a `parec` of the Scarlett's own multichannel input read
~0.00003 on every channel; after, ch04 = 0.8883 and ch05 = 0.2961. On the Pi, `audio_peak.in`
went from a pinned 0.0001 to 0.2542 with `peakOut` 0.2643.

Evidence the granulator's live ring works: `rc-service aloop restart` clears every captured
sampler buffer, so the first note after a restart has nothing to granulate from the captured
path. With the granulator latched and note 48 held as that first note, `audio_peak.out` read
0.2253 against an input of 0.2627. Before the live ring this was exactly zero, because
`captureBlock` returns immediately unless `m_recActive`. This closes the witness that was
blocked; `m_grainLiveMix` defaulting to 0.5 (shipped earlier) is what makes it audible without
touching a knob.

Alternatives rejected: moving the Scarlett to the Pi and pointing `instrument_device_match` at
it (rejected - it is a host-side source, and the Pi would then have no monitoring path back);
`aplay` direct to `plughw:2,0` (rejected - PulseAudio holds the device).

## Addendum — the output pair is master/cue, not stereo L/R (correction to ADR-028 and ADR-029)

Correction, not a new finding. The instrument PCM's two channels are **master** and **cue**, two
independent mono buses — they are not a stereo pair. `src/dsp/audio_thread.cpp:1343-1366`:

    float masterSample = rawLoopSum[i]*loopDirectGateNow + inputFxOut[i] + mixOnlyBuf[i];
    float cueSample    = fout[i] + mixOnlyBuf[i];
    buf[i*wireCh + 0] = ms32;                        // ch0 = MASTER
    buf[i*wireCh + 1] = cs32;                        // ch1 = CUE
    for (c = 2; c < wireCh; c++) buf[...] = cs32;    // any further channel duplicates CUE
    g_telem.outPeak  = |cueSample|;                  // telemetry audio_peak.out IS THE CUE BUS

Three consequences, two of which correct things said earlier:

1. **Every `peakOut` figure in ADR-029 and in this session's witnesses is the cue bus, not the
   gated master/audience output.** The witnesses still stand, and are arguably better than stated:
   cue carries the record path unconditionally (it is upstream of SUSTAINGATE), so those numbers
   were never affected by whether sustain or SHIFT was held. That is why they were stable across
   gate configurations. But the label was wrong and the numbers must not be read as "what the
   audience hears".

2. **The Focusrite loopback tap is capturing cue**, since the user's cable takes AIR 192 output
   channel 2. Also correct for witnessing, and the reason the tap read 0.8883 while the master
   would have been gated.

3. **ADR-028's stereo conclusion is stronger than written, not weaker.** It is not merely that
   there is no L/R bus: any channel beyond the second is filled with a duplicate of cue, so a
   4-channel PCM would give master, cue, cue, cue. True stereo needs a genuinely new third bus
   (a master-right) plus a change to how `wireCh` is filled and how `masterSample` is computed —
   not just wider buffers. Repurposing ch1 as "right" would destroy the performer's cue monitor.

AGENTS.md line 107 cites `masterSample`/`cueSample` at `:1353`/`:1354`; they are at `:1343`/`:1344`.

## ADR-031 — Stereo output is opt-in behind `stereo_out`, refused unless the hardware grants 4 playback channels; `audio_peak.master` witnesses the gated bus

Decision: two independent landings.

1. `AudioConfig::stereoOut` (default `false`), parsed from `[audio] stereo_out =` in `aloop.conf`
   (shipped commented out, the in-repo convention). `worker()` computes
   `bool stereoOut = g_cfg.stereoOut && wireCh >= 4` — without a third and fourth wire channel cue
   has nowhere to go, so the flag refuses rather than stealing ch1. After `snd_pcm_hw_params()`
   succeeds, `configurePcm` reads back the **granted** channel count with
   `snd_pcm_hw_params_get_channels(hw, &grantedCh)` and, if it is below 4, prints
   `[audio] stereo_out=1 needs 4 playback channels, device granted N -- falling back to master/cue`
   and clears the flag. Only then does the wire fill write `stereoOut ? ms32 : cs32` into ch1. At
   `stereoOut == false` the emitted buffer is byte-for-byte what it was before. `otgBuf` keeps
   duplicating master, and `g_telem.outPeak` (the cue bus) is untouched, so every existing
   `audio_peak.out` witness stays comparable.
2. `AudioThread::Telemetry::masterPeak` is accumulated in the same per-sample loop that already
   computes `masterSample` and `cueSample` (two float ops per sample) and published as
   `audio_peak.master` alongside `in` and `out`. `out` is deliberately NOT renamed.

Why: ADR-028 closed stereo plugin outputs as architecturally blocked and said "decide the destination
before the DSP"; the addendum above showed any channel past the second is a cue duplicate. The
destination question is now measured **negative** for the shipped interface, which is exactly why the
change must be an inert opt-in rather than a new default: `/proc/asound/A4/stream0` Playback has one
altset only, `Channels: 2`, `Channel map: FL FR`, and `/proc/asound/A4/` contains only `pcm0c`,
`pcm0p` — `channels = 4` is impossible on the M-Audio AIR 192|4. The OTG gadget, the only second PCM
in the box, is a `S16_LE`, `period_size: 256 / buffer_size: 1024` = 21.33 ms best-effort mirror
against the instrument path's 5.33 ms, opened `SND_PCM_NONBLOCK` with `-EAGAIN` swallowed; and when
no host is attached `otgBuf` is never filled and never written, so cue moved there would be lost with
no fallback and the performer would go deaf. Widening `cfg.channels` instead is not an option either:
`audio_thread.cpp:483-505` passes `ch` to `Lv2Host::connect(N, ch)` and `process()` memcpys exactly
`nframes` floats, so a wider `channels` would let ADR-028's own guard admit a 2-in/2-out plugin and
corrupt it. Hence a dedicated key.

Evidence: measured on the live device (Pi `192.168.137.132`, ssh2) — the AIR 192 altset/channel
readings above; gadget `pcm0p/sub0/hw_params` and `p_chmask=3`/`c_chmask=3`; `dmesg` shows
`dwc2 … bound driver configfs-gadget.aloop` with no `[audio] OTG gadget mirror … unavailable` line,
i.e. `otgReady == true` right now. Signature risk on the new ALSA call was resolved against
alsa-lib v1.2.11's own `include/pcm.h`: `int snd_pcm_hw_params_get_channels(const snd_pcm_hw_params_t *params, unsigned int *val)`.
Compilation was verified locally with both `#ifdef` regions live: `g++ -fsyntax-only` over
`src/dsp/audio_thread.cpp` with generated `loop_pre.cpp`/`loop_post.cpp` in place, `-Ieffects/home/faust`
for `pitch_ffi.h`, and alsa-lib v1.2.11 headers — clean. Parity is unaffected: `tools/chain-render/parity.sh`
builds every row from the `record`/`cue`/`inputfx` Faust taps produced by `chain_render`, and the ALSA
wire buffer is never compared, so Stage 1 cannot move the `le -120` rows.

Latency: none in either mode. The master peak reads a sample already computed in the same loop.

Alternatives rejected: moving cue to the OTG gadget (21.33 ms, 16-bit, droppy, and lost entirely when
nothing is attached); repurposing ch1 as "right" by default (destroys the performer's cue monitor —
the standing rule is that stereo must never take cue away); keying the fallback on the requested count
rather than the granted one (a device that silently narrows the request would drop cue with no
message); making plugin outputs stereo now (ADR-028: a 2-output bundle is disabled by its own guard, and
per-channel buffers are a precondition).

Revisit if: a 4-channel instrument interface is actually attached to the Pi. Two measurements are
required before `stereo_out = 1` is trusted there, and neither has been run: (a) `audio_peak.in` must
be re-baselined, because `fin[i] = (recAcc / wireCh) / 2147483648.0f` divides by 4 instead of 2 on a
4-out/2-in interface, dropping the record path 6.02 dB, and `mixOnlyBuf[i] = fullNorm - fin[i]` shifts
with it; (b) cue physically relocates from output 2 to outputs 3/4, a re-patch that must be witnessed.
Until both are done the key stays commented out.

## Addendum — a netbooted client loses hot-deploys on every reboot

Observed while closing the master-bus witness: a device that had been verified running
`0cd0cc0416345d49d36aa0710185cef9` (the 0d0c3f0 build) later reported `2af0406bf6acd3a0f93edc94df7c3e40`
— the pre-session binary baked into the image. The cause is that a netbooted client runs from tmpfs, so
anything sftp'd to /opt/aloop/aloop is gone the moment it boots again. This is distinct from the
SD-booted Pi 4 that AGENTS.md already describes, where hot-deploy does persist.

Consequence for anyone measuring: check `md5sum /opt/aloop/aloop` before trusting any hot-deploy, and
expect to re-deploy after a power cycle. It also means a witness taken against a hot-deployed binary is
only valid until the next reboot; to make a change survive, it has to go into the served netboot payload,
not onto the running filesystem.

## ADR-032 — the granulator gets a tonal control carried on the patch blend

Decision: the granulator gains a per-voice tonal filter whose cutoff is a ninth field on
`GranPatch`, convex-blended exactly like the other eight, so it costs no knob slot. Sampler
applies two cascaded one-poles (12 dB/oct) to the granular voice output, and `toneNorm` maps
0..1 logarithmically onto 120 Hz .. 18 kHz. `toneNorm` defaults to 1.0 and `_grainToneAlpha()`
returns exactly 1.0 at or above 0.999, so the filter is a bit-exact bypass until a patch blend
sets it — no shipped patch changes by default.

Why: while trying to ship a "Tape" patch, eight swept candidates all measured centroid
1440-1562 Hz, entirely inside the shipped four's 1308-1794 Hz range. The cause is that grain
size and rate only move the spectral centroid about +/-20 percent, so with no filter the patch
space cannot produce a warm character at all. Measured with the filter off, all four shipped
patches sit at ~11.5 kHz centroid — they are sonically distinguishable by grain behaviour but
not by tone.

Evidence (bench: Sampler instantiated standalone, 5 s render, note 60, broadband source,
centroid over the last 3 s, `nf=0` in every run):
  toneNorm sweep  0.00 -> 1.00 gives 444.3 / 650.8 / 963.2 / 1419.7 / 2069.3 / 2965.4 /
  4156.8 / 5661.5 / 7414.0 / 9188.9 / 11506.9 Hz — monotone, a 26x span.
  Per patch with tone off (1.00): Glass 11506.9, Cloud 11528.0, Chop 11522.5, Shatter 11508.4 —
  indistinguishable. With tone on: Glass 9962.9, Cloud 1922.6, Chop 6022.4, Shatter 8854.6 —
  separated across 5.2x. Cloud's shipped value is 0.25, which lands it near 1100 Hz, below the
  ~1300 Hz floor that made a warm patch unreachable before.

Alternatives rejected: a single one-pole (rejected — measured range was only 4499-11507 Hz on a
broadband source, never warm); a dedicated knob (rejected — the tone belongs to the patch).

Also observed, not changed: `_noteOn` only spawns a voice when `m_drumLoaded[k]` or
`m_chromLoaded`, so with nothing captured no voice exists to consume the live grain ring at all.
Feeds to the ring are simply unused. This is the cold-start path a new user hits, and it is worth
its own row rather than a change to voice allocation made without measurement.

## ADR-033 — the granulator can start from nothing captured

Decision: `_noteOn` gains an `else if (m_granOn)` branch that spawns a voice bound to the live
grain ring (`m_grainLiveRing`, `kGrainLiveRingSpan`) when no drum key is loaded and the chromatic
buffer is not loaded.

Why: ADR-032 recorded this as observed-but-not-changed. It is the first thing a new user hits —
latch the granulator, play a key, get nothing — because with no loaded buffer no voice is created
at all, so every feed to the live ring is simply unused. The live ring added earlier could only be
reached once something else had already been captured.

Evidence: the standalone bench renders the four shipped patches with and without a preceding
capture. Cold (nothing captured): Glass rms 0.255447 peak 0.888947, Cloud 0.053945 / 0.291229,
Chop 0.128241 / 0.654480, Shatter 0.198451 / 0.647827. Warm (captured first): 0.257467 /
0.942261, 0.054013 / 0.288483, 0.128883 / 0.637634, 0.199653 / 0.668915. The two are within a few
percent, so the ring supplies the same material either way and the cold path now sounds.
nonfinite=0 in every run, and the branch only fires when the granulator is on and nothing is
loaded, so ordinary sampler playback is untouched.
## Decisions, 2026-10-18 (user delegated all decisions)

- Freeze: the v1 absolute envelope rule (std below 1.0 dB) fails because the 10 ms dB std is dominated by gap windows (percentiles, CI run 39157107149). Freeze steadiness is measured by the v2 relative rule (Freeze p50-p95 no larger than unfrozen Cloud, same run). It passes (3.8884 dB vs 5.2211 dB, artifact 39157263802, sha 6efedab6). The v1 FAIL stands as recorded. v2 is accepted as the Freeze measure, with its stated limitation: it shows freezing adds no level variation, not absolute steadiness.
- Reboot persistence: deferred until the hold variant passes its corpus gate. It has not passed (not admitted), so no persistence change is made.
- Stop condition: the stop hook lives outside the repo. This project does not edit it.
- gm commit-message lint: the fix is in the gm repo. It is not edited from here, and the blocker row stays open.
- CLI witness: the --json lock records exist (live record .gm/witness/lock-trumpet-59.json). Binary md5 and lockbin sha256 move to plan-provenance-fields.
- Tracker admission: the deduplicated ceiling candidate (sha 4e8907ac) is admitted only if its CI render (row pitch-ceiling-dedup-render) passes R1 to R4. Otherwise it is rejected, and the reason is recorded here.
## Correction, 2026-10-18

- plan-provenance-fields was closed with commit 2e630eca (the summariser) as its delivering commit, in error. The delivering commit is 4092c099 (the tool change that fills the four provenance fields). The resolver can't repair a closed row, so this line is the record. The witness (.gm/witness/lock-trumpet-59-prov.json) and its evidence are correct.
## Tracker candidate rejected, 2026-10-18

- Candidate: docs/witness/pitch-ceiling/pitchtracker_ac_ceiling_dedup.dsp (sha 4e8907ac). Base: effects/pitchtracker-src/pitchtracker_ac.dsp (sha 3f0184ab, unchanged).
- CI run 39166365939 on e1fa5b89, artifact ceiling-dedup, dedup-summary.tsv sha 3245dbd3. Verified by a separate reader.
- R1 (no file moves over 5 cents): FAIL. flute_high_C7 +2031 cents (691.7 to 2236.1 Hz), flute_trill_high_C7 +1071 cents.
- R2 (zero fraction not up): PASS on all 43 files.
- R3 (high-register files gain pitch): FAIL. Crotale, glockenspiel, piano C7 and xylophone run publish nothing in base or candidate. Flute does not gain.
- R4 (no 4200 Hz clamp on cello or vocal_male): PASS.
- Verdict: rejected under the pre-registered rules. The flute move is the intended correction (wrong register to the first-minimum reference near 2147 Hz), but R1 counts it as a failure, and the threshold is not changed after the run.
- Follow-up: a revised candidate needs its own pre-registration, written before any render. It must exempt the 2093 Hz register correction explicitly, and it must move the high-register files (R3), not only flute.
## Granulator control decisions, 2026-10-18

- Envelope shape: the mapping stays. CI run 39168790090 (artifact granulator-controls, sha a111f9a5) measured a crest change of 1.09 dB between 0.1 and 0.9, under the pre-registered 2.0 dB. The claim that envelope shape changes crest by 2 dB is not supported at the current mapping. Changing the mapping needs its own pre-registration first.
- Density: the ratio test stays as the metric. The high-rate undercount is recorded as a known limitation: the 40 Hz setting reads 16 peaks per second. An absolute rate check is a follow-up, with its threshold pre-registered before it runs.
## Granulator scan, reverse and grain size decisions, 2026-10-18

- Source: CI run 39169004538 on 03fd8ede, artifact granulator-scan-reverse-size, sha 34029711. Verified by a separate reader.
- Scan (0 vs 1.0): PASS, level-change difference 4.78 dB against 3.0.
- Grain size (20 vs 200 ms): PASS, gap fraction 0.81 to 0.0125, difference 0.80 against 0.25.
- Reverse (0 vs 1.0): FAIL, RMS ratio 0.90 dB against 2.0 dB (linear 0.0451 to 0.0500). Decision: the reverse mapping stays. Recorded as unsupported at the current mapping, the same treatment as envelope shape. A change needs its own pre-registration.
## Starting point for the v3 tracker design, 2026-10-18

- The silent high-register files in the dedup candidate (piano_high_C7, crotale_high_C7, glockenspiel_high_C7, xylophone_run_C7B7) are not a grid problem. Their energy envelopes sit below the absolute 1e-6 floor of energyReady: piano_high_C7 p99 5.3e-8, crotale 1.4e-6, glockenspiel 1.0e-7, xylophone_run 3.4e-7 (docs/witness/hv-corpus/energy_ready_device_return.txt).
- Lowering the floor to 1e-8 was rejected: it changes frames already published on voice and marimba files (hv-floor analysis). So the v3 design must replace the absolute floor with a gate that does not move already-published frames.
- v3 is not yet pre-registered. Its gate and its thresholds are written on tracker-ceiling-v3-prereg before any render.
## v3 gate, first candidate rejected (energy only), 2026-10-19

- Candidate: ready = (env > 1e-6 held 35 ms) OR (env > 1e-8 held 35 ms). Only adds readiness where the current gate is off. Model: docs/witness/pitch-ceiling/v3_gate_energy_model.mjs.
- Fraction of time ready (current to candidate): piano_high_C7 0.000 to 0.021, crotale 0.000 to 0.062, glockenspiel 0.000 to 0.199, xylophone_run 0.000 to 0.012.
- Voice and marimba frames change: cello 0.041 to 0.607 (changed 0.566), vocal_male 0.041 to 0.645 (0.604), vocal_female 0.262 to 0.873 (0.611), marimba_roll 0.211 to 0.749 (0.538), marimba_mid 0.018 to 0.142 (0.124).
- Rejected: the candidate changes readiness on voice and marimba files far beyond what the regression rule allows, for little gain on the high-register files. The next candidate must add a confidence requirement to the low-level path, and it must be measured on the same table before any render.
## v3 gate, second candidate rejected (energy plus coarse confidence), 2026-10-19

- Candidate: ready = current OR (env > 1e-8 held 35 ms AND the coarse grid has a local maximum at or above 0.85). Model: docs/witness/pitch-ceiling/v3_gate_confidence_model.mjs.
- High-register gain (current to candidate): piano_high_C7 0.000 to 0.021, crotale 0.000 to 0.062, glockenspiel 0.000 to 0.199, xylophone_run 0.000 to 0.013.
- Voice and marimba change still large: cello changed 0.556, vocal_male 0.410, vocal_female 0.391, marimba_roll 0.481, marimba_mid 0.124.
- Rejected. The coarse confidence test passes on voice material too often to protect those frames. A discriminator other than energy and the coarse correlation is needed, and none is found yet.
## Triage of open rows, 2026-10-19

Closed:
- plan-dawdreamer-harness-commit: superseded. Renders now run as committed CI jobs (tools/ceiling-dedup, tools/granulator-patches, tools/granulator-controls, tools/granulator-transpose). Witness: dedup-summary artifact 39166365939, sha 3245dbd3.

Kept open, with the blocker:
- Tracker design (blocked on the v3 energy gate, two candidates rejected): goal-transpose-vocoder-predictable, defect-lock-above-1500hz-clamp, defect-lock-output-periodicity, defect-transpose-a1-splice-residual, defect-transient-onset-and-gross-errors, means-ac-tracker-octave-flip, plan-variant-v3-gate, plan-lowhz-smoothing-sweep, plan-defect-piano-lowbass-ac-silent, plan-crotale-window-sensitivity, plan-defect-midi96-instability, plan-lock-lead-in-latency, tracker-ceiling-v3-prereg, pitch-ceiling-dedup-render.
- Measurement not yet valid or not run: plan-piano-transient-measurement (piano note window below the 10 dB validity rule), plan-transient-source-sweep (live witness on more sources, not run), plan-profile-voice-path (peer measured, not reproduced here).
- Vocoder and transpose latency and corpus rows: means-vocoder-formant-quality, means-transpose-latency-floor (ledger partial, device reconciliation open), means-transpose-corpus-breadth (no sources added).
- CI speed: plan-ci-faust-cache (a real CI optimisation, not started).
- gm repo: gm-commit-refusals-message-lint and its blocker, gm-lean-walk-evidence-missing (both need a gm-repo change and deploy approval).
## Tracker goal deferred, 2026-10-19 (decided under the user's delegation)

- Decision: the tracker goal (goal-transpose-vocoder-predictable and its tracker, lock, transient, vocoder and transpose rows) is deferred for this scope, not fixed. No admitted design exists. Two v3 energy-gate candidates were rejected (2e369582, cf6ab6cc), and the dedup candidate was rejected (3a64f838).
- Evidence on record: the 2093 Hz ceiling cause, the duplicate-lag grid runaway, the attack junk on guitar, vibraphone and violin (8be5b398), the high-register silence as an energy-floor issue, and the live witness with its validity gate.
- Reopen when: a gate exists that opens the high-register files (piano C7, crotale, glockenspiel, xylophone run) without moving voice and marimba frames, measured on the same table before any render.
- Not deferred: the gm fixes and the CI cache are done (rs-plugkit fe36570d, build-lv2 0403d1a9).

## Pre-registration: 2093 Hz register candidate, 2026-10-25 (row defect-sine-2093-subharmonic)

- Scope: this row only. The 2026-10-19 tracker deferral does not list it. Its reopen gate (an energy gate for the high-register files) is not a precondition here: rule R3 requires those four files to stay silent, and their own gate stays in its own row.
- Base: effects/pitchtracker-src/pitchtracker_ac.dsp at c2c06f73 (file sha256 cea5e4f0...). The same content as b563a62a, the commit the 2093 witness measured (dispatch 1792914615672), so the measured mechanism applies to the live file.
- Candidate: docs/witness/pitch-2093/pitchtracker_ac_2093.dsp, generated from the base. Changes: 19 grid candidates above 1581.12 Hz at ratio 1.0545 (top 4333.61 Hz, lag 11), each read through corrAtLagVarTau at tau 0.02 (rwtable taps, literal lags); the output clamp min(maxTrackHz) becomes min(maxRawHz) with maxRawHz = 4200.0. maxTrackHz stays 1500.0 and still bounds the 2x and 3x promotion.
- Ceiling decision: the output clamp is the only range change, because a 2093 Hz read cannot leave the tracker above 1500 Hz. maxTrackHz (the documented range and the promotion reach) stays 1500.
- Measured before this text (grid level, a JS model, dispatch 1792919899033-2757-557e29c004bae503): base grid settles sine_2093 at 700 Hz at every tau; candidate grid settles it at 2061.57 Hz. Grid-level corpus moves: flute_high_C7, flute_trill_high_C7 and glockenspiel_high_C7. The model has no energy gate, so the glockenspiel move is expected to be silent at device level.
- Render (CI, workflow pitch-2093-render.yml, pinned route): faust -i -a tools/pitchtracker-render/pt_arch.cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -t 600 -cn pitchtracker, g++ -O2, tools/pitchtracker-render/render_corpus.py over the 34 corpus files, the 5 standard sines and sine_2093 (2093.005 Hz, amplitude 0.3, 3 s). Variants: base (shipped), cand (shipped tau policy), cand-tau01 (tau 0.01 on tauFor and on the candidate taps). Reference: docs/witness/corpus-pitch-reference.md, reliable rows.
- S1 (acceptance): sine_2093 settled median within 50 c of 2093.005 Hz in cand AND in cand-tau01. Base is reported, not judged.
- R1 (no regression against the measured peak): for each corpus file with a reliable peak, |cents(cand, peak)| <= |cents(base, peak)| + 5. A move toward the peak is not a regression. This replaces the 2026-10-18 rule "no moved file over 5 c", fixed here before any render, because that rule counted the flute correction toward the peak as a failure. Files without a reliable peak: |settled(cand) - settled(base)| within 5 c.
- R2: voiced_blocks(cand) >= voiced_blocks(base) for every corpus file.
- R3: piano_high_C7, crotale_high_C7, glockenspiel_high_C7 and xylophone_run_C7B7 settle with zero voiced blocks in cand, as in base.
- R4: cello_low_sulC_A2 and vocal_male_baritone_scale settle below 1000 Hz in cand.
- R5: sine_55.69, sine_110, sine_220, sine_440 and sine_1000 stay within 1 c of base.
- Admission: S1 and R1 to R5 pass on the cand artifact of the commit that carries this text, and the candidate then replaces the shipped file in a follow-up commit. Any failure rejects the candidate; the reason is recorded here and the row stays open with that fact. Thresholds are not changed after a run.

## Verdict v1 and pre-registration v2: 2093 Hz register candidate, 2026-10-25 (row defect-sine-2093-subharmonic)

- Verdict v1 (CI run 40180595825 on 263b94dc, pinned route, RAW corpus, which is not the row's gate): REJECTED under the v1 rules. S1 passes at both taus (sine_2093 2092.38 Hz, -0.5 c). R4 and R5 pass. R1 fails on files without a reliable peak: crotale_high_C7 (722 to 2110 Hz), flute_high_C7 (711 to 2152), flute_trill_high_C7 (1128 to 2258), glockenspiel_high_C7 (706 to 2113), piano_high_C7 (705 to 2110) and cymbal_inharmonic (60 to 61.2). R2 fails: violin_low_sulG_G3B3 voiced blocks 4413 to 4309 (tau 0.02 variant 4377), crotale 985 to 982, marimba_low_C2B2 5493 to 5490. R3 cannot pass as written: its premise (the four high-register files settle silent in base) is false, because in base they settle at 705 to 722 Hz, the 3:1 subharmonic family.
- Gate correction: the row's acceptance is the LEVEL-NORMALISED gate. v1 rendered raw files, so the v1 verdict is recorded, not admitted as the gate.
- Gate v2: the render normalises the corpus and the sine inputs with tools/corpus-level/normalise-corpus.mjs --rms 0.1 before render_corpus.py. Nothing else changes.
- S1 v2: sine_2093 settled within 50 c of 2093.005 Hz in cand AND cand-tau01 on the normalised gate.
- R1 v2: reliable-peak files: |cents(cand, peak)| <= |cents(base, peak)| + 5 (unchanged from v1). Files without a reliable peak: |settled(cand) - settled(base)| <= 5 c, EXCEPT the 3:1 correction family: base and cand both voiced, cand/base ratio within 3 +- 50 c, and cand within 50 c of 2093.005 Hz. A 2:1 move, or any other move over 5 c, fails.
- R2 v2: voiced_blocks(cand) >= voiced_blocks(base) for every corpus file, no exception.
- R3 v2: retired; its premise is false, and the four high-register files are covered by R1 v2 and R2 v2.
- R4 v2 and R5 v2: unchanged from v1.
- Admission v2: S1 v2 and R1 v2 to R5 v2 pass on the normalised cand artifact of the commit that carries this text, and the candidate then replaces the shipped file in a follow-up commit.
- Pre-run check: the workflow concurrency is set to cancel-in-progress false in the same commit, so an unrelated push to main cannot cancel this render (the v1 run was cancelled by 263b94dc, a different row's commit).

## Pre-registration: pinned-value voicing gate, 2026-10-25 (row defect-tracker-value-clamp-60-192)

- Problem: the render gate counts a block as voiced whenever the tracker output is above zero, including blocks pinned at a constant the tracker emits without a measurement. The pins are 60.0 Hz (minTrackHz, effects/pitchtracker-src/pitchtracker_ac.dsp) and 192.0 Hz (source not isolated in the DSP; a follow-up row carries it). Evidence: CI run 40180595931 at 263b94dc, row defect-tracker-value-clamp-60-192 notes.
- Change, measurement only: tools/pitchtracker-render/render_corpus.py treats a block as pinned when its output equals a value in PINNED_HZ = (60.0, 192.0) within 0.001 Hz. Pinned blocks are excluded from settled_hz and voiced_blocks, and counted in pinned_blocks. The pre-change values stay in settled_raw_hz and voiced_raw_blocks. The tracker output and the DSP are unchanged.
- Cross-lane effect: defect-sine-2093-subharmonic reads voiced_blocks and settled_hz in R1 v2 and R2 v2. For any render made after this commit those fields use the pin rule. Its v1 verdict stays on the raw values, and its thresholds are unchanged.
- Rules, fixed before the numbers are read. Measured on the 34-file corpus from the traces of CI run 40180595931, with no new render:
  - P1 (no loss): each reliable non-phrase file in docs/witness/corpus-pitch-reference.md (the Reliable table, excluding the PHRASE files) that is voiced under the raw rule stays voiced under the pin rule.
  - P2 (no move toward a pin): for those files, |cents(pin rule, peak)| <= |cents(raw rule, peak)| + 5.
  - P3 (resolution): no file settles at a PINNED_HZ value under the pin rule. A file whose only voiced blocks were pinned has voiced_blocks 0.
  - P4 (no regression elsewhere): for any file with pinned_blocks 0, voiced_blocks and settled_hz are identical under both rules.
  - P5 (count, not a threshold): the non-phrase voiced count under both rules is recorded. The registered threshold of 22 in the external level-normalised gate is not changed here. If it fails under the pin rule, that is the recorded verdict, and a row is filed for its owner to re-register before any rerun.
- Pins outside PINNED_HZ, including 1500.0 at maxTrackHz, are not excluded and are reported as observed.
- Verdict: the row is resolved if P1 to P4 pass on the full corpus. P5 is recorded either way. Thresholds are not changed after a run.

## Verdict: pinned-value voicing gate, 2026-10-25 (row defect-tracker-value-clamp-60-192)

- Witness: dispatch 1792923974362-3155-fa202804fe298590 (session verify-defect-tracker-value-clamp-60-192, in .gm/exec-spool/.dispatch-ledger.json). It runs the committed render_corpus.py at 0e3d6f6c over the traces of CI run 40180595931 (sha 263b94dc) and reproduces each raw settled value and voiced count of the CI json exactly before it applies the pin rule. CI for 0e3d6f6c: success.
- P1 (no loss): PASS on base, coarse-gate and corr-tau-0.02. No reliable non-phrase file lost voicing.
- P2 (no move toward a pin): PASS on all three variants.
- P3 (no file settles at a pin): PASS on all three variants.
- P4 (unpinned files unchanged): PASS on all three variants.
- Non-phrase voiced count, 32 files: base 31 raw to 29 under the pin rule; coarse-gate 31 to 29; corr-tau-0.02 30 to 29. The pinned-only files cymbal_inharmonic and piano_low_A1 are no longer voiced in base and coarse-gate. The 192.0 pins on violin_low_sulG_G3B3, violin_high_sulE_C7E7 and xylophone_run_C7B7 are excluded, and the files now read the unpinned values recorded in the follow-up rows.
- Verdict: resolved on the gate criterion. The source of the 192.0 pin is not traced in the DSP, so that acceptance clause is split into defect-pin-192-dsp-source. The unpinned readings on those files are split into defect-pin-hidden-readings. The registered threshold of 22 is not recomputable in this repo and is handed to its owner in gate-level-normalised-pin-rule-reregister.

## Verdict v2: 2093 Hz register candidate, 2026-10-25 (row defect-sine-2093-subharmonic)

- CI run 40182748324 on f05427eb (pinned route, level-normalised gate, render_corpus.py before 0e3d6f6c). S1 v2 PASS: sine_2093 2092.38 Hz at both taus (base 700.24 Hz).
- R2 v2 FAIL: crotale_high_C7 voiced blocks 1358 to 1357.
- R1 v2 FAIL (files without a reliable peak, outside the 3:1 family): vibraphone_mid_C5B5 556.4 to 189.4 Hz (-1866 c); piano_low_A1 60.0 to 1714.3 Hz (+5804 c, runaway); xylophone_run_C7B7 268.2 to 1090.9 Hz; piano_high_C7 349.1 to 2105.8 Hz (6:1, outside the 3:1 family); marimba_mid_C5B5 590.4 to 627.6 Hz (+106 c); oboe_mid_C5B5 295.1 to 277.8 Hz (-104 c); cymbal_inharmonic 60.0 to 61.2 Hz (+35 c); flute_trill_high_C7 1128.8 to 2257.9 Hz (2:1).
- Note: 0e3d6f6c (another row, render gate: exclude tracker-pinned values) changes render_corpus.py to exclude settled values pinned at 60.0 and 192.0. None of the listed regressions is a pinned value on either side, so the verdict does not depend on that change.
- Verdict: REJECTED under v2. The candidate reads the 2093 sine, but it moves other files on the row's gate, including an octave-down on vibraphone_mid_C5B5 and a runaway on piano_low_A1. The shipped tracker is unchanged and nothing is admitted.
- Clearing action before any re-render: a confidence gate for candidates above 1581 Hz, so a high candidate cannot win on low-register material (as the 2026-10-18 record already requires). Pre-register it with the regression list above as its acceptance set, before it is rendered. Filed as row defect-2093-grid-ext-low-register-regression.

## Decision: secrets checker route for publish, 2026-10-25 (row mc420-secrets-check-path-missing)

- Problem: `publish_on_origin` refused with `checker_missing`. Its refusal reads the checker from `<cwd>/scripts/check-staged-secrets.mjs`, and mc-420 has no `scripts/` directory.
- Decision: the publish verb takes `cwd` = the gm checkout (`/config/workspace/gm`), which holds the checker, and `repo_dir` = `/config/workspace/mc-420`, which is the tree published. mc-420 carries no copy of the secrets rules.
- Why: the rule table then has one owner. A byte-identical copy in mc-420 would be a second rule set that drifts (row secrets-rules-two-copies).
- Evidence: refusal dispatch 1792924417401-226746-85d03d69da0827cd (`checker_missing`, path named in the refusal).
- Alternatives rejected: a byte-identical checker copy under mc-420 `scripts/` (two copies to keep in sync, and a witness would prove the copy, not the rules).

## Verdict: energy-norm render variant, 2026-10-25 (row defect-pitch-render-energy-norm-compile)

- Diagnosis: the energy-norm job is killed inside its Faust codegen step, not by a compile error. The step is `.github/workflows/test-pitch-tracker.yml:180` (`faust ... -t 600`). In run 40178097047 (job 121123067162) it starts at 08:49:09Z and the runner reports a shutdown signal at 08:58:26Z. In run 40180595931 (job 121133589959) it starts at 09:40:29Z and the signal arrives at 09:49:41Z. Both kills come about 9.2 minutes in, before the 10-minute faust `-t` timeout can fire. The patch that generates the variant is `tools/pitchtracker-render/variants.py:9` (`den = max(1e-9, sqrt(smoo(x*x) * smoo(d*d)));`, 2 occurrences). base, coarse-gate and corr-tau-0.02 finish codegen and render in about five minutes on the same runner image.
- Matrix: commit 7783adc2 removed `energy-norm` from the render matrix. At HEAD 47d0af89 the matrix is `[base, coarse-gate, corr-tau-0.02]` (`.github/workflows/test-pitch-tracker.yml:153`).
- Witness: dispatch 1792928612933-3805-f00a044d7798ebc2 (session verify-defect-pitch-render-energy-norm-compile, in .gm/exec-spool/.dispatch-ledger.json). Literal `energy` over `.github/workflows/**` matches 0 lines in 22 files. Positive control: dispatch 1792928613539-3806-41fde61ac81250c2 (same session) finds `energy-norm` at `tools/pitchtracker-render/variants.py:9`, so the search sees the token where it exists.
- Verdict: stale. No workflow names the variant, so the job cannot run on main and cannot be red. The energy-norm patch stays in `variants.py`, outside the matrix.
- Clearing action before energy-norm is added back to the matrix: a CI run of the variant that reaches its render step inside the job window, with the codegen time read from that run's log.

## Judge revision: unvoiced cents, 2026-10-25 (row defect-sine-2093-judge-unvoiced-cents)

- Change: `tools/pitchtracker-render/judge_maxtrack2600.py`, sha256 `2286419c29c00187c21a243dcf00a99234bc4ead561194a926bdf0c230339480`. An unvoiced settled value returns the UNVOICED marker instead of inf; a pair of unvoiced results is a zero move (the R5 null rule of `docs/witness/tracker-ceiling-margin-pair-prereg.md`); a mixed pair still fails. Other checks unchanged.
- Registered verdict: defect-sine-2093-subharmonic (RESULT REJECTED S1,R1-no-peak,R2,NR) stays on the scratch judge, sha256 2a5b2c32 (verify dispatch 1792927677862-3658-7ff450bdbd367275). It is not re-judged, and no pre-registration or pinned hash changes.
- Witness: dispatch 1792931940283-4172-8c218f0c6b2bfeb2 (session verify-defect-sine-2093-judge-unvoiced-cents), the new judge on the pt-maxtrack artifacts of CI run 40187702631 (sha 7ae889a5): R5 PASS with sine_55.69 unvoiced; RESULT REJECTED S1,R1-no-peak,R2,NR. This is a fix witness of the new judge, not a registered verdict.

## Metronome beat pad: red flash, 2026-10-25 (row metronome-red-flash-brief)

- Change: `src/control/apc_leds.h`. The current beat pad turns red only for `kBeatFlashMs` (100 ms) after each beat edge, then shows its normal colour. Shuffle blink and gate-mod colours are unchanged.
- Witness: CI for `ae38d08b` (build-binary and build-image success), read by verify session `verify-metronome-red-flash-brief`, dispatch `1792934651896-4262-df1e901ecd1f5ab`.
- Not yet observed on the device: the image is not deployed to the Pi.

## Metronome beat pad: 16-beat colour cycle, 2026-11-08 (orchestrator dispatch, 16-beat metronome)

- Change: `src/control/apc_leds.h` `kMetronomeStates` is a 16-entry table indexed by Link beat modulo 16 (`kLinkQuantum`), in four stages of four beats: red over black, red over green, red over yellow, green over red. `tools/loop-quantization-sim/led-flash-schedule.js` checks the owner spec and asserts exactly one invisible tick, at beat 0: beat 15 leaves a red background that the red flash at beat 0 matches, so no send is made. Commit `4bc3b73b`.
- Witness, CI: build-binary and test-loop-sim success on `4bc3b73b` (runs 42479784546 and 42479784459).
- Witness, local: `led-flash-schedule.js` PASS, 15 of 16 beats visible, NOT visible: beat 0; `--assert-no-fix` PASS; `ci-contract-check.js` PASS; the constexpr table compiled with `g++ -std=c++17` and static_asserts, `metronomeStateFor` wraps at 16.
- Witness, device: `aloop-aarch64-musl` of `4bc3b73b` (md5 `8d7b2fe8726aa3211bf6e4571f4ebe22`) hot-deployed to `/opt/aloop/aloop` after the looper gate read empty twice (rec 0, play 0, levels 0, wraplen 1, master_len 0, recorded_beats 0), then one `rc-service aloop restart`. Link re-joined 15 s after restart. 32 consecutive `beat_pad_mark` marks, seq 58 to 89, table match 32/32. Stage changes: index 4 background 0 to 1 (seq 65 to 66), index 8 background 1 to 5 (seq 69 to 70), index 12 background 5 to 3 (seq 73 to 74). `late_ms` max 0.389, min 0.
- Invisible tick on device data: seq 77 (index 15, flash 1, background 3) is followed by seq 78 (index 0, flash 3); the previous background (3) equals the flash (3), so the pad shows no change at beat 0.

## Metronome beat pad: Link-only clock, black gap, deployed db823c7a, 2026-11-09

- Change: `src/control/apc_leds.h` `beatPadVelocity` is a pure function of the Link beat and tempo; `src/control/midi.cpp` `beatPadClockFrom` gates on the Link object with tempo above 1, not on peer count or the take. Flash edges no longer follow the take index. A 15 ms black gap precedes a flash whose colour equals the lit background (beat 0). Commits 51d510cd, 4962b704 (harness window), 3b856659 (33 ms poll cap).
- Witness, join reproduction on 4bc3b73b (before the change): peer count 1 to 0 at 14:18:26.109 (synced false), STALL 1592 ms, host probe joined at 14:18:32.6, RESUME at 14:18:33.129. Logs: `.gm/witness-out/ledbeat-join-repro-*.log`.
- Witness, harness (CI test-led-beat-pad run 42489333311): visible 16/16, flashes 16/16 and backgrounds 16/16 sent, join 16/16, leave 12/12, dense check 0 mismatches over 25198 samples, max flash-start error 0 us; `--no-gap` fails as the control.
- Deploy: `aloop-aarch64-musl` of CI run 42489402966 (commit 3b856659), md5 `db823c7a7a2663a414b41da6fdc87604`, copied to `/opt/aloop/aloop.new`, moved to `/opt/aloop/aloop`, one `rc-service aloop restart`. Rollback copy `/opt/aloop/aloop.rollback` md5 `8d7b2fe8726aa3211bf6e4571f4ebe22`. The restart cleared looper takes 1 and 5 (owner-approved; no other take existed).
- Witness, device after restart: `md5sum /proc/<pid>/exe` = `db823c7a7a2663a414b41da6fdc87604`; loopers rec 0, play 0, wraplen all 1, stateflags all 0, master_len_samples 0, recorded_beats 0.
- Witness, 32-beat telemetry (seq 71 to 102, 120 BPM): table match 32/32; late_ms max 0.002; visible 32/32. Index 0 is visible through the black-gap rule (inferred from the send path, not observed on the APC: the telemetry reports flash marks only). Log `.gm/witness-out/ledbeat-32beat-new-db823c7a-20261109.log`.
- Witness, join: probe numPeers 1 at 08:06:20.231; Pi peers 1 to 2 at 08:06:20.559; 120 marks seq 197 to 316 with 0 seq gaps, 0 index breaks, no STALL; leave at 08:06:56.466 with the flash continuous. Logs `.gm/witness-out/ledbeat-join-new-db823c7a-20261109.log`, `ledbeat-join-probe-new-db823c7a-20261109.log`.
- Not observed: the physical APC LEDs.

## Status JSON buffer headroom, 2026-10-25 (row telemetry-status-json-buffer-headroom)

- Change: `src/control/telemetry.cpp`, status buffer 8192 bytes with an overflow guard (commit `a3016211`).
- Witness: live status reply from the deployed build (sha256 `76e844a9`, CI build of `ae38d08b`), rendered length 1979 bytes, valid JSON, verify dispatch `1792939127238-4456-7f26503382a48bc3`.

## Writer-lock check counts committable changes, 2026-10-25 (row writer-lock-check-counts-untracked-gm-state)

- Change: gm-mcp `fe30b69`. The writer_lock check excludes gm runtime state under `.gm` and `.agentplug`, so a clean checkout is no longer reported as not_clean.
- Witness: verify dispatch `1792942081993-1411264-0b02732382860cc3` (gm ledger), dirty=8 with `.gm` excluded.
- Closing witness in the mc-420 ledger: verify dispatch `1792942580175-4543-f843ee191d16e3d3`, the gm-mcp build-verify run `40206423906` read as success.

## 192.0 Hz constant: producing path, 2026-10-25 (row defect-pin-192-dsp-source)

- Path: the refine of the 60 Hz fallback's 3x candidate in `effects/pitchtracker-src/pitchtracker_ac.dsp`. Lraw = L0 = 266, K = 16, and delta saturated at -1 by the clamp at line 112, so refinedLag = 250 (line 114) and refinedFreq = 48000/250 = 192.0 (line 115). This is the lower edge of the refine window, not a measured vertex.
- Witness: DawDreamer sub-block trace, bash dispatch `1792949738637-4781-6405c0062d80be0f` (ledger-confirmed, session verify-pin-192-dsp-source), kernel `heclgang/pin192-subblock` v1.
- Block-end sampling misses the 192.0 flicker on `violin_high_sulE_C7E7` and `xylophone_run_C7B7`. That is the same sampling defect as render-voiced-count-block-end-sampling.

## Clamp parent, re-scoped, 2026-10-25 (row defect-tracker-value-clamp-60-192-parent)

- Recorded as re-scoped, not as a fix. The tracker still emits the 60.0 Hz floor and the 192.0 Hz constant; the shipped DSP is unchanged.
- Both children are closed: `defect-minTrack-floor-settle-unpitched` (known limitation) and `defect-pin-192-dsp-source` (producing path confirmed on three files).
- Witness: bash dispatch `1792949980026-4793-bd58dee1cc495650` (session verify-clamp-parent-children-closed), reading both children as resolved in the mc-420 prd log.

## Empty closing publish, 2026-10-25 (row publish-on-origin-empty-close-commit)

- Change: gm-mcp `b574595`. Only a non-closing empty publish is refused as nothing_to_publish, so a closing publish carries its row.
- Witness: probe dispatch `1792942166762-1411264-fe64b425b4997d36` (mc-420 ledger).


## Creation target held until the impose is consumed, 2026-10-26 (row defect-rb3-link-target-fold-origin-drift)

- Decision: the audio thread does not use the Link target between master creation and the first controlTick that consumes the creation impose. Consumption is observed as a change of `linkSnap.rebaseSeq`. Until then no idle snap, trim or join runs from the pre-impose target.
- Why: the impose is queued off the audio thread and applied only by LinkBridge::controlTick at kControlLoopHz 5, so the snapshot's loop quantum and session timeline are both stale for up to 200 ms. A pre-impose target offset by about one beat (archive#creation-impose-window).
- Rejected: folding a pre-impose target on the 128-beat capture path when the snapshot quantum differs from recorded beats. That fallback is wrong for rb not dividing 128 and was not reached once the target is held.
- Witness: pending the verifier lane (verify-defect-rb3-link-target-fold-origin-drift), six restarts, origin within 64 samples for 10 s.

## Pre-registration: high-grid pure-tone gate, 2026-10-26 (row defect-2093-grid-ext-low-register-regression)

- Scope: this row only. Parent: defect-sine-2093-subharmonic (Verdict v2, REJECTED, commit 27c923ad). Its clearing action asks for a confidence gate above 1581 Hz, pre-registered before any render.
- Evidence before this text (no render of a gated variant exists): (1) the local harness reproduces the CI raw values of Verdict v2 for the shipped tracker to 0.1 Hz (sine_2093 700.244, vibraphone_mid_C5B5 556.386, xylophone_run_C7B7 268.156, piano_high_C7 349.051, marimba_mid_C5B5 590.431, oboe_mid_C5B5 295.085, flute_trill_high_C7 1128.762, crotale_high_C7 1358 raw voiced). (2) On this host, faust for the candidate and for the candidate with maxRawHz reverted to maxTrackHz both stop on faust's 120 s SIGALRM, so CI is the only compile witness. (3) A scratch numpy model of the 16 high candidates (not committed) shows a correlation-only threshold cannot separate the pure sine (correlation 0.9998 at lag 23) from the listed files, whose high-candidate peaks reach 0.99 median and 1.00 maximum. (4) The same model at the half-period lag int(48000/(2f)), tau 0.02, separates them: sine_2093 at -0.992 on every block; the least negative high-candidate peak of any listed file is -0.978 (xylophone_run_C7B7, 2417 Hz); no listed file admits a high candidate at or below -0.985.
- Candidate: docs/witness/pitch-2093/pitchtracker_ac_2093g.dsp, sha256 ccde00d1188f9a6a88205a562e20b8dd59338e2de5799058961a6e786548ec58, generated from effects/pitchtracker-src/pitchtracker_ac.dsp as the v2 candidate with one change: each of the 16 grid candidates at or above 1581.12 Hz is accepted only when isPeak holds and corrAtLagVarTau at lag int(48000/(2f)), tau 0.02, is at most pureToneCorr = -0.985. The output clamp stays maxRawHz = 4200 (S1 needs outputs above 1500 Hz). maxTrackHz 1500 still bounds promotion.
- Variants (CI workflow pitch-2093-render, matrix base, cand, cand-tau01, gated, gated-tau01). gated-tau01 is the gated file with tauFor and both correlation taps at 0.01.
- Rules, fixed before any render. The rules read the pin-rule fields settled_hz and voiced_blocks (commit 0e3d6f6c).
  - S1: sine_2093 settled within 50 c of 2093.005 Hz in gated AND gated-tau01, with voiced_blocks above 0.
  - L (row acceptance): for each of vibraphone_mid_C5B5, piano_low_A1, xylophone_run_C7B7, marimba_mid_C5B5, oboe_mid_C5B5, cymbal_inharmonic, crotale_high_C7, gated settled_hz within 5 c of base (both 0.0 counts as no move; one 0.0 fails) and voiced_blocks identical to base.
  - R5: sine_55.69, sine_110, sine_220, sine_440 and sine_1000 in gated within 1 c of base, voiced_blocks identical.
  - Report only, not judged: every other corpus file, including flute_trill_high_C7, piano_high_C7, glockenspiel_high_C7, flute_high_C7, violin_high_sulE_C7E7 and xylophone_roll_AM_C6B6.
  - Verdict: ADMIT when S1, L and R5 pass. Otherwise REJECTED with the failing rule names. Thresholds are not changed after a run. A REJECTED candidate needs a new pre-registration before its next render.
- Judge: tools/pitchtracker-render/judge_2093_gated.py over the settled-<variant>.json artifacts of one CI run.
- Known limits: the 0.985 value is a midpoint chosen from a model with a first-order high-pass approximation, so CI is the authority. L also tests whether the unchanged output clamp moves listed files; a failure there is a clamp finding, not a gate finding.

## Verdict: high-grid pure-tone gate, 2026-10-26 (row defect-2093-grid-ext-low-register-regression)

- Witness: CI run 40287012251 on fae40a99 (pitch-2093-render, five variants, all success). Judge tools/pitchtracker-render/judge_2093_gated.py sha256 8a655b13bd933ab1047cfbfde29130c83b342e39967b2af75d058e8cb6f643b6, run on settled-base.json, settled-gated.json and settled-gated-tau01.json (verify dispatch 1793002465907-4551-986479cc6c80d77a, session verify-defect-2093-grid-ext-low-register-regression). Base reproduces the Verdict v2 raw values, and the pin-rule fields are read.
- S1 PASS: sine_2093 2092.38 Hz at both taus (-0.52 c).
- L FAIL: xylophone_run_C7B7 572.99 to 604.33 Hz (+92.20 c, voiced 748 to 736); vibraphone_mid_C5B5 568.08 to 569.72 Hz (+5.01 c, voiced 3378 to 3309, over the 5 c bound); crotale_high_C7 voiced 1282 to 1294. piano_low_A1, cymbal_inharmonic, marimba_mid_C5B5 and oboe_mid_C5B5 do not move.
- R5 PASS: sine_55.69, sine_110, sine_220, sine_440 and sine_1000 do not move.
- Verdict: REJECTED under L. The gate is not shown to isolate the listed files.
- Finding outside the registered gate: the candidate's pickFundamental chain omits the base mid isPeak(c(65.4), c(62.64), c(60.0)) -> 62.64 Hz. Found by diffing the candidate against base; the pre-registration does not mention it. Filed as its own row.
- Clearing action: a v2 candidate needs its own pre-registration, written before its render, that (a) restores the 62.64 Hz mid and (b) states whether the output clamp maxRawHz 4200 is kept. The row stays open; nothing is admitted.

## Pre-registration v2: restored 62.64 Hz mid, 2026-10-26 (row defect-2093-candidate-drops-62-64-mid)

- PRE-REGISTRATION v2, written before any v2 render (session drain-defect-2093-candidate-drops-62-64-mid).
- Candidate v2 = docs/witness/pitch-2093/pitchtracker_ac_2093v2.dsp: the gated candidate pitchtracker_ac_2093g.dsp (sha256 ccde00d1) plus one inserted line restoring base's step `ba.if(isPeak(c(65.4), c(62.64), c(60.0)), 62.64,` before the floor, and one closing paren. Expected v2 sha256 74198abbd954b48553ef72af1c66b62547e07b114e212695ddd0314ab1f0b0eb.
- C0 (live, before render; dry run dispatch 1793002786524-4592-2de89ad3fd6df053): pickFundamental steps with pick below 1581.12 Hz are identical to base, 38 of 38 including 62.64 (cH read as c); paren balance 0; floor line identical. PASS.
- Output clamp: maxRawHz = 4200.0 STAYS (decision). maxTrackHz 1500.0 unchanged. Reason: the registered change is the grid extension plus gate, the clamp is part of it, and changing it would be a second change.
- Render: one CI run of pitch-2093-render.yml, matrix base, gated, gated-tau01, v2, v2-tau01. base and gated are re-rendered in the same run as the reference for v2.
- Judge: tools/pitchtracker-render/judge_2093_v2.py sha256 a7e915e83b72d5dac6131e3650aa7849ac9561c6d3fb36c49cb7bcb93b671367. Self-test in scratchpad: absent root REFUSED exit 2; equal tables ADMIT exit 0; one injected base-file move REJECTED MID2 exit 1.
- Thresholds, fixed now: S1 sine_2093 within 50 c of 2093.005 Hz at v2 and v2-tau01, voiced > 0. L the seven listed files within 5 c of base with equal voiced_blocks (v2). R5 five sines within 1 c of base with equal voiced_blocks (v2). MID2 the files that move versus base in v2 (|cents| > 1 c or voiced differs), minus those that move in gated, must be empty. MID1 is reported (v2 versus gated), no threshold.
- Row witness: C0 PASS, CI green on the v2 sha, judge output with MID2 PASS names the leader. S1, L and R5 verdicts go to parent defect-2093-grid-ext-low-register-regression and do not decide this row.
- Leader H1: restoring the mid adds no base-file move beyond the gated candidate's own (MID2 PASS). Rival H0: it adds one (MID2 FAIL); an H0 witness binds no row, files an unknown, and the row stays pending.
- Thresholds are not changed after the render.

## ADR-026 — One shared phrase length sets every device's loop turnaround (2026-10-26, phrase-length-and-quantum-alignment)
Decision: every device's loop turnaround uses one shared phrase length in beats (the master phrase), never the device's own take length. The carrier is OPEN: Link has no field for it, so the device half waits on a carrier decision (PRD row phrase-length-and-quantum-alignment).
Why: Link carries tempo and the beat origin only. Each peer passes its own quantum to beatAtTime and phaseAtTime, so a device quantum built from its own take gives a different turnaround for the same session.
Evidence: Link-3.1.3 include/ableton/Link.hpp:269, :281, :342 (quantum per call); include/ableton/link/Timeline.hpp:92-94 (tempo, beatOrigin, timeOrigin only); include/ableton/link/SessionState.hpp:37-40. Device: src/main.cpp:186-187 (quantum = cmd/recorded_beats, fallback kLinkQuantum) and src/link/link_bridge.cpp publishSnapshot (loopPhaseMicroBeats per device). The standalone sim case that showed this (master phrase 4 beats, slave loop phrase 2 beats from its own take) failed on the model, ran in no CI step and was removed in the 2026-11-22 YAGNI sweep.
Alternatives rejected: encoding the phrase into Timeline.beatOrigin or timeOrigin (no peer convention, and it breaks the origin = record-press-sample rule); a new UDP port (aloop binds 20808, 4445 and 4446 only); the absolute 128-beat phase (shared, but it does not carry the phrase length).
Revisit if: the Link SDK gains an application-state field, or the owner picks a carrier (a wire change that also touches esp-idf-link). The local phrase override seam is built with that carrier, not before.

## ADR-034 — The first loop's phrase turnaround sits one loop before the record press (2026-10-26, first-loop-phrase-offset-by-loop-length)
Decision: when the first loop is created with length L beats, the Link beat origin is imposed at (record press - L), so the phrase turnaround is one loop before the press. The loop grid origin (DSP phase 0) stays at the press.
Why: the owner's final phrase model. Each recording folds to one shared phrase, and the first loop defines where that phrase starts.
History: before 91117013 (2026-10-24) the Link origin was imposed at the creation block (finish), with DSP phase 0 at the same block, so both matched (turnaround at finish = press + L). 91117013 moved the Link impose to the arm press (apc_grid noteRecordArm, link_bridge recordArmMicros) and 38eeb13f set the DSP phase to the take span mod loop length, so both sit at the press. Nothing in those commits applied the loop-length offset.
Evidence: src/dsp/audio_thread.cpp master creation block (requestPhaseImpose at press minus loopMicros, loopMicros = masterLen / sampleRate); tools/loop-quantization-sim/first-take-phrase-offset.js (2, 3 and 4 beat first takes, Link beat at press equals L mod 16); world.js impose at masterArmMs minus loop length.
Sim finding fixed with it: the sim's awaiting-rebase check read the live session rebaseSeq while the target read a held snapshot, so a stale target could trigger a join snap. The snapshot now carries rebaseSeq (link.js audioRead) and the check reads it, as the device does (linkSnap.rebaseSeq).
Revisit if: a peer with a different phrase length needs the turnaround on the shared phrase (the phrase row), or the Link SDK rounds forceBeatAtTime to the quantum so that the absolute beat is not kept.

Amendment 2026-11-09 (owner decisions 1 and 2, approved):
- A first loop on a clean bank sets the Link tempo even when peers are present. `src/control/apc_grid.cpp` drops the peers gate; `setsSessionTempo` is `firstLoopOnCleanBank` (no other looper holds content). The tempo stays owned until the last loop is cleared. The loop length equals the recorded length exactly, at the solved tempo (`deriveTempoQuant`: bpm = beats * 60 / seconds).
- The phase origin is the record press as the audio thread sees it: `src/dsp/audio_thread.cpp` records `CLOCK_MONOTONIC` at the arm block (`armMonoOfLooper`, `lastTakeArmMono`) and anchors the impose there, replacing the control-thread press time. The impose is still requested at creation, because the beat label needs the loop length, which is known only at finish. What moved to the press is its anchor.
- The ADR-034 relabel is kept: the Link beat at the press is L. The owner decided this because the ESP realign change carries the new origin to the gear, so dropping the relabel would remove the label alignment the gear needs.
- Sims: `first-take-phrase-offset.js` checks tempo owned, loop length and the press beat, with `--legacy-peer-gate` as the control. `phrase-rebase-backwards.js` adds first-loop relabel rows, which the shipped guard passes (183/183) and the old guard controls fail (direction-blind 22 false, stale-hold 22 held back).

## ADR-035 — Status-field semantics are host-verified; the four phrase verifiers stay device-only (2026-11-06, item11 phrase-gap drain, gaps 38/52 and 76)
Decision: gaps 38 and 52 close with a host-side verifier at test/status-fields-verify/verify-status-fields.js. It feeds recorded replies (test/status-fields-verify/fixtures/positive/esp-20813-reply.json and aloop-status-reply.json, provenance in fixtures/provenance.json), asserts the 20813 and aloop field types, asserts the 20813 single-line JSON reply ends in a newline and stays under 1024 bytes (the aloop payload stays under the 8192-byte bound of src/control/telemetry.cpp), asserts the poll is query-only, and distinguishes the two playing fields. aloop link.playing is the LOCAL transport flag (src/control/telemetry.cpp:126,143 -> src/dsp/audio_thread.cpp:816 -> src/link/link_bridge.cpp:160,213, g_localTransportRunning); the ESP 20813 top-level playing is the Link SESSION isPlaying (docs/LINK-MESH-TESTING.md:165-172), false on the device because both trees call enableStartStopSync(false) and src/ contains no setIsPlaying. They are NOT the same quantity; equality is never required. CI runs one positive control and seven negative controls that each genuinely fail the verifier (test/status-fields-verify/run-controls.js).
Gap 76 decision: test/hardware/verify-two-device-sync.js, verify-quantization.js, verify-transport-stays-running.js and verify-peer-follows-loop.js are DEVICE-ONLY. The gate that keeps them out of CI is the hardware-verifiers job in .github/workflows/test-status-fields.yml: its invocation step carries an if condition requiring event workflow_dispatch and the boolean input run_device_verifiers=true (default false). Push CI runs only test/status-fields-verify/check-hardware-verifier-names.js, which asserts the job names all four scripts, that the four files exist, and that the gate is present. No device verifier executes in push CI and no device execution is claimed.
Why: the four verifiers open Pi SSH, UDP 4445/4446, MIDI 9401 and Link peers, so a hosted runner cannot stand in for the mesh. The status-field verifier needs only recorded replies plus read-only source inspection, so it belongs in CI. A CI job that merely names the four scripts is a gate, not a hardware witness.
Evidence: test/hardware/link-mesh-status.js:4,31,76,91 (query and two playing printouts with zero assertions); src/control/telemetry.cpp:126,143; src/link/link_bridge.cpp:59,160,213; src/dsp/audio_thread.cpp:816; docs/LINK-MESH-TESTING.md:31,66,165-172; test/hardware/run-all-verifications.js:22-28 (device-only local runner); .github/workflows/README.md:7 (no hardware job); recorded 20813 values in .gm/witness-out/period2-hot-deploy-20261105.txt:13 and the recorded aloop status reply in .gm/witness-out/item2-hotdeploy-20261106.txt:6. The CI run id, conclusion and the four-name job verdict are recorded in .gm/witness-out/item11-gap-38-76-20261106.txt.
CI-run clause: the sentence "The change ships with a CI run id whose conclusion is success and a check that the job names all four scripts" belongs to the SECOND sentence of gap-76 acceptance (the run-id and name-check requirement), NOT to the first clause "a workflow or an explicit gated runner invokes the four verifiers". The green run witnesses the name-check job and the status-field verifier, not a device execution.
Alternatives rejected: running the four verifiers on a hosted runner (no mesh, no device, would be a false pass); widening the acceptance to "names the scripts" without the gate (loses the recorded decision); asserting the two playing values must be equal (conflates local transport with the Link session transport).
Revisit if: a self-hosted runner with the real mesh is added, or the device publishes Link session transport (which would need its own decision).

## ADR-036 — Idle bias governs the ~7 ms budget (2026-11-07, owner ruling decision-7ms-invariant-peer-present-engaged-figure)

**Stands for the idle bias.** How far the playback gate may rise is ADR-099, and how a two-period ring is held is ADR-155.

Decision: Owner ruling 2026-11-07 (orchestrator-86), verbatim:

> Owner ruling on the ~7 ms budget: "Idle bias governs (Recommended)". The 7 ms budget applies to non-exempt idle bias, which is 4.95 ms and passes. Engaged wet-effect latency stays exempt per AGENTS.md. A live loopback run is optional, not required.

The ~7 ms budget therefore governs NON-EXEMPT IDLE BIAS ONLY. With a Link peer
present, window 4a measured idleMs medians 4.950 / 4.971 / 4.960 ms before /
during / after a take, i.e. 4.95 ms nominal, which PASSES. The headline ~7.6 ms
engaged figure includes the engaged free-transpose wet stage, whose own
algorithmic latency AGENTS.md exempts. A LIVE USB audio loopback capture with a
peer present is OPTIONAL and is NOT required to close decision-7ms-invariant-
peer-present-engaged-figure; no live round-trip was run for this decision.
Devices stay frozen; this ADR records a decision, no device work.

Why: the two quantities answer different questions. Idle bias is the non-exempt
end-to-end figure that the ~7 ms invariant protects; the derived engaged figure
adds a wet-effect stage that the invariant explicitly exempts. Requiring a live
loopback before the owner could decide would keep windows 4/5/6 and any revert
blocked on a measurement the owner has now ruled optional. The row's
acceptance asks for an explicit owner decision naming which quantity governs;
that decision is recorded above in the owner's own words.

Evidence: `.gm/witness-out/window4a-end-to-end-verdict-20261106.txt` (verdict
END_TO_END_OVER_7MS, 29 samples, peerViolations 0 in all three phases,
synced=true, bpm 120, xruns flat at 1, idleMsMedian before 4.950 / during
4.971 / after 4.960 ms, engagedMsMedian before 7.596 / during 7.617 / after
7.606 ms, 29/29 samples over 7 ms). Pre-registrations 8ac272b2 / 50d781d8 and
`test/hardware/window4a-peer-present-latency-preregistration.md`. AGENTS.md:
"Never add audio-path latency: ~7 ms must never grow, even temporarily;
stop + ask first. Exempt: engaged wet effect's own algorithmic latency."
Row `.gm/prd/decision-7ms-invariant-peer-present-engaged-figure.yml`
acceptance: "An explicit owner decision stating which quantity governs the
~7 ms budget (non-exempt idle bias versus the headline derived engaged
figure), recorded in docs/DECISIONS.md with the owner's wording; plus, if the
owner requires it, a pre-registered LIVE USB loopback end-to-end measurement".

CAVEATS, carried forward unchanged: (1) the ~7.6 ms engaged figure is DERIVED
from live telemetry (`latency_bias_samples`) plus the shipped +127-sample
free-transpose constant (63 DUBFX_BS + 64 SOLA read lag), NOT a live USB audio
loopback capture; no live round-trip has been measured with a peer present.
(2) The +51.9-sample ALSA roundtrip rise at peer re-acquisition is a
DEVICE/ALSA STATE EFFECT, additive to the derived engaged figure: parent
pre-registered verdict 25f46b92 (prereg 02c64a78), and a revert to 77bd050c
cannot clear it on source evidence (69e47f66 / peer-path-diff verdict
71adb371). It is not a code-caused latency regression. (3) The ~7 ms value is
an owner-decided budget; no threshold is lowered or widened by this ADR, and
no device verdict is claimed here.

Alternatives rejected: making the derived engaged figure govern (would treat
an exempt wet-effect stage as an invariant breach and keep all device windows
frozen); requiring a live loopback capture before deciding (the owner ruled it
optional, and it would leave the row open on a device action the owner has not
approved); widening the 7 ms budget to accommodate 7.6 ms (a threshold change
after results, forbidden by the row and AGENTS.md).

Revisit if: the owner orders a live peer-present USB loopback capture, or a
future build changes the non-exempt idle bias so that it exceeds 7 ms.

## ADR-037 — Loops land on the nearest power-of-two quant by default; accept-all-beats is a toggle (2026-11-22)

Decision: the default quant list is 0.25, 0.5, 1, 2, 4, 8, 16, 32 and 64 beats.
A non-first loop's finish target is the list value nearest its measured take
length in beats (linear distance). Ties go to the shorter value, matching the
earlier rule that an unintentional late press takes the earlier boundary. The
nearest value is never above the smallest list value at or above the take, so
only values up to the recording are reachable. The first loop is not cut: it
owns the tempo, so its length stays the recorded press-to-press samples and
only its beat count is drawn from the whole-beat powers of two (1 to 64),
choosing the one whose tempo is nearest 120 BPM inside 60-240 BPM. Fractional
counts are excluded for the first loop because `recorded_beats` below one
would break the phrase and Link quantum maths. Accept-all-beats keeps the
previous behaviour unchanged (first loop 1-128 beats, MC-505 fold for later
loops) and is toggled by grid pad 6, lit green for the list and yellow for
accept-all.

Alternatives rejected: cutting the first loop to a list length (it would move
the press-to-press length the tempo is derived from, contradicting the timing
invariant); log-space nearest (a 5.9-beat take would extend to 8 instead of
cutting to 4, losing the "nearest boundary in time" meaning); ties to the longer
value (makes an exactly-on-midpoint late press extend).

Witness: `tools/loop-quantization-sim/exponent-quantize.js` (cut-to-nearest,
ties, first loop uncut, toggle) and its `--all-beats` negative control; the
rule is live on the device only after a hardware witness.

**Amended 2026-12-22 (specs/queue/mc-420.md item 5): a later loop has the exact length, not the nearest whole sample.** One beat of a first loop of 4 beats on 108863 samples is 27215.75 samples; the control side rounded it to 27216, and the loop left the grid by a quarter sample per turn. In an hour on the Pi, four of nine first loops did this: 30 to 38 ms an hour, measured by sound (archive#ko-hour-pi4-2026-12-22). The engine always took a fractional length, so the finish command now carries beats times beat length unrounded, and a loaded performance keeps the fraction. Rejected: trimming the first loop to a multiple of its beats, because its length is the press-to-press length. Cost: such a loop is read between samples on the turns that start between samples (Catmull-Rom, at most 0.5 dB down at 10 kHz). A 3-beat first loop, possible only in accept-all mode, still moves 0.1 ms an hour, because the length is passed as a float. Witness: `test/loop-slip`, 10 minutes per case: 0.00 samples off for 0.25, 1, 2 and 8 beats, seam error at most -88.9 dBFS; with the old lengths 265 to 400 samples off, except for the 8-beat loop.

## ADR-038 — The modal-resonator synth is removed (2026-11-28)

Decision: the instrument no longer ships the 4-voice modal-resonator synth: its Faust source, its LV2 bundle and CI job, its engage gesture, its keybed voices and patch knobs, its zones and telemetry fields, its config key, its lab, its sweet-spot tests, its web-demo mode and its ADRs (016, 018, 022, 024, 025 and the first 026). `dsp/aloop*.dsp` and `effects_runtime*.dsp` lose their extra external input, so the engine has 22 inputs, not 23, and the pre-chain is `pitchStage(dry)*dryGate + dryWet`.

Why: owner request, 2026-11-28, to make the instrument lighter and free the pad. The synth's LV2 process ran only while engaged, so the saving is the bundle, the render buffer, a zone and two telemetry fields, not steady-state CPU.

Record: every removed path is listed in `specs/mc-420-removed-modal-synth.md`; the removed ADR texts are in git history before this commit.


## ADR-039 — Both inputs boot processed-looped (2026-11-29)

Decision: `config/aloop.conf` ships `input1_mode = processed` and `input2_mode = processed`, so both inputs start effected and loopable. Pads 14 and 22 still switch either input to passthrough, and that choice still survives a service restart through `/run/aloop/input_modes`.

Why: owner request, 2026-11-29. Input 1 booting in passthrough was invisible on every controller that cannot light pads 14/22 (most of the newly supported profiles), so a take silently missed input 1. Starting both inputs the same way removes that hidden state.

Record: replaces the input-1 passthrough boot default in the final rig state. A Pi that boots from its own SD keeps its existing `/etc/aloop.conf` until that file is updated or the image is rebuilt.

## ADR-040 — Loopers run in C++ on one shared sample pool (2026-12-01)

Decision: the 20 loopers leave Faust. `src/dsp/loop_engine.cpp` is a line-for-line port of `dsp/loop.dsp` that keeps the same zone names (`looper NN/rec`, `.../play`, `.../writeidx`, ...), so the control surface, telemetry and witnesses are unchanged. Its audio lives in `src/dsp/sample_pool.h`: one arena of 4096-sample chunks, sized by `pool_mb` in `/etc/aloop.conf` (default 35 % of RAM, 8-256 MiB), mapped, populated and locked at start. Every recording surface borrows chunks on the first non-zero write and returns them: a looper on arm, erase and clear-all; a sampler slot on record start and on its auto-trim; a clip export once its WAVs are written. An export starts only if the pool keeps 10 % headroom after it, so it can never starve a looper that is recording. A looper with no chunks and no record gate is skipped for the whole block. `dsp/aloop_pre.dsp` now takes `(in, loopSum, freeXpose, 6 voice pairs)`: 15 inputs, 4 outputs.

Why: owner request, 2026-12-01, to run on a Pi 3B+ / Pi Zero 2 W and then a 32 MB target, with the same functionality. Each Faust `rwtable` reserved 60 s for each looper whether used or not: 220 MiB of tables in the pre-DSP alone, plus 230 MiB of clip-export buffers and 5.3 MiB of sampler slots. Faust has no runtime branching, so it ran all 20 state machines and 4-tap reads every sample. Host measurement (same session, 2 loopers playing, 18 empty): pre stage 9.5 % → 3.3 % of real time; generated pre-DSP 13,259 → 2,851 lines, Faust compile 42 s → 4 s; Faust table memory 220 MiB → 0.37 MiB.

Behaviour changes, both deliberate: erase and clear-all free the audio, so an erased looper can never replay its old take, and a new take never replays the previous take's tail past its own end (Faust kept the stale table). A full pool drops the written samples (telemetry `pool.exhausted`) instead of failing at boot.

Same commit: under Link the read head follows the grid the instant a varispeed punch is released. `varispeedActive` reads the manual multiplier, not `effSpeed`: `effSpeed` also carries the Link tempo ratio, which is never exactly 1.0, so the head kept integrating after release and glided back at the resync rate (227 samples in the sim). Standalone behaviour is bit-identical because there `effSpeed` equals the manual multiplier.

Witness: `tools/loop-engine-parity/run.sh` (C++ engine against Faust `loop.dsp`: −66 dB residual, read head within 0.1 sample, meters exact); `tools/loop-quantization-sim/varispeed-release-link.js` and its `--legacy` negative control; the effect-parity gate and the four granulator harnesses unchanged (granulator measurements byte-identical). Live only after a hardware witness.

Addendum (2026-12-01): the four aarch64 LV2 jobs in `build-lv2.yml` build a `cortex-a53` variant next to the `cortex-a72` one (artifact names suffixed `-a53`), and every deploy path picks the A53 binary and bundles for a Pi 3 (`BOARD=pi3`) and falls back to the A72 artifact when a run predates the variant. Pi 5 (Cortex-A76) keeps the A72 build, which runs unchanged there. `-march=native` and fast-math stay excluded: CI compiles on a different ARM core than the Pi, and fast-math removes the NaN checks the telemetry JSON gate relies on.

## ADR-041 — Sound, clock and tempo start at boot; the network only joins them (2026-12-01, rewritten 2026-12-23)

Decision: nothing on the path to the first audio block, the first MIDI clock byte or the session tempo waits for the network.

- **Boot order.** `main.cpp` starts the audio thread, then at once the local session (`LinkBridge::start`): an Ableton Link object that is not enabled, so it has a clock, a tempo and a phase but opens no socket. The `aloop` service does not wait for autoap, networking or sshd (ADR-095). The ALSA open retries every 100 ms (300 tries, 30 s), logs a miss once a second and stops on shutdown. Boot files: `boot_delay=0`, `disable_splash=1`, `initial_turbo=60`; `quiet loglevel=3` on the kernel command line (`NETBOOT_DEBUG=1` strips `quiet`); `sshd` generates only an ed25519 host key.
- **Joining.** Once a second the control thread reads the interfaces (`LinkMembership`, `src/link/link_network.h`). Link is enabled when `wlan0` has an address and the Link multicast group has a route. Another interface counts only after `iface_wait_sec` (60 s), which now delays nothing else. Two polls without any address disable it. A new `wlan0` address disables it for one poll and enables it again, so every join opens fresh sockets.
- **One local timeline.** The bridge keeps its own copy of the session (`g_ourLine`). The KO clock, the audio thread, the lights and the portal read only that copy; Link is its mirror to the network. With no peer nothing from Link is read back, so joining and leaving cannot move it.
- **Peers** (`PeerMeeting`, `src/link/peer_meeting.h`). Without loops we adopt a peer's session at once. With loops we keep our line, and once the peer count has stood for two control ticks we tell the session our tempo and phase, once per change in the number of peers. After ten ticks (2 s) an agreeing session is followed again, so a tempo a peer turns later still moves everybody. If the session does not agree, because another owner also holds loops, we stay on our own line until it agrees, the peers leave or our loops are cleared; the log says so. Two owners therefore never take turns rewriting each other.

What the order of 2026-07-26 (29d8069b) protected, and still does: Link opened its multicast socket while `wlan0` had no address, and the group membership did not hold, so peers were never found. That needs the *join* to wait, not the session.

Why: the owner asked on 2026-12-01 for sound as fast as possible. The version of that day kept sound free of the network but created the Link object itself only when `wlan0` was ready or 60 s had passed. Until then the KO got no clock and a first loop did not set the session tempo. A peer found late then imposed its phase on playing loops, because only our tempo was imposed back.

Consequence: a device that plays loops now also imposes its phase when it joins a session, not only its tempo. Peers without loops of their own move to it.

Rejected: keeping the wait and running a second clock beside Link until then (two timelines and a hand-over); enabling Link at boot (the race above); imposing our line on every disagreement (two owners would alternate for ever).

Witness: `test/link-bridge/membership.cpp` (policies, TSan), `test/link-bridge/late-peer.cpp` (real Link 3.1.3 against a second Link peer at 133 bpm: three late joins and three losses with loops at 98.4 bpm moved our beat by at most 1.7 us and never the tempo; the peer took ours), `tools/ko-sync/wifi.sh` in `wifi-clock.yml` (the same virtual-time jam with Wi-Fi at boot, never, after 5, 30 and 70 s, and dropped twice, each with a first loop before and after the change). Not measured on a Pi: `docs/PENDING_VALIDATION.md`.

## ADR-042 — One pitch tracker for shifting and pitch lock (2026-12-01)

Decision: `SnacPeriodTracker` (`effects/home/faust/snacPeriodTracker.h`) is the only pitch tracker. It computes the autocorrelation with a 2048-point real FFT instead of a 53-lags-per-block direct sweep, detects every 512 samples instead of 2048, keeps continuity in running sums, picks the longer period when the correlation at twice the period beats the chosen one by 0.01 (octave demote), treats a window as unvoiced below -65 dBFS RMS or 35 dB under a 4 dB/s decaying peak, invalidates after 4 misses, and replaces the old one-eighth-period-per-detection clamp with confirmation: a confident non-octave jump lands at once, an unsure one after 1 agreeing detection, an octave-type one after 2, and the two detections after an acquisition may correct it at once. The audio thread runs one instance on `fin` into `PitchLockGuard` (`src/dsp/pitch_lock_guard.h`, the former inline `extFreqGuardAnchor`, now 16 and 32 corroboration blocks and 0.5 anchor smoothing) and writes `fx/extfreqdet`; `pitchtracker.lv2` is no longer loaded. `multitranspose.dsp` drops its zero-crossing tracker and holds the last tracked pitch while the external one is not applied. The shifter (`soladSnacOctaver.h`) chooses splice points by normalised cross-correlation of the next 32 points instead of a value-and-slope match, fine-aligns within +-8 samples only when that gains 0.003, sizes the emergency crossfade from the fractional period, and reads its 16-tap kernel without per-tap wrapping when it does not cross the buffer end.

Why: owner request, 2026-12-01: faster and lighter for the Pi 3 / Zero 2 W, the most capable single tracker, locking speed must improve, no octave-jump glitches. Measured on the host (archive#pitch-tracker-consolidation): note-change lock through the guard 115 ms (AC, device before) -> 33 ms, p90 237 -> 94 ms; 0 octave glitches over the corpus; accuracy equal to or better than the old SNAC on every reliable file and better than AC except piano median (4.9 vs 1.9 c) and the inharmonic low marimba; tracker cost 252 -> 100 ns/sample; shifter off-harmonic energy -0.8 dB mean, corpus glitches -9 %.

Not done: the `pitchtracker-lv2` CI job, its artifact and the image and netboot staging stay in place, because `serve-netboot-win.js` fails an update when an expected artifact is missing; removing them is a separate change. `tools/dsp-cli/dsp_generated.cpp` was regenerated with the pinned Faust 2.85.9. Live only after a hardware witness (`docs/plans.md` row 36).

## ADR-043 — The music setup is not tied to any device (2026-12-02)

Decision: the software makes no device-specific assumptions. One generic binary is built per architecture (`aloop-aarch64-musl`, and now `aloop-x86_64-musl` for ordinary Linux PCs), and the LV2 bundles are built without `-mcpu`, so every 64-bit ARM board runs the same build. This replaces the Cortex-A72 / Cortex-A53 split and the board-based artifact choice from the ADR-040 addendum; `ALOOP_MCPU` remains for a local single-board build only. The instrument interface is auto-detected (`src/dsp/alsa_device_select.h`): `instrument_device_match` is an optional preference, otherwise the first card with both capture and playback, USB first, never the `audio_device` gadget, otherwise `instrument_device`. An interface that cannot run the configured rate, S32_LE and channel count exactly is reopened through ALSA `plughw`, which converts, so the engine runs at its native 48 kHz on any interface instead of logging "audio will be corrupted". Audio, user-effect and control cores come from the CPU count (4+: 1/3/2, 3: 1/2/0, 2: 1/1/0, 1: 0) in both `main.cpp` and `kernel/rt-tune.sh`, unless `home_fx`/`user_fx` are set. LV2 plugins are instantiated at the configured sample rate instead of a literal 48000. `config/aloop.conf` ships no device names or core numbers.

Why: owner request, 2026-12-02: the music setup should not be specific to certain devices, and every improvement should reach all devices. A generic ARMv8-A build gives up only scheduling tuning, not NEON (mandatory on ARMv8-A).

Rig note: the reference rig no longer pins `AIR 192` by name. If more than one full-duplex USB interface is attached, the lower-numbered card is chosen; set `instrument_device_match` in `/etc/aloop.conf` to prefer one. Unwitnessed: the `plughw` path needs an interface that rejects 48 kHz or S32_LE, and auto-selection needs a cold boot with the rig's cards (`docs/plans.md` row 37).

## ADR-044 — 32-sample blocks, native interface formats and a PREEMPT_RT kernel (2026-12-02)

Decision: the default block is 64 samples (1.33 ms at 48 kHz). The 32-sample default ran on the Pi 3 on 2026-12-02 and was not enough: it was almost fine, and 64 is needed. Every timing that was counted in blocks is now counted in time: the SHIFT fold ramp is 1024 samples at 48 kHz, the loop-direct gate pole is 0.9355 per 64-sample reference block, the pitch-lock guard scales its corroboration counts and smoothing by its update interval, and `MLB` is always master length in microrepeat's own 64-sample units. At 64 samples and 48 kHz all of these reduce to the previous constants. The worker opens the instrument interface before building any DSP: it takes the interface's native sample format (S32_LE, S24_LE, FLOAT_LE, S24_3LE or S16_LE, converted in `src/dsp/pcm_format.h`), its own capture and playback channel counts, and 48 kHz or else 44.1 kHz natively; `plughw` is used only when neither rate is available, so ALSA resamples only then. The chosen rate is published as `activeSampleRate()`, and the control thread, the sampler, the pitch-lock tracker and the LV2 hosts use it instead of a literal 48000. The free-transpose FFI block drops from 64 to 16 samples, so the engaged pitch stage is 80 samples instead of 128 (measured; `kPitchFfiBlockSamples` follows). A PREEMPT_RT kernel is built in CI for every 64-bit Pi (`kernel/`, `build-rt-kernel.yml`) and laid over the stock Alpine kernel by image and netboot builds once a green run exists; `snd-usb-audio` is loaded with `lowlatency=1`.

Why: owner request, 2026-12-02: 32-sample blocks, the lowest interface latency, a fully pre-emptible kernel ("no holds barred"), less pitch-stage delay, and no resampling when the interface can run a supported rate natively.

Not done: the SOLA read offset stays 64 (archive#latency-batch-2026-12-02: 32 regressed a corpus file). The Faust FFI engines keep sample-domain constants tuned at 48 kHz, so at 44.1 kHz their envelopes run about 8 % slower. The RT kernel has not booted on hardware and is in `docs/plans.md` row 38. 32-sample blocks ran on the Pi 3 on 2026-12-02 and were not enough, so 64 is the default. Rates above 48 kHz are reached only through `plughw`.


## ADR-045 — Native vector code on every target, without device-specific builds (2026-12-02)

Decision: hot loops are written so the compiler emits the target's native SIMD (NEON on every ARMv8-A core, SSE/SSE4.2 on x86-64-v2) from one generic build. `effects/home/faust/simdUtil.h` adds GCC/Clang vector-extension helpers (`aloopDot`, `aloopDotAndEnergy`, four-lane accumulators) that lower to NEON or SSE without intrinsics. The tracker's FFT reads per-stage contiguous twiddle tables with restrict-qualified butterflies, its history is mirrored (`2*HIST`) so every window is one contiguous span, and its continuity sums are flat float arrays updated element-wise; the shifter's 16-tap sinc read is one vector dot. The audio thread converts a whole block between the interface format and float in one pass (`pcmToFloat`/`floatToPcm`) instead of per sample and per channel. Device and LV2 builds add `-fno-math-errno -fno-trapping-math` (no IEEE semantics change: no reassociation, no flush-to-zero, no fast-math), and x86_64 builds target `x86-64-v2`, which every x86-64 PC from 2009 on runs.

Why: owner request, 2026-12-02: use every native optimisation the targets offer and make the code SIMD friendly, while ADR-043 keeps one build per architecture. Measured on the host (archive#native-vector-pass): pitch tracker 76.5 -> 57.8 ns/sample with traces identical to the scalar build (0 cents, 0 voicing changes over the 34-file corpus and the synthetic note changes); pitch-tracker and shifter gates pass.

Not done: `-ffast-math` and `-march=native` stay forbidden (AGENTS.md); aarch64 runtime dispatch is unnecessary because NEON is baseline. Unwitnessed on the Pi: the per-block cost on a Cortex-A53/A72 (`docs/plans.md` row 39).

## ADR-046 — Surge XT engine as the keybed synth, 8 dials with a SHIFT layer (2026-12-02)

**Partly replaced by ADR-167 (fifty dials by number, 32 sounds) and by ADR-078 and ADR-128 (where and how far ahead the synth renders).**

Decision: the keybed synth is Surge XT's DSP engine. Surge has no `surge-headless` CMake target; `src/surge-testrunner` builds `surge-testrunner`, which links `surge::surge-common`, the engine without JUCE, GUI or plugin wrappers. aloop links that same library: `tools/surge/fetch-surge.sh` fetches Surge at a pinned commit with only the submodules the engine needs and retargets the one path (`r8brain`) that assumes Surge is the top-level project, and `src/CMakeLists.txt` adds it when `ALOOP_SURGE_SOURCE` is set (`-Wall` is kept out of Surge's tree, whose libraries build with `-Werror`); without it a stub keeps the old keybed behaviour. The synth starts from no factory data (`skipPatchLoadDataPathSentinel`) and builds one patch in code (`src/dsp/surge_synth.cpp`): one Twist oscillator (Surge's port of 16 Plaits models), filter 1, the saturator, LFO 1 into morph, timbre and cutoff, reverb 2 and delay on the two sends. Sixteen controls cover it, eight per layer: engine, harmonics, timbre, morph, cutoff, resonance, contour (amp and filter envelopes from pluck to pad) and space (reverb, then delay); with SHIFT held: filter model (8 types), filter envelope amount, drive, motion rate, motion depth, aux mix, voice (poly, or mono legato with rising glide) and octave. Knobs move each layer's value relative to where it is, so a layer change never jumps. SHIFT plus the LofiFx pad engages it (the gesture freed by ADR-038); turning a synth knob with SHIFT held cancels SHIFT's fold for that hold. The synth output is added to `fin` after the SHIFT fold, so it is recorded, processed by the input effects and audible while SHIFT is held.

Real-time rules: Surge allocates on every note-on (voice node, oscillator state), so rendering runs inside `rtarena::Scope` (`src/dsp/rt_arena.cpp`): while a thread is inside it, `operator new` takes blocks from a pre-faulted, locked region with per-size free lists, and frees from other threads go through a lock-free stack; malloc is never called on that path. Oscillator and effect types are never switched after start-up, because both allocate. On boards with a spare core the synth renders on the user-FX core one block ahead (0.67 ms of key-to-sound delay at 32 samples; the input-to-output path is unchanged), otherwise inline. A load governor times each render against the block period and releases the oldest voice and lowers the voice cap when the short-term load passes 80 % of the synth core (30 % inline), restoring one voice per 2 s of light load, so one build is safe on every board (ADR-043). The engine is built on a normal-priority thread after audio starts, so boot-to-sound (ADR-041) does not wait for it. Telemetry reports `synth` (ready, engaged, threaded, voices, voice cap, load, peak, shed voices, arena fallbacks); config keys `synth_voices`, `synth_core`, `synth_arena_mb`.

Why: owner request, 2026-12-02: replace the old resonator setup with a Surge headless build, no factory data folder, an 8-dial patch whose meaning changes with SHIFT held, as much sound-design range as possible from as few controls as possible. The Twist models alone span virtual analog, FM, additive, wavetable, chords, speech, granular, noise, physical models (string, modal resonator) and drums, and the filter, drive, motion and space dials shape all of them.

Measured on the host (archive#surge-synth-host-bench): every model renders without non-finite samples; 8 held voices cost 6 to 18 % of one x86-64 core per 32-sample block at 48 kHz, particle noise up to 37 %; every dial sweeps both layers without allocation; 1,536 note-time allocations came from the arena with 0 fallbacks. Not measured: the cost on a Cortex-A72/A53, the musl/aarch64 build (CI), and playing it on the rig (`docs/plans.md` row 40).

## ADR-047 — Full-function APC40 mkII and Launchkey MK2 layouts; a held control releases what it pressed (2026-12-02)

Decision: every APC Key 25 function is on its own control on the APC40 mkII, without pages. The clip grid, scene buttons, stop all, track select row and track knobs are the APC Key 25 messages one for one, and Play and Record keep the Key 25's clear all and clip export. The clip stop row is the 8x8 grids' perform row (SHIFT, sustain, export, stop all, clear all, live, octave down, octave up). Record arm, solo, activator and A/B are four keyboard rows in fourths from middle C (C4, F4, A#4, D#5), lit while held, with bank left/right as octave down/up. Pan, Sends and User pick DUB, BUILD and CLOUD, Session is sample rec, and nudge -/+ are half and double speed. Faders 1-8 are FX slots 1-8 in slot order, because a fader shows its value with no ring LED; the master fader is LP slope and the crossfader is absolute pitch. Single-LED buttons are lit on their own track channel (the old style forced channel 1). Device knobs, tempo, cue, metronome, tap tempo and the device/detail buttons stay free: no APC function is left to give them.

The Launchkey MK2 (25/49/61) gets three pad pages, stepped by the upper round button (wrapping 3 to 1; the button is cyan, white or orange per page): loopers 1-16; loopers 17-20, live, the three banks, sample rec, drum rec and microrepeat 1/1 to 1/16; presets 1-10, input 1 and 2 routing, metronome/shuffle 1-4. Fixed controls: lower round button SHIFT, track left gate mod (so it is held over the shuffle page), track right sustain, rewind/forward half/double speed, stop, play (clear all), loop (quant mode), record (clip export). Pots are the APC knobs, faders are FX slots 1-8, the master fader is LP slope, and the 49/61 fader buttons are the eight APC track buttons with their LEDs.

`ControllerSurface` remembers which row a button press matched and sends its release through that row. Before, a pad held across a page change released whatever the new page put under it, which left a looper held (its next press ignored) or BUILD held (every looper press toggling sidechain). Knobs and faders are not latched, so a control at zero still reads as zero. `Xform::PageNext`/`PagePrev` cycle over the pages the table uses.

Why: owner request, 2026-12-02: idealised mappings for the Launchkey MK2 and the APC40 covering every function of the system. Gate mod and BUILD are modifiers held with other pads, so they sit on fixed buttons or are safe to hold across a page change.

Not done: both tables are from public protocol documents and unwitnessed (`docs/plans.md` row 41). The APC40's knob rings stay dark (the host would have to echo values), and its blink is drawn in software, not by the MIDI-clock-synced LED channels.

## ADR-048 — Sound before effects; the sample pool locks after start (2026-12-02)

**Partly replaced by ADR-166 and ADR-173:** only the player's own effects are still loaded. The order, sound before effects, stands.

Decision: the audio loop starts as soon as the instrument interface is open. The LV2 effect hosts (home, user and the two delayverb instances) load on a background thread and join the chain when they are ready; until then the signal passes dry. The sample pool is mapped at start, and a background thread locks it in RAM instead of the constructor faulting it in. stderr `[boot]` lines give uptime seconds for process start, instrument open, sample pool locked, effects loaded, control ready and the first audio block.

Why: owner request, 2026-12-02: the Pi 3 took about 20 s from power-on to sound. Reading the start-up path found two synchronous costs before the first block: `MAP_POPULATE` zeroed and locked the whole pool (35 % of RAM) inside `AudioThread::start()`, and the four LV2 loads ran in the worker before the loop began. Neither change alters block timing or the pool's contents; locking faults pages in without writing them.

Not done: the boot read is unchanged (about 82 MB from the card: kernel 28 MB, initramfs 7 MB, modloop 36 MB, overlay 11.5 MB). The governor is already performance in the RT kernel (`kernel/rt.fragment`). Not changed: the kernel console, because the boot log on tty1 is the only log on a headless rig without serial. Unmeasured on hardware: the seconds saved (`docs/plans.md` row 35).

Consequence: a knob that drives an LV2 control and is moved before the effects load is dropped (`AudioThread::homeFx()` is null until then, and `applyFxKnobTarget` skips it). Pool pages not yet locked fault on first touch; that reaches the audio thread only if recording starts before the background lock finishes.

## ADR-049 — Faster boot-to-sound, full-speed USB interfaces, a playable synth (2026-12-03)

Decision, boot: `main.cpp`'s `mlockall(MCL_CURRENT | MCL_FUTURE)` made the sample pool's `mmap` fault in and lock the whole pool synchronously, so ADR-048's background lock never took the cost off the start path. `SamplePool::init` now maps the pool inside a short `mlockall(MCL_FUTURE | MCL_ONFAULT)` window (only when the process lock succeeded, `AudioConfig::memoryLocked`) and restores `MCL_FUTURE` straight after, so every later mapping is still prefaulted and the background `mlock` populates the pool. `kernel/rt-tune.sh` runs before aloop (`after local`) and waited up to 2 s per CPU for `scaling_governor`; the governor pin now runs in the background with one 5 s deadline for all cores.

Decision, interfaces: a card whose `/proc/asound/cards` long name ends in `, full speed` or `, low speed` (USB 1.1, such as the Behringer UCA222 / TI PCM2902) gets a 3-period buffer at the same `block_size` period (`instrumentBufferPeriods()`, `src/dsp/alsa_device_select.h`); high-speed and onboard cards keep 2 periods. The period stays `block_size` (64) on every device. A device that refuses its buffer is retried at 3 then 4 periods before the next rate. Before, when every setting was refused the worker logged one warning and ran its loop on unconfigured PCMs, so every read failed and nothing passed: the UCA222's symptom in the last test (no audio at all). Now a refused device is closed, reopened and configured again up to 5 times 1 s apart, and if it still refuses the worker takes the audio-down path instead of looping. Each refusal is logged with the step (format, channel count, rate, period, buffer, hw_params) and the ALSA error; each accepted stream logs its channels, format, device channel range, period and buffer; and 3 s after the first block one line gives the capture and playback peaks per channel and the xrun count, so a silent interface shows whether input arrives.

Decision, synth: the contour dial now spans pluck (no sustain), keys (full sustain from about a third of the dial) and pad (attack up to 2 s, release up to 6 s); the default moves from 0.35 to 0.45 (keys: 7 ms attack, full sustain, about 0.5 s release). The sustain pedal holds synth notes (SHIFT plus sustain still only toggles the latch), absolute pitch (CC 52) bends the engaged synth ±2 semitones, and the mod wheel opens its cutoff and timbre. The load governor no longer releases a voice when one voice or fewer is sounding.

Why: owner request, 2026-12-03: improve time to first audio, fix the UCA222 that did not work in the last tests, and make the Surge instrument, audible but "unusably short", as practical and versatile as possible. Measured (archive#boot-pool-synth-2026-12-03): the old default note fell from 0.066 to 0.001 RMS within 0.2 s while still held; the governor could also cut the only sounding note (the archive records the inline limit shedding voices).

Not measured on hardware: seconds saved at boot (`docs/plans.md` row 35), the UCA222 on the Pi (row 42), the synth on the rig (row 40). The UCA222 cause is inferred from its USB 1.1 class and the rig's 2-period buffer; no failing log was available. Latency: a full-speed card's extra period is buffer headroom; the rig's high-speed interfaces are unchanged.

## ADR-050 — Parameters bound before any thread starts; the idle synth skips rendering (2026-12-03)

Decision: every `ParamStore` name (the control map from `/etc/aloop-controls.conf` and `ApcGrid::bindAll`) is bound by `bindControlParams()` in `main.cpp` before the MIDI and audio threads start; `runMidiLoop` binds only if nobody did. Before, the MIDI thread bound them while the audio thread could already be reading the same `unordered_map` (its mutex guarded writers only), a rehash during a lookup is undefined behaviour, and every name not yet bound was retried per block with a `std::string` built on the audio thread (20 loopers x 2 names plus 6 more, some longer than the small-string buffer, so heap allocations). ADR-048/049 bring the first block earlier, which widened that window.

Decision: an engaged synth with no voice and output under 1e-5 for 1 s stops calling `SurgeSynthesizer::process()` and outputs zeros until the next note-on (the event queue is drained first, so the note's block renders). Reverb and delay tails ring out before the skip starts.

Why: owner request, 2026-12-03: take any remaining step that improves the setup's efficiency. Measured (archive#boot-pool-synth-2026-12-03): the engaged idle synth cost 7.5-12.4 µs per 64-sample block on the host, 0.1 µs with the skip; a note after 5 s idle reads full level in its first 100 ms; tails with space 0.9 still ring past 3 s; `surge_bench` PASS with 0 arena fallbacks. Not measured: the Pi saving (a Cortex-A53/A72 runs Surge several times slower than this host).

## ADR-051 — Telemetry is a consistent per-block snapshot; the unused pitchtracker bundle leaves the image (2026-12-03)

Decision: the audio thread keeps writing its working `g_telem`, and at the end of every block it copies it (1,056 bytes, trivially copyable) into a published copy under a sequence lock; `AudioThread::snapshotTelemetry()` retries until it reads a copy no write overlapped. The writer never waits. Before, the telemetry socket and the MIDI thread (several snapshots per MIDI event for LEDs and looper decisions) copied `g_telem` while the audio thread wrote it: a data race, and the cause of the torn replies `despikedSpread()` was written to survive.

Decision: the pitchtracker LV2 bundle, unloaded since ADR-042 and read by nothing (`pitchtracker_dir` was parsed into a config field no code read), is no longer downloaded or staged by `build-image.yml`, `image/lib-boot-tree.sh`, `image/serve-netboot-win.js` or `tools/netboot/refresh-apkovl.sh`, so every boot stops reading it from the overlay. `pitchtracker_dir` and `AudioConfig::pitchTrackerDir` are gone. `build-lv2.yml` still builds it as the ADR-042 CI reference.

Why: owner request, 2026-12-03: remove remaining waste and technical debt that makes sense on architectural grounds, measured or not.

## ADR-052 — The granulator plays from the keybed with nothing recorded, tails off, and follows the sustain pedal (2026-12-03)

Decision: with the granulator latched, `ApcGrid::onKeybedNoteOn` sends every key to the sampler (`granulatorEnabled()` joins `chromaticLoaded()`/`drumLoaded()`), so with nothing recorded the key spawns a live-ring grain voice that `Sampler::_noteOn` already supported but no key could reach; before, the key went to the live pitch shifter and the latched granulator made no sound. Granular voices take an attack of at least `kGrainAttackMinMs` (8 ms) and a release of at least `kGrainReleaseMinMs` (450 ms), or the sampler dials when longer, and keep spawning grains through the release so the cloud fades rather than ending with its last 80 ms grains. A granular drum slot is held by its key (`sustain` with its note) and released on key-up; before, its gain target was only cleared by the plain renderer's end-of-sample check, so a granular drum voice wrapped forever until stolen. The sustain pedal without SHIFT sends `EV_SUSTAIN` to the sampler: a key released while it is down marks its voices `pedalHeld`, and lifting it releases them. A replayed note releases its earlier voice on every granular path.

Why: owner request, 2026-12-03: the granulator "wasn't fun to use from a musician's perspective". Measured (archive#granulator-playability-2026-12-03, `tools/granulator-playability`, CI `granulator-playability.yml`): release tail to -60 dB 20 ms before, 450 ms after; a granular drum hit read 0.1 dB below its held level 3 s after key-up before and below -60 dB after; with the pedal down, 1-1.9 s after key-up read silent before and -0.1 dB after. The four existing granulator harnesses still pass. Latency: none added; the pedal and routing are control-thread events. Not witnessed on hardware (`docs/plans.md` row 43).

## ADR-053 — Status screens: one telemetry-driven model rendered to character LCDs, OLEDs and an HDMI GUI (2026-12-03)

**Partly replaced by ADR-154:** screens draw on the heard beat, not at a frame rate, and HDMI uses KMS page flips.

Decision: `src/display/` turns the telemetry snapshot (`AudioThread::snapshotTelemetry()`, ADR-051) into one `DisplayStatus` (`StatusTracker`: transport word, beat of phrase, tempo, per-looper state/level/progress, modes, one prioritised alert, meter peak-hold) and renders it three ways: text rows for character LCDs (`layoutText`, 16x2/20x2/20x4, six custom characters for bars and looper cells), a compact 1-bit layout for 128x64/128x32 OLEDs (`drawCompact`), and a 320x180 indexed-colour GUI (`drawGui`) integer-scaled onto the framebuffer. Drivers (`drivers.cpp`) speak HD44780 through a PCF8574 I2C backpack, the Crystalfontz packet protocol (CRC-16/X-25, every packet acknowledged within 250 ms, size from the version reply), Matrix Orbital `0xFE` commands, and SSD1306/SH1106 page writes; every driver sends only what changed against a shadow copy. The GUI blits only changed 16x12 tiles and switches the console to `KD_GRAPHICS`. `display.cpp` scans every 3 s (framebuffer with a connected or absent DRM connector, I2C `0x3C`/`0x3D`/`0x27`/`0x3F` on `/dev/i2c-1`, USB serial with Crystalfontz vendor `223b`, a configured Matrix Orbital) and runs each screen on its own detached thread: 256 KiB stack (the process locks memory), nice 10, pinned to the control core, exits on I/O failure so a replug is re-detected. `granulator` joins the telemetry (and its JSON). The image enables `dtparam=i2c_arm=on` and loads `i2c-dev`; `/etc/aloop.conf` gains a `[display]` section.

Why: owner request, 2026-12-03: drive the standard character LCD, USB character displays such as Crystalfontz and common OLEDs, then the same status on HDMI and other screens, so a player without LED controllers can see what is going on, optimised for bottom-line-up-front and nothing beyond what is used. One model and three renderers keep every screen in the same order of importance. A 320x180 canvas keeps the framebuffer path to one 57.6 KB buffer and a whole-number scale (crisp at 720p, 1080p and 4K, readable from across a stage) instead of drawing at native resolution.

Rejected: DRM/KMS dumb buffers with page flips (needs DRM master and a second code path; fbdev covers the firmware framebuffer and the KMS fbdev emulation alike); probing `0x20`-`0x26` for PCF8574 backpacks (MCP23017 GPIO expanders sit there); guessing SSD1306 versus SH1106 (the 2-column offset is not detectable on the bus, so it is a setting); a 40x4 HD44780 (two enable lines).

Measured (archive#displays-2026-12-03): host cost per frame and the protocol byte streams. Not witnessed on hardware (`docs/plans.md` row 44). Latency: none; the audio thread is untouched apart from one bool copied into telemetry.

## ADR-054 — MIDI input is serviced first and never waits on LED output; idle screens refresh at a third of the rate (2026-12-03)

**Partly replaced by ADR-062 (thread priorities) and ADR-154 (when a screen draws).** Input before LED output stands.

Decision: controller ports open `SND_RAWMIDI_NONBLOCK` instead of `SND_RAWMIDI_SYNC`. LED output is written only up to the room `snd_rawmidi_status_get_avail` reports; whatever does not fit stays dirty in the LED shadow and is sent on the next loop pass (`midi.led_deferred` counts it). Per-message dispatch only routes the message; `ApcGrid::pollHolds` (which snapshots telemetry and sets about 20 params) and the LED refresh run once per poll batch instead of once per message, and the latency-trim file is re-read every 250 ms instead of every call. Each poll batch is read before the beat-pad flash spin, not after it. The MIDI thread runs `SCHED_FIFO` at the audio priority minus 5 (90 with the default 95), below the audio thread and the MIDI clock. Telemetry gains `midi`: `events`, `max_input_us` and `max_led_us` (worst time per second spent reading and dispatching a batch, and flushing LEDs), and `led_deferred`.

Decision: every screen loop (ADR-053) waits three frame periods instead of one while the transport is empty or stopped, no alert is raised and both meters are under 0.01. `Canvas::text` writes scale-1 glyphs straight into the pixel buffer when the glyph is fully inside the canvas, and the framebuffer row buffer is allocated once.

Why: owner report, 2026-12-03: MIDI "lacked accuracy when many keys [are] pressed over our controllers". With `SYNC` every LED write drained to the device before the next message was read, a chord lit several pads (more on key-LED controller profiles), and every message repeated the hold poll and LED refresh, so later notes of a chord queued behind the LED traffic of earlier ones; the MIDI thread also competed as `SCHED_OTHER` with the control-core display threads. Owner request the same day: optimise the GUIs where possible.

Measured (archive#midi-batch-and-display-idle-2026-12-03): renders byte-identical before and after; `drawGui` and `drawCompact` about half the time. Not measured: MIDI timing on hardware (`docs/plans.md` row 45). Latency: none added to audio; the MIDI thread stays below the audio and clock threads.

## ADR-055 — The pitch-shifter FFI state is built at start-up and its per-sample path stays small (2026-12-03)

Decision: the 6 poly transpose voices and their shared tracker (`pitch_poly_ffi.h`) and the mono free-transpose shifter (`pitch_ffi.h`) live in one namespace-scope object each (`DubfxPolyBank`, `DubfxMonoShifter`), built during static initialisation instead of as function-local statics built on the audio thread's first block. Each access was a guarded-static lookup whose function also held the one-time set-up, so every call paid a full register save and stack-protector check; the Faust code calls them about 12 times per sample. The 16-sample block processing and the re-engage reset move into separate non-inlined functions, so the per-sample tick no longer carries their register pressure. `dubfx_pitch_confidence_poly` no longer touches a voice. The five per-block stage peaks use a 4-wide abs-max (`aloopAbsMax`, `simdUtil.h`) with the scalar loop's exact NaN and sign behaviour. Clear-all writes `cmd/master_len` and `cmd/recorded_bpm` through their resolved slots (`ParamStore::setBySlot`); `"cmd/recorded_bpm"` is 16 characters, past the short-string buffer, so the old by-name write heap-allocated on the audio thread every block the button was held.

Why: owner request, 2026-12-03: improve processing efficiency or time to first audio wherever possible. A host build run against ALSA's `null` device under callgrind showed the poly voice accessors as a quarter of all instructions with no voice held.

Measured (archive#pitch-ffi-and-idle-engine-2026-12-03): instructions per idle 64-sample block 194.3k -> 143.9k (-26 %); all outputs byte-identical (6-voice and mono harnesses on 4 corpus files, 67 chain-render outputs, effect parity 0 failures). The ~1.5 MB of voice state is no longer constructed inside the first audio block. Not measured: the Pi saving (`docs/plans.md` row 46). Not changed: the per-sample `tan`/`pow` the Faust code computes for the smoothed filter cutoff and the semitone-to-ratio of each voice, about 12 % of the remaining instructions; removing them means changing how the smoothing sounds. Latency: none.

## ADR-056 — Helper threads start outside the audio core's real-time class; the shifter reads one tap outside a crossfade (2026-12-03)

Decision: `worker()` raises itself to `SCHED_FIFO` on the audio core (`setRealtimeSelf`) immediately before its block loop instead of on entry, so the threads it starts during set-up (the LV2 effects loader, the Surge loader, the sampler, USB recorder and clip exporter workers) are created as ordinary time-shared threads with the full CPU mask instead of inheriting `SCHED_FIFO` 95 pinned to the audio core. Equal-priority FIFO threads do not preempt one another, so the effects loader, which runs while audio is already playing, could hold the audio core for a whole plug-in instantiation. Threads that want real time (Surge's worker, the LV2 worker on `user_fx` core, MIDI) still set it explicitly. The clip exporter's idle poll goes from 2 ms to 50 ms (`ClipExporter::kWorkerIdlePollMs`); it only finalises files. The MIDI loop no longer sleeps 2 s per pass when no controller is attached, so `tcp/9401` injection is serviced on a headless or controller-less unit. `EngineSoladSnac::processBlock` reads the passive sinc tap only while a splice crossfade is running; outside it the passive weight is exactly zero, and the active tap alone gives the same value (`+ 0.0f` keeps the sign of an exact zero as the weighted sum did).

Why: owner request, 2026-12-03: make the code more efficient on ARM, use SIMD or other native advantages. The 16-tap `readSinc` is already a vector dot (ADR-045); halving how often it runs is the largest remaining saving in the shifter that changes no output. The thread inheritance was found while profiling: on the `null` device the loader threads sat at FIFO 95 on the audio core and starved.

Measured (archive#arm-native-pass-2026-12-03): engaged `processBlock` (6 voices held, one call per 16 samples) 6,012 -> 5,145 instructions (-14.4 %); 6-voice harness on cello -3.5 % of the whole program; all outputs byte-identical (68 poly/mono harness runs on the 34-file corpus, 66 chain-render outputs, parity 29 cases 0 failures). Not changed: the Faust `tan`/`pow` per sample (ADR-055); compiler flags (ADR-043: still no `-mcpu`, no fast-math). Latency: none. Pi witness: `docs/plans.md` row 47.

## ADR-057 — Shifter and LPC formant work that repeats an identical result is cached or skipped (2026-12-03)

Decision: `EngineSoladSnac::processBlock` keeps the last `log2f` of the grain formant factor, the last `log2f` of the playback scale and the last dry/wet normalisation `1/sqrtf(...)`, each keyed on its exact float input, and recomputes only when the input changes; the inputs hold still between glides, so most samples skip three libm calls. `LpcFormantShifter` keeps its whitening and recolouring filter state in doubled ring buffers (each sample writes twice, reads one contiguous window) instead of shifting 43 floats per filter per sample, and both filters and `reflectionToDirect` stop at the last non-zero coefficient: taps past the analysis order are exactly zero, so the skipped products only ever added a signed zero.

Why: owner request, 2026-12-03: do any optimisations left. After ADR-056 the engaged profile's largest C++ items were the shifter's per-sample loop and, with formant shift on, the LPC layer's state shifts (`memmove` per sample per voice) and its fixed 44-tap loops while the order is often 24 or less.

Measured (archive#shifter-lpc-caching-2026-12-03): 6-voice harness (engage toggling, scale 0.5-2, formant 0/0.3) against the ADR-056 header: clarinet_high_C6B6 -18.2 %, vocal_soprano_range_PD -11.9 %, cello_low_sulC_A2 -9.2 %; device build with 6 voices held, formant 0: per-voice 16-sample block -4.0 %. All outputs byte-identical (34-file poly and mono harnesses, 66 chain-render outputs, parity 29 cases 0 failures). Not changed: the Faust per-sample `pow(2, semis/12)` per voice and the smoothed cutoff `tan(pow(...))`, about 10 % of engaged instructions, which only a `.dsp` change removes (ADR-055); vectorising the LPC dot products, which reorders float sums and so changes output in the last bits. Latency: none. Pi witness: `docs/plans.md` row 48.

## ADR-058 — Surge's default ladder is the Huovilainen 2010 model; in-order ARM boards default to one voice group (2026-12-03)

Decision: the filter dial's first zone (vintage ladder) selects `st_vintage_type3`, the Huovilainen 2010 ladder, instead of the Runge-Kutta ladder (`kFilterModelSubtypes`, `src/dsp/surge_synth.cpp`); the other seven filter models are unchanged. When `synth_voices` is not set, boards whose cores are in-order Cortex-A53/A35/A55 (`/proc/cpuinfo` CPU part `0xd03`/`0xd04`/`0xd05`, `src/dsp/cpu_class.h`) default to 4 voices; others keep 8 on 4 cores and 6 on 2-3. Surge renders voices four at a time in one SIMD group, so voices 1-4 cost about the same and the fifth costs a second group. `build-binary.yml` now runs `surge_bench` at the 64-sample production block on both architectures, threaded with 8 voices and inline with 4, so the ARM cost is read from CI instead of estimated. Rejected: compiling Surge with a 64-sample internal block (`SURGE_COMPILE_BLOCK_SIZE=64`) so one `process()` serves one aloop block: GCC stops on undefined behaviour in Surge's `AliasOscillator` (`dynamic_wavetable` written past its end at block 64), so Surge stays at 32. Not cut: Surge's start-up tables (built-in wavetable mipmaps, sin/cos tables), 11-41 ms on the host on the synth's own loader thread, which does not hold audio.

Why: owner request, 2026-12-03: make the Surge setup as efficient as possible, especially for the Pi 3B+. The default patch used the costliest filter Surge has: the Runge-Kutta ladder alone was 39 % of all instructions with 8 voices held. A Pi 3B+ (4 x Cortex-A53, in-order) has roughly half an A72's throughput per clock on this SIMD code, so 8 default voices would rely on the load governor shedding voices, which cuts notes audibly.

Measured (archive#surge-efficiency-2026-12-03): host, 8 voices held, 64-sample blocks: default patch 216-246 us -> 82-85 us per block; 1 voice 98 -> 30-32 us; `surge_bench` PASS at 8 voices threaded and 4 voices inline, 1,536 arena allocations, 0 fallbacks. Sound: the ladder keeps its cutoff, resonance and drive controls; the Huovilainen model is a different discretisation of the same Moog ladder, so its resonance and saturation differ slightly. Not measured: the Pi 3B+ itself (`docs/plans.md` row 49). Latency: none.

## ADR-059 — The audio thread never waits for Surge; idle and silent synth work is skipped (2026-12-03)

**Partly replaced by ADR-078 (three blocks ahead) and ADR-128 (inline when there is room).** That the audio thread never waits for Surge stands.

Decision: `SurgeSynth::render()` no longer blocks on the worker's semaphore. If the block rendered one period ahead is not ready, the audio thread polls for at most 15 % of a block period (`kLateGraceFraction`, 200 us at 64 samples and 48 kHz), then outputs silence for the synth alone and counts the block in telemetry `synth.late`. The pipeline stays one block ahead, so a late block is 64 samples of lost synth with no added latency afterwards. The gap is faded, not hard silence: the tap showed every digital spike of a core-3 run was the edge of a silent block (archive#pi3-pop-attribution-2026-12-04), so the last delivered block is mirrored under a linear fade-out and the next delivered block fades in. The worker sets flush-to-zero (FPCR bit 24 on aarch64, MXCSR FTZ/DAZ on x86): it is a separate thread, and the mode is per thread. The audio thread no longer wakes the worker while it is idle with no queued events. A send effect (reverb on send 1, delay on send 2) is switched off through `fx_disable` once its send level from the space dial has been zero for 12 s (`kSendTailSeconds`), so the delay, which is off at the default space 0.3, stops running `process_ringout` every block. Both scenes use the serial filter block (`fc_serial1`) instead of the wide one, which ran separate left and right filters for a mono output. `surge_bench` keeps the old blocking wait (`setWaitForWorker(true)`) so its figures still measure the engine.

Why: owner report, 2026-12-03: Surge xruns on the Pi 3B+ even with one note playing. With the blocking wait, any Surge block that ran over the 1.33 ms period, or a worker that woke late, stalled the whole audio thread: loops, inputs and effects xrun with the synth. On an in-order A53 with the previous Runge-Kutta ladder (ADR-058), one voice ran near that limit. Now an overrun costs a synth gap, and the rest of the audio keeps running.

Measured (archive#surge-worker-nonblocking-2026-12-03): host, 64-sample blocks, `costprobe`: 8 voices 82-85 -> 74-83 us, 4 voices about 46 -> 42 us, 1 voice 30-32 -> 24-30 us; callgrind, 1 voice: filter 28.9M -> 14.5M instructions. Held and released envelopes match the previous build within 3 % RMS on 9 patch cases. `surge_bench 8 64 48000 16 1` and `4 64 48000 16 0`: PASS, 0 fallbacks. On the shared host VM the paced probe still reads 8-16 late blocks of 2,989. They line up with hypervisor stalls of 1-4 ms on the calling thread, so a Pi reading is required (`docs/plans.md` row 50). Latency: none.

## ADR-060 — Pi 3 USB host runs on dwc2; RT throttling stays on as a freeze guard (2026-12-03)

Decision: the `pi3` image adds `dtoverlay=dwc2,dr_mode=host` to `usercfg.txt` (`board_needs_dwc2_host`, `image/lib-boot-tree.sh`), so USB host runs on the mainline `dwc2` driver instead of the downstream FIQ `dwc_otg` driver. `validate-image.sh` checks for it on `pi3` and still refuses peripheral mode there. The `pi4`, `pi-cm4` and `pi-zero2` images keep `dwc2,dr_mode=peripheral` for the `f_uac2` gadget; `pi5` gets no overlay. With no UDC, `20-usb-gadget.start` exits at its existing guard. `rt-tune.sh` sets `sched_rt_runtime_us` to 950000 of a 1000000 period instead of -1, on every board. A `SCHED_FIFO` thread that runs past 95 % of a core for a second is paused for the remaining 50 ms. The kernel's per-CPU work on that core then runs, so the box survives. A thread that sleeps every period, as the audio thread and the Surge worker do at normal load, never reaches the limit.

Why: owner report, 2026-12-03: a Pi 3B booting from its own SD card froze completely (needing a power cycle) after the third loop of several tracks, once with one loop playing, on several USB audio adaptors. The host repro (sanitized build, null device, synth notes recorded into 3-8 loops with SHIFT resample, varispeed and erase) showed no memory or undefined-behaviour error (archive#pi3-freeze-2026-12-03). Two whole-box freezes with `dwc_otg` on a 4-core Pi are documented. The FIQ spin lock is taken from an IRQ handler that `threadirqs` makes preemptible, and `kernel/cmdline.txt` sets `threadirqs`. Separately, 6.6-series kernels on the Pi 3B freeze with `dwc_otg` (raspberrypi/linux#6172, open), and Alpine 3.20's `linux-rpi` is 6.6-series; that reporter found `dwc2` resolves it. RT throttling at -1 also turns any overloaded `SCHED_FIFO` thread into a frozen box: per-CPU kernel work such as the page-cache drains behind `mlock` waits forever on a CPU it cannot run on.

Not measured on hardware: `dwc2` takes the USB interrupt on core 0 without the FIQ, so its interrupt load and full-speed isochronous audio through the LAN9514 hub must be checked on the Pi 3B (`docs/plans.md` row 51). If USB audio misbehaves on `dwc2`, the fallback is `dwc_otg` with `threadirqs` removed from the Pi 3 cmdline. Latency: none added.

## ADR-061 — Cores are counted from `/sys/devices/system/cpu/present`; every image starts loopback (2026-12-04)

Decision: `configuredCpuCount()` (`src/dsp/cpu_class.h`) counts the present CPU list and replaces `sysconf(_SC_NPROCESSORS_CONF)` in `src/main.cpp` and the synth start in `src/dsp/audio_thread.cpp`. `boot_tree_apkovl` enables the `loopback` service in the `boot` runlevel and `validate-image.sh` requires it.

Why: on the SD-booted Pi 3B+ the musl build logged `2 CPU core(s): audio on core 1, user FX on core 1`, because musl answers `_SC_NPROCESSORS_CONF` from the affinity mask and `isolcpus=1,3` leaves two CPUs in it. Surge therefore rendered inline on the audio core, and ADR-046's worker never started on any isolated-core board. With the present list the same board runs the `{audio 1, user 3, control 2}` layout and renders Surge on core 3. `.default_boot_services` suppresses the stock services, so `lo` stayed down and the `tcp/9401` MIDI injection socket was unreachable on the device.

Latency: the input-to-output path is unchanged. On boards that now start the worker, key-to-synth sound is one block later (1.33 ms at 64 samples), the ADR-046 design.

## ADR-062 — The MIDI threads run below the USB interrupt threads (2026-12-04)

**Partly replaced by ADR-120:** the USB interrupt threads run at `SCHED_FIFO` 90. The order, MIDI below USB, stands.

Decision: the MIDI input thread runs `SCHED_FIFO` 40 and the MIDI clock thread `SCHED_FIFO` 41, both below the kernel's threaded USB interrupt handlers (`SCHED_FIFO` 50 under `threadirqs`). This replaces the priorities of ADR-054 (input at audio minus 5, clock at audio minus 1). The audio thread and the Surge worker keep 95 on their isolated cores.

Why: owner report, 2026-12-04: the Pi 3B stutters when MIDI is active. USB interrupts are steered to a control core, and both MIDI threads ran there at 90 and 94, so every MIDI wake preempted the handler that completes the audio interface's transfers.

Measured (archive#pi3-midi-priority-2026-12-04): with a CC flood, Focusrite spikes fall from about 890 to 350 per minute with the inline synth and from about 2200-2800 to 1180 on core 3; without MIDI traffic they fall to 186 and 350.

Rejected: pinning the input thread to core 2 (worse, 1611 per minute); raising the interrupt threads (an earlier inline run showed no gain, and it leaves the order wrong for every other handler).

## ADR-063 — A loop wrap crossfades into the take's own continuation (2026-12-04)

Decision: after a take finishes, `LoopEngine` and `dsp/loop.dsp` keep recording the looper input until 243 samples past the loop length. On every later wrap the first 240 samples (5 ms) fade linearly from that continuation to the start of the take, and the interpolator reads the continuation, not the start, for its taps past the end. A cut-back take already holds those samples. A take whose loop length is longer than what was recorded has no continuation and wraps as before.

Why: the wrap was a hard splice, heard as one pop per loop pass with no xrun counted (archive#pi3-loop-seam-2026-12-04). The continuation is what actually followed the last sample, so the join is continuous by construction.

Timing and latency: loop length, read position and grid origin are unchanged and nothing is delayed; the first pass after the finish plays exactly as before, because the read head leads the writes there.

Rejected: fading the loop to silence at both ends (an audible dip on sustained sound, every pass); a pre-roll before the take (it would need to record before the press).


## ADR-064 — The Pi joins any visible `ticker` host and hosts only when none is seen (2026-12-13)

On the bench the mesh linked only when the Pi booted first. Three rules caused it in `src/net/autoap.sh`: a boot-time `ticker` with a higher election key was hosted over, the hold accepted only a lower key, and an AP yielded only to a lower-key BSSID, so a later higher-key host was never joined. A joined station also took over its host after three ticks when that host had the higher key.

Decision: the Pi joins any `ticker` BSSID (its own beacon excluded) seen at boot, during the MAC-ordered hold, or while hosting with no stations attached (checked on the `AP_SCAN_IDLE` cadence). It hosts only when no host is seen. A joined station never takes over. The MAC order only sets the hold length, so the lowest key hosts first when two boot together.

Witness: `test/autoap/election-test.sh` runs the real script against scripted scan results. The new script passes 8 of 8; the HEAD script fails 5 of 8, including a higher-key ticker appearing after hosting starts (expected join). The esp-idf-link side is not changed here.

## ADR-065 — The AP-idle scan runs with hostapd stopped; an empty scan restarts hosting (2026-12-13)

Context: while the Pi hosts with no station attached, the idle scan (every `AP_SCAN_IDLE` seconds) ran with hostapd beaconing. Item 15's review noted that a scan returning nothing while hostapd runs gives no yield, so two hosts could persist.

Decision: the idle scan runs in a window with hostapd stopped and wlan0 set to managed (`scan_with_ap_down`). A `ticker` found in the window is yielded to and joined. No `ticker` restarts hostapd and hosting. The window costs a few seconds of AP downtime per `AP_SCAN_IDLE` only while no station is attached. Every `iw` scan runs under `timeout -s KILL $SCAN_TIMEOUT` (20 s), so a hung scan returns and the loop moves on (`opi-autoap-scan-timeout-2026-12-14`).

Witness: `test/autoap/election-test.sh` passes 16 of 16, including the two hung-scan cases. The case that matters, a ticker visible only with hostapd down, failed on the previous script (3 of 14 failed before the change). On the Orange Pi, the window scan returned 4 neighbour BSS and the restart returned `type AP` (opi-wlan0-scan-window-2026-12-13). Not witnessed: the yield itself on air, which needs a second ticker host.

## ADR-066 — The KO2 is always the MIDI-clock target, and the audio interface only when it is the sole audio interface (2026-12-15)

**Partly replaced by ADR-070 (only plugged-in USB cards count as other interfaces) and by ADR-076 and ADR-079 (what the KO2's capture feeds).**

Decision: `ko2_device_match` in `/etc/aloop.conf` names the KO2 card as it appears in `/proc/asound/cards`. Four rules follow.

1. The KO2 is always a MIDI-clock output when it is present, whatever else is connected. Its card is listed first and is never skipped as a known controller or released as the control surface (`clockOutputCards` in `src/control/clock_routing.h`).
2. The KO2 is the instrument interface only when it is the sole full-duplex audio interface, with the USB gadget (`audio_device`) excluded (`ko2IsSoleAudioInterface`, `selectAudioInterface`). With another audio interface, such as the AIR 192, plugged in with it, the KO2 is skipped for audio and that interface is used, including by the automatic choice.
3. While the KO2 is the audio interface, both inputs are processed-and-looped at boot and on every pad 14/22 press, so passthrough-only does not run. A press then leaves the stored `/run/aloop/input_modes` untouched. The forced state is derived from the card list, not stored, so it ends when the KO2 is unplugged or another audio interface is attached. With the AIR 192 alongside, the stored modes apply as set.
4. The choice follows plug and unplug while audio runs, not only at open. `AudioThread::followInstrumentRoute` runs on the control thread every 2 s (`src/main.cpp`): it opens the standby card there, requires the running shape (rate, periods, channels, sample formats) and stages it; the audio thread swaps it in at its next block and restarts the duplex pair (`src/dsp/instrument_route.h`). A dead handle is marked failed by the audio thread and reopened when its card is back. The forced inputs follow the same card list every 2 s (`ApcGrid::followInputRoutes`). The audio path only loads one atomic per block.

Why: owner request, 2026-12-15. The KO2 plays its own sounds, so a live passthrough of an input routed to it doubles the sound. This record supersedes the first wording, which chose the KO2 ahead of the AIR 192 and forced the inputs whenever the KO2 was present (commits 00489a52 and dda948d9, corrected in 548d7054, 29433724 and bd12ff8f).

Witness: fake device lists. `test/alsa-device-select` 23 of 23, `test/input-routing` 11 of 11 and `test/clock-routing` 5 of 5, covering KO2 alone, KO2 with the AIR 192, and the AIR 192 alone. Rule 4: `test/route-follow` 22 of 22 adds and removes the AIR 192 and the KO2 while the route is live and checks the chosen device after each change. Host cost: a monitor tick with no switch 98 µs (reads `/proc/asound`), the audio-side swap check 0.84 ns per block. Not measured: the ALSA open and configure time, which needs the board. Not witnessed on the board: the card name is unknown until the owner sends its `aplay -l` line, so `ko2_device_match` ships as a commented placeholder (KO2) beside `instrument_device_match`.

## ADR-067 — The instrument waits for an audio interface at boot, and a numeric `hw:N` config is rejected at load (2026-12-15)

**Partly replaced by ADR-068:** a named `instrument_device` does override automatic selection. Waiting at boot and refusing `hw:N` stand.

Decision: with no audio interface open at boot, the audio worker keeps retrying the card list (every 0.5 s, backing off to 30 s while a present card refuses to configure). It adopts the first interface through the same route as ADR-066 rule 4 (`awaitInstrumentRoute` and `adoptRoute`, `src/dsp/audio_thread.cpp` and `src/dsp/instrument_route.h`), so the first open and every later plug or unplug share one path. The old 30 s give-up is gone: audio stays down only until the first interface opens or the service stops.

`instrument_device` and `audio_device` values that name a card by index (`hw:2,0`, `plughw:1`) are rejected at load with a `[config]` line (`rejectCardIndexConfig`, `src/dsp/alsa_device_select.h`). The instrument falls back to automatic selection, and the audio device to `hw:UAC2Gadget,0`. An index moves when a device is plugged in, and the gadget exclusion compares card ids, so an index there would let the gadget be chosen as the instrument. Named ids such as `hw:AIR192,0` are still read, but the selector uses a configured device only when no card is present, so they do not override the match and the KO2 rule.

Why: owner rule, 2026-12-15: devices are plugged in at any time, so a restart must not be needed to start audio.

Witness: `test/route-follow` 36 of 36. It starts with no card and checks five retries with nothing opened; then it adds the AIR 192 and shows audio open without a restart and then follow KO2 and the AIR 192 live. It also checks the `hw:2,0` and `plughw:1` rejections, the logged line, the named id kept, and the audio device fallback. Host cost unchanged from ADR-066. Not witnessed on hardware: a real USB card at boot, and the board run (the owner's `aplay -l` line is still pending).

## ADR-068 — A named `instrument_device` overrides automatic selection, but not the KO2 rule (2026-12-15)

Decision: an `instrument_device` that names a present full-duplex card by its card id (`hw:AIR192,0`) is the instrument. It wins over `instrument_device_match` and over auto selection (`selectAudioInterface`, `src/dsp/alsa_device_select.h`). Three things still hold. The USB gadget (`audio_device`) is never the instrument. The KO2 is never the audio interface while another audio interface is plugged in, even when it is named (ADR-066 rule 2). A named device that is absent falls back to the match and to auto selection.

Why: owner rule, 2026-12-15 (dispatcher item 27). Before this record a configured device counted only when no card was present, so an explicit choice had no effect.

Witness: `test/alsa-device-select` 32 of 32. It covers a named AIR 192 with the KO2 present, a named KO2 with the AIR 192 present (the AIR 192 is used), a named device absent (auto, or the KO2 when it is alone), a named interface overriding a match name and auto selection, and a named gadget being excluded. Not witnessed on hardware: the owner's card names, pending the `aplay -l` line.

## ADR-069 — The image payload comes from the SHA-matched build runs (2026-12-15)

**Replaced by `pipeline.yml`**, which has no ADR of its own: one run builds the binary, the bundles and the images, and every consumer reads one green run. `build-image.yml`, `build-binary` and `build-lv2` are gone.

Decision: `build-image.yml` takes the aloop binary and the LV2 bundles from the `build-binary` and `build-lv2` runs it picks (headSha equal to the built commit, else the newest successful run), and downloads them by run id. It fails the step when either run is missing. It no longer downloads by artifact name: that returns the newest unexpired artifact of the name, which need not be the commit's.

Why: run 49493179042 (edf07d1f) failed in `opi-prime-image` at its payload step, exiting silently about 60 s in, after the `pick` retries. The `alpine-image` jobs of that run logged `binary run: none   lv2 run: none` and built images with no aloop binary and no LV2 bundles, masked by `continue-on-error`. The name lookup for `aloop-aarch64-musl` listed run 49490616721 (898cdf38) first, so the opi image would have carried an older binary. The cause of the CI `none` is not yet confirmed: the workflow grants only `contents: write`, the repository is public, and `pick` swallowed the `gh` error. The change grants `actions: read` and prints the `gh` error when no run is found.

Witness: the edited payload step run locally against edf07d1f's runs: binary run 49491836355, LV2 run 49491836395, download exit 0, `dl/bin/aloop` an aarch64 musl ELF. CI image witness: see the item 18 report.

## ADR-070 — The onboard codec is not a plugged-in interface for the KO2 rule (2026-12-15)

Decision: `ko2_device_match = EP40` in `config/aloop.conf` names the owner's KO2, the teenage engineering EP-40 (card id `EP40`). The KO2 rule counts only USB-attached full-duplex cards (`/proc/asound/cardN/usbid` present) as other audio interfaces, through `pluggedAudioInterfaceCards` in `src/dsp/alsa_device_select.h`. `ko2IsSoleAudioInterface` and `selectAudioInterface` both use it. The onboard full-duplex codec (the H3 `Codec`, card 0) no longer keeps the KO2 from being the instrument.

Why: owner rule, 2026-12-15 (dispatcher item 28). The rule is about plugged-in devices, and the H3 codec is on the board, not plugged in. Before this record the H3 counted as another interface, so the KO2 could never be the instrument on this board, even alone.

Witness: `test/alsa-device-select` PASS. Seven cases are new (a KO2 alone beside the onboard codec is the instrument and the sole interface; no match name; a named KO2; only plugged-in cards count; an AIR 192 beside them; the KO2 beside an AIR 192 is not sole). Against the HEAD header, four of the new cases FAIL (`hw:0,0` where `hw:2,0` is expected). Not witnessed on hardware: the board runs the 5d98f328 binary, which predates the KO2 rule (ADR-068).

## ADR-071 — The control reader binds only the APC Key 25, by name (2026-12-15)

**Replaced by the revision of 2026-12-22 at the end of this entry:** every card with a controller profile and every MIDI interface binds, never the card that receives the MIDI clock.

Decision: `runMidiLoop` (`src/control/midi.cpp`) opens a rawmidi port only on a card that `apcKey25Cards` (`src/control/control_bind.h`) returns. The card must name `APC Key 25` or `APCKey25` in its `/proc/asound/cards` entry, and `/proc/asound/devices` must list a raw midi port for it. The "unrecognised" fallback that opened the first present card is removed. With no APC Key 25 the reader logs one line and reads nothing. An explicit `midi_device = hw:N,D,S` is honoured only when card N is an APC Key 25. Other registered controllers (APC mini, APC40 mkII, the keyboards) therefore no longer bind through `midi_device = auto` or by card.

Why: owner rule, 2026-12-15 (dispatcher item 29). On the board the EP-40 (the KO2) was opened as the control surface on its raw MIDI port `hw:1,0,0` with the "unrecognised" map. The KO2 receives MIDI clock; it is not a controller. The APC Key 25 is not on USB (lsusb shows only the EP-40), so the reader stays idle until it is plugged in and its cable and power are checked.

Witness: `test/control-bind` PASS, seven cases on fake `/proc/asound` trees. The board tree (EP-40 raw port only) binds nothing. An APC Key 25 beside the EP-40 binds card 2 alone. An APC Key 25 with no rawmidi port, an APC mini, and an empty tree bind nothing. `midi.cpp` passes `-fsyntax-only -Wall -Wextra` against an ALSA stub that declares the rawmidi calls. Not witnessed on hardware: the APC Key 25 is not connected.

**Revised 2026-12-22 (specs/mc-420-better-instrument.md item 22).** The rule that mattered was "never open the device that receives the MIDI clock as a controller", not "only the APC Key 25". Binding only the APC left every other profiled controller silent on stage, so a backup controller did nothing. Now `controlCardsToBind` (`controller_registry.h`) opens every card with a raw MIDI port that has a controller profile, matched by USB id and then by card name, and never the card `ko2_device_match` names. The "unrecognised" fallback stays removed: a card with no profile is never read. A MIDI interface (Pisound, class-compliant USB MIDI interfaces, audio interfaces with DIN sockets, the ALSA virtual MIDI card) is read with a DIN keyboard profile that maps every channel to the keybed, so nothing on DIN reaches a looper or a destructive button, and its output is left closed for the clock thread, which sends clock and transport there as it does to the KO. A MIDI interface is never published as the control surface, so its DIN out keeps the clock. Witness: `test/control-bind` (device-agnostic.yml): the EP-40 never binds, an APC mini binds beside it by USB id, Pisound, a CH345 cable and VirMIDI bind as MIDI interfaces, a TR-8S drum machine binds as nothing; `midi.cpp` compiles against ALSA in test-controller-profile.yml.

## ADR-072 — Stall counters witness the instrument reads; `midi_clock = 0` is the diagnostic switch (2026-12-15)

Decision: `telemetry` reports `stalls.readi` and `stalls.writei`, the count of readi and writei calls that block over 5 ms (`AudioThread::Telemetry`, one compare per call on the audio thread). `midi_clock = 0` in `/etc/aloop.conf` does not start the KO2 MIDI clock thread; the default is on, so behaviour is unchanged.

Why: item 30 (dispatcher, 2026-12-15). The EP-40 instrument logs readi ITSELF ~10 ms and writei ~7.8 ms stalls, but `diagGapAllow()` limits the log to about six lines per minute, so the log cannot count them. The owner asked for the source and a per-minute witness.

Witness: `archive#ep40-stalls-2026-12-15`. The stall rate is ~50/s on every build tested, and it stays at ~50/s with the MIDI reader, the KO2 clock output, Wi-Fi/hostapd/autoap, Link and the display each switched off. None of them is the source. The earlier 0-new-xruns window (uptime 826 s) did not recur.

Open: the source is outside the software tested. The next witness is a hardware item (PSU, USB cable and hub), with the same `stalls` counter before and after.

## ADR-073 — KO2 capture stays out of master, cue and the loops while it is the instrument (2026-12-15)

**Replaced by ADR-076 and ADR-079:** the KO2's capture is recorded, into the loops only while SHIFT is held, and never monitored.

**Context.** The KO2 is the instrument interface when it is the sole plugged-in audio interface (ADR-070). Its capture returns the KO2's own output over USB. Both inputs were forced processed-and-looped, so that return fed `fin`, the master (`inputFxOut`) and the cue (`fout`): the owner heard a loop and stopped aloop at 03:53 board time.

**Decision.** While the opened instrument is the KO2 (`deviceIsKo2`: the card named by `ko2_device_match`, set once per open in `openStandbyInstrument`), every capture channel gets zero share in both `fin` and `mixOnlyBuf`. `splitCaptureFrame` (`src/dsp/capture_route.h`) computes the split for the audio thread and for the host test. Synth, sampler and the resample fold still feed `fin`; loops play out. With another audio interface as the instrument the split is the ADR-066 one, unchanged: recordable inputs feed `fin`, passthrough inputs feed `mixOnlyBuf`.

**Consequence.** The KO2 capture is not recorded into loops while the KO2 is the instrument. Superseded by ADR-076: the KO2 capture is recorded while the KO2 is the instrument. Pads 14/22 keep the stored mode and LED; while the KO2 is the instrument a press has no audible effect.

**Witness.** `test/input-routing` (`input-routing: PASS`): the KO2 capture is absent from the record bus and the mix for passthrough and recordable inputs; the output model synth + fin + mix equals the synth alone; `deviceIsKo2` cases. Board: `[input] KO2 is the instrument: its capture is kept out of the master and cue mix` at route open; the board loop check is in archive#ko2-capture-exclusion-2026-12-15 (master and cue silent while the KO2 capture reads 0.12 to 0.27).

**Supersedes** the mix part of ADR-070 item 3 (forced processed-and-looped while the KO2 is the audio interface).

## ADR-074 — The KO2's OHCI host IRQ thread runs at SCHED_FIFO 90 from the instrument open (2026-12-15)

**Replaced by ADR-120:** `rt-tune.sh` raises every USB host interrupt thread to `SCHED_FIFO` 90 on every board.

**Context.** On the board the EP-40 sits on bus usb6. Its host IRQ thread `irq/170-ohci_hcd:usb6` ran at SCHED_FIFO 50, below the aloop threads at 95, and ALSA capture `readi` waits on its URB completions. Baseline: 1894 xruns in 60 s, 1887 of them capture (about 31 per second).

**Decision.** When the opened instrument is the KO2, its bus N is read from the sysfs device path (`/sys/class/sound/cardN/device`, the `usbN` component). The IRQ of `ohci_hcd:usbN` comes from `/proc/interrupts` and its thread from the `irq/<n>-` comm prefix (`src/dsp/usb_irq.h`). That thread is set to SCHED_FIFO 90 once per bus and one line is logged: `[irq] ohci usbN host IRQ thread -> SCHED_FIFO 90`. Nothing else changes.

**Finding.** On the board `sched_setscheduler` on that thread returns ENOSYS (Function not implemented) with the image's musl. The raw `sched_setattr` syscall with the same policy and priority succeeds, so `setFifoPriority` tries sched_setscheduler first and sched_setattr second. The cause of the ENOSYS is not pinned down.

**Witness.** Board build 48ffcfc4 (binary b9d51f7d): the log line above; `/proc/132/stat` fields 40 and 41 read `90 1` (SCHED_FIFO, priority 90). Xruns over 120 s: 3295 capture, 27.5 per second, against 31 per second before (archive#ko2-irq-priority-2026-12-15). Still above 2 per second, so ADR-075 was tried.

## ADR-075 — `ko2_period_frames`: a KO2 period of 256 frames x 4 periods, the default (2026-12-15)

**Replaced by ADR-084:** the KO2 runs 64-frame periods over the 1024-frame ring.

**Context.** Owner fallback when ADR-074 leaves more than 2 xruns per second: a 256-frame period with 4 periods, a 21 ms buffer in place of about 4 ms. The owner accepted that latency trade; the AGENTS rule on added audio-path latency still applies to anything that changes the default.

**Decision.** `[audio] ko2_period_frames` defaults to 256 (`AudioConfig::ko2PeriodFrames`; `config/aloop.conf` sets it). When the instrument is the KO2, capture and playback open with that period and exactly 4 periods. 0 restores block_size and the device's usual period count. Other instruments are unaffected.

**Finding.** On the board at 256 x 4 the audio thread stopped advancing: `audio_samples` stayed at 0 and `[diag-gap] readi ITSELF took=110 ms` repeated (expected about 1.3 ms). The start threshold is the period, so playback starts only after four blocks are written while the first `readi` waits for capture. The start order was the cause: fixed by 4ff6a747 (playback primed with one period of silence) and 6e46fbe3 (start threshold = block_size). The 0-xrun reading in that window is void because no audio ran. aloop did not stop on SIGTERM and needed kill -9.

**Status.** Adopted (item 37; the owner approved the 21 ms buffer on the KO2 only). The 256-frame period is superseded by ADR-084; the 1024-frame ring is kept. Board builds 77b552 and 556ba2c0 (f6ddb373): clean 120 s windows of 3 and 10 capture xruns, 0.025 and 0.083 per second, against 50 per second at 64 x 3 after the reboot (dispatcher figure, not re-measured) and 27.5 per second before it (ADR-074). Witness and numbers: archive#ko2-256x4-default-2026-12-15. Later 120 s windows (2026-12-16) read 0 to 1.3 xruns per second and burst; see archive#e7db-xrun-floor-2026-12-16.

## Verdicts: pitch-2093 candidates, CI run 48863994301 on 6cd7861d (2026-12-11)

- Run: pitch-2093-render (workflow_dispatch on main), matrix base, gated, gated-tau01, v2, v2-tau01, all success. Judges run on the uploaded settled-<variant>.json artifacts, one root with all five files. Rules and thresholds are the pre-registered ones, unchanged.
- Gated candidate, judge_2093_gated.py: RESULT REJECTED L. xylophone_run_C7B7 572.99 to 604.33 Hz (+92.20 c), vibraphone_mid_C5B5 +5.01 c. This reproduces the recorded verdict on fae40a99 to the cent.
- v2 candidate (restored 62.64 Hz mid), judge_2093_v2.py: RESULT ADMIT. S1 PASS: sine_2093 2092.38 Hz at v2 and v2-tau01 (-0.52 c). L PASS: the seven listed files at 0.00 c with identical voiced_blocks. R5 PASS: the five sines at 0.00 c. MID2 PASS: no extra base-file move (v2 moves 3 files against base, gated moves 10).
- Scope of ADMIT: it decides the parent rows defect-2093-grid-ext-low-register-regression (S1, L, R5) and defect-2093-candidate-drops-62-64-mid (leader H1, MID2 PASS). It does not change the shipped tracker. The candidate is the pitchtracker_ac reference build, which is in no image, and effects/pitchtracker-src/pitchtracker_ac.dsp is still the base for every later pre-registration. Promoting v2 into that file would change the base of the comparisons, so it stays a separate owner decision.
- Not decided by this run: defect-piano-low-a1-tau-sensitive (rank 11). piano_low_A1 is unvoiced (0 blocks) in base, gated, v2 and both tau 0.01 variants, so the tau sensitivity recorded earlier does not reproduce in this run and no candidate here addresses it.
- Local renders with faust 2.85.9 agree with CI for base (xylophone_run 572.89 against 572.99) but not for gated (657.53 against 604.33). Only the CI artifacts were judged, so the local harness is not the verdict.

## ADR-076 — The KO2 capture is recorded, never monitored, while the KO2 is the instrument (2026-12-16)

**Partly replaced by ADR-079:** the loops hear the KO2's capture only while SHIFT is held.

**Context.** While the KO2 is the sole audio interface, ADR-073 kept its capture out of `fin` and `mixOnlyBuf`, so the loops, the sampler and the USB recorder recorded none of it. The owner needs the KO2 input recorded into the loops, with its passthrough off.

**Decision.** `splitCaptureFrame` (`src/dsp/capture_route.h`) gets a third output, `toRec`. While the KO2 is the instrument it carries the capture times the recordable gain, and `toFin` and `toMix` stay zero. The record tap is `sumRecordTap(prevFiltOut, prevKo2RecordBuf)`: the previous block's chain tap plus the previous block's KO2 record, so both terms are one block old together. The loops, the sampler capture and the USB recorder read that tap. The granulator's live grain source keeps the chain tap alone, so the KO2 never reaches master, cue or a live grain. No second Faust chain is built.

**Consequence.** A press on pads 14/22 switches that input's recording on or off. It never monitors it.

**Witness.** `test/input-routing` checks the split and `sumRecordTap`. Numbers: archive#ko2-record-tap-2026-12-16.

**Supersedes** the consequence in ADR-073.

## ADR-077 — The synth worker renders two blocks ahead; the audio thread waits one extra block (2026-12-16)

**Replaced by ADR-078:** three blocks ahead, not two.

**Context.** ADR-059 keeps one 64-sample block in flight: the worker renders block k while the audio thread delivers block k-1, with a grace of 0.15 of one block (0.2 ms at 48 kHz) before a block is concealed and counted in telemetry `synth.late`. On the Pi 3B+ the owner heard the synth as skippy; the board's late counter rose 0 to 462 while two voices played, and the average worker load was about 0.33 with spikes.

**Decision.** The worker keeps two work buffers and two job slots (`kMaxDepth` 2; `setDepth` before start). Each call posts its job into the slot it owns and delivers the job posted two calls earlier. A job's events are the queue prefix up to the head read at post time (`m_jobEnd`), so each job sees the same events at any depth. Concealment, the idle skip, the governor and the sample math are unchanged. `setRandomSeed` (0 keeps the clock seed) and `setWorkerStall` are test hooks; the device never sets them.

**Consequence.** Synth output reaches the audio thread one 64-sample block later: 1.333 ms at 48 kHz, on the key-to-synth path only. The worker's budget per block grows from one period plus grace to two periods plus grace (2.87 ms here), which absorbs a 1.8 ms stall. The input-to-output path and the ~7 ms idle bias are unchanged. The owner asked for this change explicitly on 2026-12-16, which is the approval the AGENTS.md latency rule asks for.

**Witness.** `test/synth-lookahead/run.sh <surge_lookahead>`: depth 2 equals depth 1 delayed one block, bit-exact over 479 blocks, with the send reverb silent and at the default space; a depth-1 control in a separate process is identical; a 1.8 ms worker stall gives depth 1 late 1 and depth 2 late 0. Numbers: archive#synth-lookahead-2026-12-16.

**Not claimed.** Two synth instances in one process do not match each other (archive#synth-lookahead-2026-12-16). The device runs one instance, so the witness compares depths in separate processes.

**Supersedes** the depth in ADR-046 and ADR-059.

## ADR-078 — The synth worker renders three blocks ahead (2026-12-17)

**Partly replaced by ADR-128:** the synth renders inline when measured headroom allows, else three blocks ahead.

**Context.** ADR-077 gave the worker two periods plus grace (2.87 ms) per block. The deployed build (binary 9a84cd49, CI 49848394816) still reported synth late 100 under play on cpu 3, with xruns_playback 1.

**Audit.** The worker shares no lock with the MIDI or main thread. The event queue is single-producer: every `SurgeSynth` call (note, pitch, mod, sustain, dial, engage) runs on the MIDI thread through `ApcGrid`, and the worker is its only consumer. The worker allocates from the thread-local arena, which takes no lock. A libc allocation, the one shared lock (musl's global malloc lock on the device), happens only when the arena is exhausted: `synthArenaFallbacks`, host bench 0. Surge's own mutexes (`waveTableDataMutex`, `wtSnapshotMutex`, `modRoutingMutex`, `fxSpawnMutex`, `patchLoadSpawnMutex`) are taken at play time by no thread except the worker.

**Decision.** `kMaxDepth` = 3, the default. A job now has three periods plus grace (about 4.2 ms) before it is conceded; depth 2 gave 2.87 ms.

**Consequence.** Synth output reaches the audio thread two blocks after its worker render: 2.667 ms at 48 kHz, one block more than ADR-077. The owner queue approved this in writing (item 2). The cause of the board's late counts is not confirmed: `synthArenaFallbacks` on the board decides whether the libc lock path matters. If it is non-zero, raise `synth_arena_mb`.

**Witness.** `test/synth-lookahead/run.sh`: depth 3 equals depth 1 delayed two blocks, bit-exact, with silent sends and at the default space; a 3 ms worker stall gives depth 1 late 2, depth 2 late 1, depth 3 late 0; a neighbour thread sleeping 3 ms in a loop gives depth 3 late 0. Numbers: archive#synth-lookahead-3-2026-12-17.

**Supersedes** the depth in ADR-077.

## ADR-079 — KO2 capture feeds the loops only while SHIFT is held (2026-12-17)

**Context.** The board log shows looper TAKE events with no SHIFT held (e.g. looper=1 TAKE raw=34751, 1.73 beats). A take starts only from the pad press that arms a looper (`applyRecPlayCycle`, apc_grid.cpp: rec 1); nothing KO2-specific arms one. ADR-076 summed the KO2 capture into the loop input (`recordTap`) unconditionally, so every take recorded the KO2 whatever the shift state.

**Decision.** The KO2 term reaches the loop input through the SHIFT fold gate (`foldGain`, the ramp that fades the chain input toward the loop sum). `loopKo2Buf` is the KO2 capture times `foldGain` per sample, delayed one block with the chain tap (`prevLoopKo2Buf`); the loop input is `sumRecordTap(prevFiltOut, prevLoopKo2Buf)`. The sampler, the USB recorder and the granulator keep the ungated tap. Non-KO2 inputs and the other-interface case (KO2 capture zero) are unchanged.

**Consequence.** A KO2-only take armed without SHIFT records silence, but its arm still sets the take length and, if it is the first take, the tempo (AGENTS: first take owns tempo). The polarity follows the owner's witness: the KO2 writes only with SHIFT held. The fold removes the live non-KO2 input under SHIFT, so the two inputs are gated in opposite directions; confirm the KO2 intent with the owner. The sampler and USB still record the KO2 without SHIFT.

**Witness.** `test/ko2-loop-feed/run.sh`, through `LoopEngine`: KO2 only, no SHIFT: playback rms 0.000000; with SHIFT: 0.353553 (the 0.5 sine). Chain 0.3 plus KO2 with no SHIFT is bit-identical to chain only; chain only is bit-identical with and without SHIFT. Negative control with the gate removed: no-SHIFT rms 0.353553, FAIL. `input-routing` and `surge_bench` pass. `audio_thread.cpp` is not compiled on the host (generated loop_pre/post and ALSA headers absent); verified by reading. Numbers: archive#ko2-loop-feed-2026-12-17.

**Supersedes** the KO2 loop feed in ADR-076 (the sampler and USB taps are unchanged).



## ADR-080 — Duplex rate servo holds the capture-playback round trip flat (2026-12-17)

**Partly replaced by ADR-081 (the setpoint is not primed) and ADR-100 (a two-period ring has no servo step).**

**Context.** The board's measured round trip (capDelay + playDelay + N) grows after every aloop start: 95, 226, 432, 1570, 2114 samples (2 ms to 44 ms) over minutes, xruns about 2.5/s, capture about twice playback. It happens on 9a84cd49 and on the depth-3 build, and is unchanged by stopping the Wi-Fi AP or moving the SDIO IRQ. Capture and playback are two free-running ALSA streams on separate clocks. The loop is paced by whichever stream blocks, so a rate mismatch integrates into the round trip until both rings (1024 + 1024 frames at KO2 4 x 256) are full: 2112 ≈ 2 x 1024 + 64, the plateau observed. Nothing corrected the mismatch. The round-trip estimator only measured it and the latency trim only moved the looper bias. The spec's device-clock servo did not exist in src/.

**Decision.** `src/dsp/duplex_servo.h` (`aloop::DuplexRateServo`) estimates the rate error from the round-trip slope over 1 s windows (750 blocks at N 64, 48 kHz), with gain 0.25, a ±1 % clamp, and a level term that pulls the round trip back to its primed value over 8 windows. Per block it emits whole frames, each clamped to one block: capture frames are read and dropped before the block's readi when the net removal is positive; silence frames are written before the playback write when it is negative. Any capture or playback xrun resets the servo. The first window only primes the target.

**Consequence.** The round trip is held flat, so the looper bias (N + roundTripEst) is constant and the ~7 ms audio-path latency does not grow. The drift is absorbed by one frame per 1/ε blocks (at 100 ppm, about 4.8 frames per second in one direction). The loop grid follows the output device, so the drops keep input aligned to it; a playback insert is a one-sample silence and may click, which the board's pop tap must check. Not verified: the board, which the dispatcher must witness (deploy, 15 minutes of round trip and xruns). Host witness: archive#duplex-drift-2026-12-17.

**Supersedes** nothing; ADR-036 (idle bias) and ADR-075 (256 x 4 periods) stand.


## ADR-081 — Duplex servo setpoint is fixed at N plus a stall budget, not primed (2026-12-17)

**Partly replaced by ADR-087 and ADR-099:** the setpoint follows the playback gate. A two-period ring follows ADR-100 and ADR-155.

**Context.** Board, 9a12ea18: the round trip held flat at 1528 samples (32 ms) for 280 s with xruns +0, but the host sim settles at 258. ADR-080 primed the servo's target from the round trip at its first full window after start and after every xrun reset, then held it. The only actuator (capture discards) changes the round trip through the loop's pace; nothing moved the playback queue toward a floor, so the plateau equalled whatever queue the priming left. The sim reproduces this: priming at 1024 settles at 1026, priming at 256 at 258 (archive#duplex-plateau-2026-12-17). The EP-40 playback ring normally runs 15 to 21 ms full (archive#e7db-xrun-floor-2026-12-16), so the board's plateau is the same kind of level.

**Decision.** `aloop::DuplexRateServo` takes a fixed setpoint: the round trip target is N plus `kRoundTripStallBudgetMs` (4 ms, 256 frames at 48 kHz, in `worker()`). Reset clears the window sums, the accumulators and the previous window; it keeps the setpoint and the drift estimate. The level term is unchanged (8-window time constant).

**Consequence.** The plateau equals the setpoint whatever the start state: priming at 1024 converges to 256 within the first minute in the sim. The playback queue falls from its usual 15 to 21 ms to about 4 ms, so a thread that runs late for more than about 5 ms underruns. The board does not measure that lateness yet. The budget is one constant: raise it if the board's playback xruns rise. A 3 ms budget (208) also survives the modelled 4 ms stall in the sim, with less margin.

**Supersedes** the priming rule of ADR-080 (the first window primes the target, each reset re-primes it). ADR-080's rate estimate and drop/insert actuators stand.


## ADR-082 — Every audio-path correction is a crossfade; no silence enters the stream (2026-12-17)

**Context.** Board pops with the 9a12ea18 build (listening test). The playback and capture streams had four discontinuities. The servo's playback insert wrote one zero frame (a step to zero). Its capture discard read and dropped one frame (a two-sample step). A capture xrun skipped the playback write, losing one block (a time jump). A playback underrun refill wrote silence and then the block (a step into the block). The synth's late-block concealment already fades out and in.

**Decision.** `src/dsp/seam_correction.h` holds the seams. `dropFrameSeam` reads N+1 capture frames and outputs y[t] = x[t] + (t+1)/N (x[t+1] - x[t]). `insertFrameSeam` turns N frames into N+1 with a delay ramp, y[t] = x[t] + t/N (x[t-1] - x[t]), ending on x[N-1]. `concealMirror` and `fadeInCopy` are the synth's existing math, now shared. The servo corrects at most one frame per block (`kMaxFramesPerBlock`). A capture xrun writes a faded concealment block (mirror fade-out, then zeros), and the next block fades in. The refill block fades in after its silence.

**Consequence.** Each seam is a convex combination of neighbouring samples, so no sample-to-sample step exceeds the tone's own. A seam adds one block of linear interpolation (about 1.3 ms of reduced high-frequency gain; not measured on the board). The fade paths are bounded by sqrt(1 + (1/(w N))^2), which is about 1.01 at 1 kHz and 1.56 at 100 Hz. Not fixed here: an ALSA underrun gap (the device has already played silence, so item 10's reserve is what prevents it), and the readi duration itself. A readi alters no sample unless the ring overflows; with 256-frame KO2 periods, readi returns on period cadence, so the 3 to 5.5 ms readi durations may be normal. That is unverified on the board. Witness: archive#click-free-seams-2026-12-17.

**Supersedes** nothing. ADR-080's drop and insert corrections are now seams.


## ADR-083 — A stored sample is the source: open defaults, decay kept, KO2 record reads the physical capture (2026-12-17)

**Context.** Listening test: recorded samples sound different from what was sampled. Measured with test/sample-path (archive#sample-path-2026-12-17). (1) The chromatic defaults engaged the filter (decay 50 ms > 5 ms): an 80 Hz to 18 kHz sweep over 2 ms at every note-on, then a one-pole lowpass at 18 kHz. (2) The 2 ms amp attack ramped the first 96 frames. (3) Auto-trim cut the decay below -44 dBFS (TRIM_THRESH 200 LSB ends the sample at the last sample above it): 13651 nonzero frames, up to 204 LSB, lost. (4) Each servo capture drop removed a frame from the KO2 record stream, so every later stored frame moved one place (5 drops in the window; record lag 64 to 61 by source frame 60000). (5) The float to int16 record conversion truncated toward zero (max 1.000 LSB; rounding gives 0.500).

**Decision.** Chromatic defaults: amp attack 0 ms; filter attack, decay and release 0 ms (filter disengaged; sustain stays 1.0). Auto-trim: the head keeps TRIM_THRESH and PREROLL; the tail ends at the last nonzero sample. Record conversion rounds (`aloop::sampleInt`). KO2 record-only sampler input: the physical capture frames (N plus the drop frame), through `aloop::recordFeedFrames`, with the same one-block backdating as before. Loops and the USB recorder keep the servo-corrected stream, so loop timing is unchanged.

**Kept by measurement.** The 8-frame lead declick and the 64-frame edge fade stay: without them each sample end is a step (the ADR-082 seams apply the same rule). Their residual against the source is 61 frames (8 declick, 53 edge), max 158 LSB at the onset of the test sweep.

**Not changed.** Processed mode (the chain output is recorded): the servo still removes a frame before the N-block chain, so its stored sample shifts by the drop count. Not witnessed. The head threshold is unchanged, so pre-onset noise is still trimmed; the tail keeps noise after the decay, so takes end later.

**Consequence.** The default chromatic sound changes: no filter sweep, no 2 ms ramp. Stored samples are longer when the tail carries noise. The granulator render tools use the same defaults (their CI gates measure, they do not assert numbers).

## ADR-084 — KO2 periods are 64 frames over the 1024-frame ring; the round trip stays at 256 (2026-12-18)

**Partly replaced by ADR-087 (pacing and prime) and ADR-099 (the gate).** The 64-frame periods over 1024 frames stand.

**Context.** Board 0c708c6a (ADR-083, on the ADR-081 setpoint) logged 20 xruns in 70 s (capture 7, playback 13) with a round trip of 1000 to 1700 samples against the 256 setpoint. The board log showed capture readi waits of 3 to 5.5 ms against 1.33 ms expected. The wait is the period: with 256-frame periods the capture data is visible once per 256 frames, so a 64-frame read can wait up to 5.33 ms. At setpoint 256 at most 192 frames (4 ms) of playback queue exist, so any wait longer than that underruns. The host model in `test/duplex-period` (the real servo, period-granular rings) reproduces it: 256-frame periods underrun 293 times in 900 s at 100 ppm playback skew and 173 times at capture skew; 128 underruns 28 times; 64 holds zero. Numbers: archive#ko2-period-64-2026-12-18.

**Decision.** `ko2_period_frames` defaults to 64 (`AudioConfig::ko2PeriodFrames`, `config/aloop.conf`). The KO2 ring stays 1024 frames, so a KO2 opens 16 periods (`instrumentFirstPeriods` = 1024 / period, at least 2). The round-trip setpoint stays N + 4 ms = 256 (ADR-081). The playback prime is at least two blocks: 128 frames at period 64, previously 256. This supersedes the 256-frame period of ADR-075; the 21 ms ring it accepted is unchanged.

**Latency.** No audio-path latency is added. The setpoint, the ring and the start threshold (one block) are unchanged; period 64 changes the wakeup rate, not the buffer.

**Not measured on hardware.** The 64 x 16 layout has not run on the board. ADR-075 recorded about 50 capture xruns per second at 64 x 3, but that ring was 192 frames, below the 256 setpoint, so the servo could not hold the setpoint; it is not evidence against 64 x 16. The cost is four times the wakeups (about 1500 a second across capture and playback; was 375). The board result is the open witness: a 120 s xrun window at the 256 setpoint.

**Not held.** A 4 to 6 ms capture stall on top of the period wait cannot be held at a 256 setpoint at any period: a 6 ms gap needs about 288 frames of playback queue and the setpoint allows 192. The host model underruns 122 to 128 times under such stalls at period 64. The witness covers the period wait; it does not claim injected stalls.

**Consequence.** `test/duplex-period` runs in `device-agnostic.yml`. It measures the period model; it does not read the config default, so a return to 256 is not caught by it.


## ADR-085 — A MIDI verb on the UDP control presses pads from the host (2026-12-18)

**Context.** Pressing the sampler from the host needed the board: the injection socket on `tcp/9401` takes raw MIDI bytes, but only over TCP and only with the device attached to the network path the test runs on. The UDP control on `udp/4446` already carries the token-checked verbs.

**Decision.** `MIDI:<token>:<hex bytes>` on `udp/4446`. The bytes are queued in `remoteMidiQueue()` (`src/control/remote_midi.h`) and fed by the MIDI loop through the same `MidiParser` and `dispatch` as the `tcp/9401` injection. Limits: 128 bytes per datagram and 1024 bytes queued. Replies `OK <n>` or `ERR <reason>`; a bad token gets no reply, as `REBOOT` and `LOGTAIL` do. The receive buffer is 512 bytes, so longer datagrams are truncated and fail the parse.

**Latency.** The verb adds no audio-path latency. Delivery waits for the MIDI loop's next wake, at most 100 ms, so it suits pad presses from a host, not timing-critical playing.

**Witness.** `test/remote-midi/run.sh`: 12 checks against the real `RemoteControl` over loopback UDP (accepted, order kept, wrong token silent, token prefix with trailing text rejected, `hex`/`status`/`empty`/`size` errors, the 128-byte limit), and the datagram sequence `image/aloop-midi.js press 60 50` sends (`MIDI:<token>:90 3C 7F`, then `MIDI:<token>:80 3C 00`). The device path (`midi.cpp`) is compiled only in CI, not on the host.

**Not measured on hardware.** The pad press through the MIDI loop on a board; the host witness stops at the queue.

## ADR-086 — The playback gate is 960 frames; the zero-xrun budget is not met (2026-12-19)

**Replaced by ADR-089, ADR-090 and ADR-099:** 960 frames is only the ceiling for a storm of stalls.

**Context.** The KO2 runs 64 x 16 periods over a 1024-frame ring (ADR-084). The dispatcher's board histogram (last 3000 lines of `/var/log/aloop.log`, 226 s): 815 stalls above 5 ms (about 3.6 a second, readi and writei), one above 10 ms, the longest 13.8 ms; compute 16 to 32 frames per block. The board holds a 1500-frame round trip today.

**Decision.** The playback gate is `kPlaybackGateFrames = 960` (`src/dsp/playback_pacing.h`), with setpoint gate + 64 = 1024 frames (21.3 ms). It has the lowest total of the four gates swept (704, 832, 896, 960). The audio thread does not use the gate yet, so this changes no sound: the build keeps its fixed 256 setpoint until the integration lands.

**Witness.** `sh test/playback-pacing/run.sh` prints `best measured gate: 960` and `zero-xrun budget (<= 1 per 900 s in every run): NOT MET`, and exits 0 when the shipped gate is the best measured and its round trip is under 1536 frames (32 ms). Per-scenario numbers: `measurements-archive.md#playback-gate-sweep-2026-12-19`.

**Not met.** No gate holds at most one xrun per 900 s in every scenario. At 960 with the fill primed to the gate: 23 xruns over 10 histogram scenarios, 7 of them at zero. The misses are compute 32 with playback +100 ppm, capture +100 ppm or capture -100 ppm (7 or 8 xruns per 900 s). The mechanism: a stall that lands while the previous stall's capture backlog is still being read pushes capture past the ring, and playback underruns in the same block. Catch-up drains backlog by 64 minus the compute frames per block, so more compute slows it.

**Latency.** The steady round trip goes from 256 to 1024 frames: +768 frames (16 ms) against the current 256 setpoint, against +512 frames for the earlier 768 design. Priming the fill to the gate at start is part of the integration: the current two-block prime gives 41 xruns at 960 against 23 when primed.

**Not measured on hardware.** Every number here is a host model: 900 s per scenario, one seed each, stalls drawn from the board histogram, compute as a fixed number of frames per block.

## ADR-087 — The audio thread paces playback to the gate; the servo steers the availability round trip (2026-12-19)

**Partly replaced by ADR-099 (the size of the gate) and ADR-100 (a two-period ring is not paced).**

**Context.** ADR-086 chose the gate (960 frames, setpoint gate + 64) from the host model, and the audio thread still ran the 256-frame setpoint with a two-block prime. The servo read `snd_pcm_delay`, which includes the device's own delay (about 463 frames on the board: delay 1408 against an application-minus-hardware fill of 945), so its round trip was not the one the sweep measured.

**Decision.** The worker (`src/dsp/audio_thread.cpp`) paces every block the way the model does:
- Before the capture read it sleeps whole periods while the playback fill is above the gate (`playbackWaitFrames`, at most `kPlaybackPaceAttempts`), then discards capture backlog beyond the room (`captureDiscardFrames`, `playbackRoomFrames`), then reads the block.
- Fill is ring minus `snd_pcm_avail_update` on playback; the capture backlog is `snd_pcm_avail_update` on capture. The servo observes (capture backlog, fill just before the write). `snd_pcm_delay` stays for the latency-bias telemetry only.
- Playback is primed with silence to the gate at start and at every restart (was two blocks).
- The gate is `playback_gate_frames` (default 960), clamped to ring minus block; the setpoint is gate + block (1024 at the default); the period is the device's period (64 on the KO2). The ring and period come from `snd_pcm_get_params`. An instrument swap re-reads them, sets the servo's setpoint and resets the servo.
- Gap diagnostics subtract the paced sleep, so `[diag-gap]` still reports readi cadence only.
- Telemetry adds `servo_roundtrip_samples` (the round trip the servo steers, the number to compare with the gate) and `playback_gate_samples` (the effective gate). `alsa_roundtrip_samples` and `latency_bias_samples` are unchanged and still use `snd_pcm_delay`.

**Config.** `[audio] playback_gate_frames` (default 960, set in `config/aloop.conf`), clamped to [0, ring - block]. `ko2_period_frames` stays 64.

**Supersedes.** For the instrument path: the 256-frame setpoint (N + 4 ms, ADR-081, kept by ADR-084) and the two-block prime (ADR-084).

**Latency.** The steady round trip is 1024 frames (21.3 ms), +768 frames (16 ms) on the 256 of ADR-084, as ADR-086 accepted. The start prime queues the same 960 frames.

**Witness.** Host: `sh test/playback-pacing/run.sh` (the model; it now takes `kPlaybackPaceAttempts` from the same header as the worker), `duplex-period`, `duplex-drift`, `click-free`, `sample-path` (items 9 to 12) and `remote-midi` (item 15) exit 0. `audio_thread.cpp`, `main.cpp` and `telemetry.cpp` pass `-fsyntax-only -Wall -Wextra` against alsa-lib 1.2.13 and Ableton Link 3.1.3 headers (no warnings in the changed lines). The worker has not run against an ALSA device here: there is no libasound, and the real-time run is the board's.

**Known gap.** After a playback underrun the fill is rebuilt only by the servo's inserts, from about 128 frames. The model has the same recovery, so the 2.3 xruns per 900 s of ADR-086 already include it. Refilling to the gate on an underrun is the candidate for a later model run; it is not in this build.

**Not measured on hardware.** Xruns per 900 s and the servo round trip are for the dispatcher to read on the board (`servo_roundtrip_samples`, `playback_gate_samples`, `xruns`).

## ADR-088 — A stopped, erased or cleared loop fades out over 240 samples (2026-12-21)

**Context.** Pi 5 capture on the Scarlett (session run1, 2026-12-21): at each CLEAR_ALL the output fell from about 0.15 to zero within one sample. `LoopEngine::runLooper` emptied the track at the start of the block whenever `wipe = max(clearAll, erase)` was high and multiplied the read by `1 - wipe`; `play` entered the gain unramped, so a stop cut the same way.

**Decision.** Each looper keeps `audible`, which moves toward `play * (1 - wipe)` by at most `kStopFadeStep = 1 / kSeam` per sample (240 samples, 5 ms at 48 kHz), and the read is scaled by it. A wipe drops the tail at once, as before, and frees the track only once `audible` reaches zero. `dsp/loop.dsp` carries the same step as `stopFadeStep ~ _` (no new UI primitive), so the parity reference matches. A start or unmute ramps in the same way.

**Witness.** `sh test/loop-stop-fade/run.sh` (device-agnostic CI): a two-looper tone loop, an erase of one and a CLEAR_ALL of the rest. Largest sample step of the loop sum within 1024 samples of each: before 0.210 (erase) and 0.194 (CLEAR_ALL), after 0.034 and 0.012, against 0.017 for the tone itself and 0.035 for two loopers of it; limit 0.05. `tools/loop-engine-parity/run.sh` adds a CLEAR_ALL event, passes the real `clearAll` to the engine and fails above the same limit.

**Latency.** None added: the fade only shapes a gain.

**Not measured on hardware.** The Scarlett capture of a CLEAR_ALL on the device.

## ADR-089 — The playback gate is 192 frames; the paced round trip stays at the 256-frame setpoint (2026-12-21)

**Replaced by ADR-090 and ADR-099:** 192 frames is the start, and the gate adapts from there.

**Context.** ADR-086 and ADR-087 made the paced playback gate 960 frames for every instrument, so on a ring of 1024 frames or more (the KO2 at 64 x 16) the steady round trip became gate + block = 1024 frames (21.3 ms) against the 256 frames (5.3 ms) of ADR-081 and ADR-084: about 16 ms added to the audio path, which the latency rule forbids. Rings under 1024 clamp the gate to ring minus block, so small-ring interfaces were not affected.

**Decision.** `kPlaybackGateFrames = 192` and `playback_gate_frames = 192` in `config/aloop.conf`: the gate is the 4 ms stall budget of ADR-081 and the setpoint is 256 frames again. `test/playback-pacing` now exits non-zero when the shipped gate's worst settled round trip on the 1024-frame ring exceeds 320 frames (the 256 setpoint plus one 64-frame period); the gate sweep, now including 192, is still printed.

**Witness.** `sh test/playback-pacing/run.sh`, both builds in one gate window (`mc-420-pacing`): gate 960 worst settled round trip 1025 frames (21.35 ms), exit 1; gate 192, 319 frames (6.65 ms), exit 0.

**Cost, modelled.** With the KO2 board's stall histogram (3.6 stalls a second over 5 ms, longest 13.8 ms) the 192 gate gives 30086 xruns over the ten 900 s runs (worst run 3251) against 24 at 960: any stall longer than the 4 ms queue underruns, as under ADR-084. The Pi 5 SD build with the 256 setpoint logged no readi or writei stall over 5 ms and no xrun in a 6-minute play-and-loop session (2026-12-21), so that histogram is the KO2 board's. A rig with such stalls removes them at their source; a larger `playback_gate_frames` is an owner decision that adds its own latency.

**Supersedes** the 960 default of ADR-086 and ADR-087. The pacing mechanism of ADR-087 stays.

## ADR-090 — The playback gate adapts: 192 frames until stalls are measured, back to 192 once they stop (2026-12-21)

**Partly replaced by ADR-099**, which decides when the gate rises and falls. That it adapts, starting at 192 frames, stands.

**Context.** ADR-089 fixed the gate at 192 frames to keep the round trip at 256, which costs an xrun storm on a rig that stalls (30086 xruns over ten 900 s runs of the KO2 stall histogram, against 24 at 960). Owner decision: one default for both rigs, adaptive.

**Decision.** `aloop::AdaptivePlaybackGate` (`src/dsp/playback_pacing.h`), shared by `worker()` and the host model. Each block it observes the lateness `captureLateFrames`: the capture backlog beyond one block, one period of granularity and the frames the pacer itself waited. A block later than half the floor (96 frames, 2 ms), or any capture or playback xrun, is a stall: the gate rises to cover twice the lateness plus a period (an xrun doubles it), up to `playback_gate_ceiling_frames` (960, clamped to ring minus block). After `kGateHoldSeconds` (20 s) with no stall it steps down one period every `kGateDecayStepSeconds` (2 s) to the floor `playback_gate_frames` (192). A change moves the servo setpoint, so the round trip follows one seam-faded frame per block; a playback underrun refills to the current gate (`primePlayback`), since the gap has already happened. Telemetry `playback_gate_samples` is the current gate.

**Witness.** `sh test/playback-pacing/run.sh` (one gate window): KO2 stall histogram 28 xruns over ten 900 s runs against 24 for the fixed 960 gate, mean gate 959 frames; Pi 5 pattern (one 0.5 to 1 ms jitter a second) gate stays at 192, worst settled round trip 257 frames (5.35 ms); stalls for 300 s then none: rises to 960, final gate 192, last five minutes 256 frames. Red check: with the decay step removed the burst run ends at 960 (round trip 1024) and the test exits 1.

**Latency.** On a rig without stalls the round trip stays at 256. A rising gate is latency growth by design while stalls last: read `playback_gate_samples` beside any latency complaint.

**Supersedes** the fixed gate of ADR-089; its 192 floor and latency budget stay.

## Pre-registration run: ranks 6, 11, 12 and 13, 2026-12-21

- One run of `.github/workflows/pitch-ranks-render.yml` (sha256 0dd9dc0296c90f67835f5fd9ab804e54ca21f35251fdf9dd458ff4f5c96db340) on the commit that carries the four pre-registrations below, read once. Jobs: build (six Faust codegens with the pitch-2093-render flags: shipped, shipped + variants.py corr-tau-0.02, floorconf, floorconf + corr-tau-0.02, symdemote, nodemote); render (eight variants through `tools/pitchtracker-render/render_corpus.py`, sha256 45f0fcfda79f36c54d1edc6939228b7c8b97df5793ad8aed5b4c743374923bca, pin rule of 0e3d6f6c, over 40 inputs built by `tools/pitch-ranks/build-inputs.sh`, sha256 529021720cf1a4b0e995b927919aea22d19c9383b1fcdb0e6f9a4dfefd7d513a: the 34 corpus files, the five make_sines.py sines and sine_2093, with `tools/corpus-level/energy-ready.py` on each input set); native (the two pitchtracker_ac checks with each DSP candidate in place of the shipped file); judge (`tools/pitch-ranks/judge-all.sh`, sha256 8ae0741ce5e06295ce1cf06820f27d66a5a63767b72f5740bd4ece29a3ad3e59, runs the four judges and fails only on a REFUSED judge or a missing RESULT line).
- Base for every rank: `effects/pitchtracker-src/pitchtracker_ac.dsp` sha256 74198abbd954b48553ef72af1c66b62547e07b114e212695ddd0314ab1f0b0eb (9277cc2a, the promoted v2). Shared judge module `tools/pitch-ranks/ranks_common.py` sha256 96809ca70b53d8d4ab95d7ad098e74828d62a7341a28158b83099e0d4d8af9d5.
- Judge self-test before this text, on synthetic tables in scratch: an absent root gives REFUSED exit 2 for each judge; consistent tables give ADMIT exit 0; one lost voiced block on a file without floor blocks gives rank 11 REJECTED R1; an unrelated vocal moved +454 c gives rank 13 REJECTED R1b. The rank 13 window reference the judge prints equals the scratch analysis quoted in its evidence.
- Renders and compiles run only in CI. Candidates, judges and thresholds are not changed after the run; a REJECTED candidate needs a new pre-registration before its next render.

## Pre-registration: gain convention for the silent gate inputs, 2026-12-21 (rank 6, row gate-silence-23-of-37)

- Scope: rank 6 only. Question: is the v3 gate's 23-of-37 silence the input gain convention? The ready-but-unvoiced residue at the corpus gain stays in rank 8 and is reported here, not judged.
- Evidence before this text: archive#gate-silence-corpus-gain (the v3 harness scales corpus files by 0.00707945784384138 and leaves sines at 1.0; energyReady needs a 3 ms one-pole of x^2 above 1e-6 for 1680 samples; at that gain 20 of 34 corpus files never clear it; at gain 1.0 all 34 and the five sines do; the smallest uniform gain that clears all 34 is 0.237). The new float32 replay `tools/corpus-level/energy-ready.py` reproduces that split on this host before this text: 14 of 34 ready, 20 gate-silent, crotale_high_C7 among the ready. The normalised inputs were not replayed before this text. Render evidence on record: at 263b94dc the normalised gate voiced 31 of 32 non-phrase files under the raw rule (Verdict: pinned-value voicing gate).
- Candidate: the level-normalised convention, `tools/corpus-level/normalise-corpus.mjs` sha256 ba2529866947b904772704264fea894971ce3e2c3b0c6ff532de3c4b93288e78, `--rms 0.1` on every input, as pitch-2093-render.yml already renders. Tools: `tools/corpus-level/energy-ready.py` sha256 16964071b80f4ad0b15e2dbd99553e4b4ede0dd19427afb22e41426976d5a1e1; `tools/corpus-level/scale-corpus.py` sha256 3d4b0bbce0d47ba47b844e87d9227d4a340acd7adc496c5fa550f68741e14413 writes the corpus-gain inputs as 32-bit PCM, so the 0.00708 gain is not requantised to 16 bits, and leaves sine_* files at 1.0 (tools/ceiling-dedup/render_candidate.cpp:89).
- Variants: base-gain (shipped tracker, corpus gain) and base-norm (shipped tracker, normalised). v3 had 37 inputs and its three sines are not identified in the repo, so the rules count the 34 corpus files and the sines are reported.
- Rules, fixed before any render:
  - E0 (control): energy-ready.py marks exactly 20 of the 34 corpus files gate-silent (no ready sample in the file) at the corpus gain.
  - V0 (control): every corpus file E0 marks gate-silent has voiced_raw_blocks 0 in base-gain.
  - E1: on the normalised inputs all 40 inputs have a gate-ready sample at t >= 1.0 s.
  - V1: in base-norm at most 3 of the 34 corpus files have voiced_raw_blocks 0 (the raw rule v3 counted; 3 is the ready-but-unvoiced residue of the archive).
  - Report only: silent inputs under the raw and the pin rule in both variants; corpus files ready but unvoiced at the corpus gain.
- Verdict: ADMIT when E0, V0, E1 and V1 pass: the gain convention is the cause, the row closes, and energy-ready.py joins the render job of test-pitch-tracker.yml as a step that fails on a gate-silent normalised input. A failing control is NOT-REPRODUCED: the replay is not the DSP's predicate and nothing is concluded. Otherwise REJECTED with the failing rule names.
- Judge: `tools/pitch-ranks/judge_rank6.py` sha256 5a123f3ba3c7e1b0f7b0d32d55e597413f24f856527f0e3291772f9f99e9dc3a.

## Pre-registration: below-floor readings are not confident, 2026-12-21 (rank 11, row defect-piano-low-a1-tau-sensitive)

- Scope: rank 11 only.
- Evidence before this text: 2e7b6ff7 (row closed 2026-10-26, back in the 2026-11-14 table): the floor-50 variant moves piano_low_A1 from 60.0 to 58.824 Hz on all voiced blocks (CI 40281238219), and corrThresh 0.80 at corrAtLagVar tau 0.02 voices it at 1451.467 Hz, so at tau 0.02 its best confidence lies in [0.80, 0.85). Verdict: pinned-value voicing gate: piano_low_A1 is pinned-only (60.0) in base. CI 48863994301 did not vary corrAtLagVar's tau (its tau01 variants change tauFor and the grid taps), so it did not test this row. Mechanism read from the source: piano_low_A1 (55.69 Hz) is below the 60 Hz grid floor; refineFreq returns a value under 60 Hz, process clamps it up to minTrackHz, and holdLastGood publishes the clamp whenever the confidence passes corrThresh, which it does at tau 0.01 and not at 0.02. The flip is between publishing the clamp and publishing nothing; no measured pitch is involved.
- Candidate: `docs/witness/pitch-ranks/pitchtracker_ac_floorconf.dsp`, sha256 4cbe479afc638fa35533073fadc8df9cb39f7e1136468d90837a5c2696dc9895: the base with one change in process, holdLastGood receives `confident & inTrackRange` with `inTrackRange = rawFreqUnclamped >= minTrackHz`. A reading below the floor is not accepted: the output holds the last accepted value, or 0 after a falling edge, as for any unconfident block. Nothing upstream of process changes, so a block end can differ from base only where base publishes the 60.0 clamp.
- Variants (normalised gate): base-norm, base-norm-tau02 (variants.py corr-tau-0.02: corrAtLagVar energyTau 0.01 to 0.02), floorconf-norm, floorconf-norm-tau02.
- Rules, fixed before any render. A floor block is a block end at t >= 1.0 s within 0.001 Hz of 60.0.
  - T0 (control, the row reproduced): base-norm piano_low_A1 voiced_raw_blocks above 0 and base-norm-tau02 voiced_raw_blocks 0.
  - T1 (row acceptance): floorconf-norm and floorconf-norm-tau02 piano_low_A1 voiced_raw_blocks both 0, or both above 0 with settled_raw_hz within 5 c.
  - R1: per tau, every input with no floor block in base has settled_hz, voiced_blocks, pinned_blocks, settled_raw_hz and voiced_raw_blocks identical in the candidate.
  - R2: per tau, every input with floor blocks in base has none in the candidate, voiced_blocks(cand) >= voiced_blocks(base), and a pin-rule settled_hz that passes: reliable-peak files |cents(cand, peak)| <= |cents(base, peak)| + 5; other inputs within 5 c of base; unvoiced in both passes; unvoiced in one fails.
  - R3: test/pitch-tracker-transient/verify_ac_tracker_timbre_shift.py and verify_ac_tracker_steadystate_bias.py exit 0 with the candidate in place of the shipped file.
- Verdict: ADMIT when T0, T1, R1, R2 and R3 pass; the candidate then replaces effects/pitchtracker-src/pitchtracker_ac.dsp in a follow-up commit. T0 failing is NOT-REPRODUCED, and the row closes on that record. Otherwise REJECTED with the failing rule names.
- Judge: `tools/pitch-ranks/judge_rank11.py` sha256 fa3c46cb11a18bb5534add4ee4569b98a6e50ca3c8ef01459f19b5a545334487.
- Known limit: the candidate does not track 55.69 Hz; that needs grid candidates below 60 Hz, which 168b38c tried and reverted (archive#168b38c-revert). Its aim is that the reference tracker publishes nothing it did not measure.

## Pre-registration: the 685.7 Hz segment on the normalised gate, 2026-12-21 (rank 12, row defect-marimba-c2-3p6-685hz-segment)

- Scope: rank 12 only.
- Evidence before this text: the row was filed (8a424fe6) from the traces of CI 40178097047, which rendered the raw corpus; the normalised render arrived with 263b94dc after that run. archive#marimba-c2-offline-reproduction: unscaled p90 685.71 Hz, normalised p90 72.95 Hz, the same 69.767 Hz median. Input analysis before this text (0.4 s Hann windows of the raw file, no tracker): a C2 note (65.9 Hz at that resolution; reference 65.21) struck at 0.4 s with 640-760 Hz attack partials; its tail over 3.6-5.6 s at -50 to -61 dBFS rms; a second note (70.3 Hz) struck at 5.6 s whose 698.7 Hz partial lies 6.3 dB under its fundamental over 5.6-6.0 s. 685.71 Hz is 48000/70. At the raw level the tail's 3 ms envelope sits near the 1e-6 gate floor (under it over 4.4-5.2 s), so the raw render publishes the tail only in parts, while the normalised level (x 4.15) keeps it above. The correlation path is level-independent apart from its 1e-9 denominator floor, so a reading the raw render publishes should also be published at the normalised level unless the gate holds an older value over it: M3 therefore tests the tail's readings, not only the median.
- Candidate: the level-normalised gate convention, `tools/corpus-level/normalise-corpus.mjs` sha256 ba2529866947b904772704264fea894971ce3e2c3b0c6ff532de3c4b93288e78, `--rms 0.1`, the convention of every render workflow since 263b94dc.
- Variants: base-raw (shipped tracker, raw files) and base-norm (shipped tracker, normalised), with energy-ready.py on both input sets.
- Rules, fixed before any render, on marimba_low_C2B2 block ends (medians over non-pin voiced block ends):
  - M0 (control, the row reproduced): base-raw median over [3.6, 6.0) s within 5 c of 685.71 Hz.
  - M2 (row acceptance): base-norm median over [3.6, 6.0) s within 50 c of the reference peak 65.21 Hz.
  - M3 (no masking): in base-norm at most 5 % of the non-zero block ends over [3.6, 5.6) s (the C2 tail, before the second strike) read above 600 Hz.
  - Report only: per 0.4 s bin over 3.6-6.0 s in both variants, the voiced count, median, block ends above 600 Hz and the gate-ready fraction; the [5.6, 6.0) s median and its count above 600 Hz.
- Verdict: ADMIT when M0, M2 and M3 pass: the 685.7 Hz segment is the raw gain convention and the row closes; if the [5.6, 6.0) s report reads above 600 Hz on half or more of its voiced block ends, that onset reading is filed as its own row. M0 failing is NOT-REPRODUCED. Otherwise REJECTED with the failing rule names, and the row stays open with these traces as the evidence for a DSP candidate.
- Judge: `tools/pitch-ranks/judge_rank12.py` sha256 d241ce106c973a90926894e0b37a9bdad5b2333b0c563468cba82d0dbe5da31a.

## Pre-registration: symmetric energy in the demote test, 2026-12-21 (rank 13, row defect-pin-vocal-tenor-137-vs-certified-114)

- Scope: rank 13 only. Rank 4 (the comb and submultiple floors) and its check are not changed.
- Evidence before this text (input analysis only, no tracker): vocal_tenor_operatic_PD (4.5 s) is a three-note phrase. comb.mjs over the whole file certifies 114.18 Hz (reproduced), but the same comb on 0.5 s windows (hop 0.25 s) certifies a different value in every window, 101.8 to 154.0 Hz, so over 60-1500 Hz it certifies anything on this file. Every 0.5 s window's six strongest local maxima between 60 and 330 Hz lie in 200-315 Hz. Restricted to 200-400 Hz, the windows give three steady notes: about 255 Hz (0.25-1.75 s), 229-235 Hz (1.75-3.25 s) and 272-278 Hz (3.25-4.5 s), every window certified except the 3.0-3.5 s boundary. A YIN pass (CMNDF 0.15, 40 ms frames) finds periodic frames only at 250-266 Hz (0.8-1.0 s), 229-240 Hz (2.4-2.8 s) and 272.7 Hz (4.3 s). 114.18 Hz is within 50 c of half the second note and the row's 137.5 Hz within 50 c of half the third: the 321.7 c comparison sets the sub-octaves of two different notes against each other. Mechanism candidate, read from the source: corrAtLagVar divides by smoo(x*x) of the current sample only, so while the envelope falls the correlation at a longer lag reads higher, the delayed sample being louder; demoteTest compares the vertex at half the pick's frequency (twice the lag) with the pick's own against a 0.004 margin, which that envelope term alone can cross on a sung note with amplitude vibrato, and demoteDuty then holds each demotion for about 0.2 s.
- Candidate: `docs/witness/pitch-ranks/pitchtracker_ac_symdemote.dsp`, sha256 8b90d0951092c951a7f5061bfcb2d1ecd0a72ecfc92ebdfad6b753ff66d44f19: the base with corrPeakAt (used only by demoteTest) reading corrAtLagVarSym, the same rwtable tap and 0.01 s smoothing with the denominator sqrt(smoo(x*x) * smoo(d*d)). Every other correlation is unchanged.
- Diagnostic, report only: `docs/witness/pitch-ranks/pitchtracker_ac_nodemote.dsp`, sha256 5430ef663741c6a2f66e8fbee086a80a6e093c93d0ea1baa9d6e68badcd7fe60 (demoteNow = 0.0), which tells whether the demotion is the source whatever the candidate's verdict.
- Variants (normalised gate): base-norm, symdemote-norm, nodemote-norm.
- Reference for this file: the comb.mjs method (Hann window, 524288-point FFT, 8 partials, lowest candidate within 3 dB of the best, 12 dB margin and per-partial penalty, floor = median power from the band's low edge to 4000 Hz, certified when none of H1-H4 is under the floor plus 12 dB) on 0.5 s windows with a 0.25 s hop and candidates 200-400 Hz, ported in the judge. A block end is scored against the certified window whose centre is nearest; only non-pin voiced block ends at t >= 1.0 s are scored.
- Rules, fixed before any render:
  - N1 (control, the row reproduced): base-norm settled_hz within 50 c of 137.5 Hz.
  - N2 (control, the octave premise): in base-norm at least 0.5 of the scored block ends lie within 50 c of half their window's reference.
  - S13 (row acceptance): in symdemote-norm at least 0.5 of the scored block ends lie within 50 c of their window's reference, and its voiced_blocks is at least half of base's.
  - Regression list, symdemote-norm against base-norm, every input except vocal_tenor_operatic_PD:
    - R1, reliable-peak files (the Reliable table without the PHRASE rows): |cents(cand, peak)| <= |cents(base, peak)| + 5; unvoiced in both passes; voiced to unvoiced fails; unvoiced to voiced passes only within 50 c of the peak.
    - R1b, the other corpus files: within 5 c of base, or an octave above base within 50 c (an undone demotion); unvoiced in both passes; one unvoiced fails.
    - R2: voiced_blocks(cand) >= floor(0.98 x voiced_blocks(base)) per corpus file: the confidence reads the demoted correlation on demoted blocks, so a demotion change moves voicing a little by construction.
    - R5: the six sines within 1 c with identical voiced_blocks.
    - R3: verify_ac_tracker_timbre_shift.py (the demotion's own witness at 110, 220 and 440 Hz) and verify_ac_tracker_steadystate_bias.py exit 0 with the candidate in place of the shipped file.
  - Report only: settled value and scored fractions (on the reference, an octave below) for base, candidate and nodemote; every input that moves over 5 c or changes voiced_blocks in the candidate or nodemote.
- Verdict: N1 or N2 failing is NOT-REPRODUCED. Otherwise ADMIT when S13, R1, R1b, R2, R5 and R3 pass, and the candidate then replaces the shipped file in a follow-up commit; else REJECTED with the failing rule names. With N2 passing, the row's premise (137.5 Hz is no octave of the file's pitch) is refuted in every outcome and the row is re-scoped to the octave-below reading; docs/witness/corpus-pitch-reference.md is not edited (the corpus metric baseline hashes it).
- Judge: `tools/pitch-ranks/judge_rank13.py` sha256 f7acb4af56465c7b3347399b0d0319548622d537497418fd4c6d76f05c631b9d.

## Run 1 record and rank 13 v1 outcome: pitch-ranks-render run 50857058505 on 5d2b6a44, 2026-12-21

- No settled table was produced or read. Five of six codegens finished (base 8.0 min job, base-tau02 8.2, floorconf 6.2, floorconf-tau02 9.1, nodemote 2.3). The symdemote codegen stopped on faust's own `-t 600` alarm (exit 142 at 10 min, ubuntu-24.04-arm), and the x86 native leg's runner was shut down 6.4 min into the same codegen. The render job needed every build leg, so it was skipped, and the four judges printed REFUSED on the missing artifacts. The floorconf native leg finished; its output is not read here, and the rerun repeats it.
- Rank 13 v1 (symdemote): not admitted; its codegen does not finish inside the `-t 600` that every pitchtracker_ac compile in CI uses, so it could not land even if it passed. The same cliff stopped the energy-norm variant (Verdict: energy-norm render variant), which also put a sqrt of two smoothed energies in the correlation denominator. Nothing was rendered, so no rule was read.
- Harness change for the rerun, no rule or threshold changed: render and judge run unless the run is cancelled (`!cancelled()`), so one leg whose codegen fails no longer skips the others; that leg's render fails on its missing binary and its judge prints REFUSED. Ranks 6, 11 and 12 rerun with their pre-registered candidates, judges and thresholds unchanged. Workflow sha256 0658795e3e151c2a1f0b41b0cb3190f5430715db4af8ae8dc22a1b060e3ff193.

## Pre-registration v2: arithmetic-mean energy in the demote test, 2026-12-21 (rank 13, row defect-pin-vocal-tenor-137-vs-certified-114)

- Scope, evidence, reference, variants other than the candidate, rules N1, N2, S13, R1, R1b, R2, R5, R3 and the verdict criteria: unchanged from the v1 pre-registration above, read with the v2 candidate in place of symdemote (variant amdemote-norm, native leg amdemote).
- Candidate v2: `docs/witness/pitch-ranks/pitchtracker_ac_amdemote.dsp`, sha256 0a4d194a064d35edfb6cc56c1fcc8f2854ed7fbe7f0787cdd18943285979c659. corrPeakAt (used only by demoteTest) reads corrAtLagVarAm: numerator smoo(x * x[t - L]) as before, denominator the arithmetic mean of the current smoothed energy and the same smoothed energy L samples earlier, read from a 4096-deep rwtable of that energy at the tap's own lag; the result is clamped to [-1, 1]. Against the current-energy denominator of corrAtLagVar, an amplitude ratio r between the delayed and the current segment scales the correlation by 2r/(1 + r^2) instead of r, so the first-order envelope term that favours the longer lag is gone and any envelope mismatch lowers the reading at both lags. The energy smoother is the one corrAtLagVar already computes, so no recursion is added; no sqrt is used.
- B13 (added rule, before the run): the v2 codegen finishes inside faust `-t 600` on the build leg; otherwise the candidate is not admitted and nothing else is read for it.
- Judge v2: `tools/pitch-ranks/judge_rank13.py` sha256 ee275e26bd1bde5ed5d886cbd93551740b16995ae60d8a18416c0ccd77771ec1 (v1 with the candidate's variant and native names changed to amdemote; self-test on the synthetic tables: ADMIT exit 0).

## Verdicts: pitch-ranks-render run 50866016823 on 27cbef3d, ranks 6, 11, 12 and 13, 2026-12-21

- Run: five codegens restored from the run-1 cache, the amdemote codegen stopped on faust's `-t 600` alarm (exit 142 at 10.0 min), seven of eight renders, native floorconf (timbre_shift 0, steadystate 0), native amdemote (runner shut down inside the codegen). Judges as registered, read once from the pitch-ranks-verdicts artifact: rank 6 REJECTED E1, rank 11 REJECTED R2, rank 12 REJECTED M3, rank 13 REFUSED (no candidate render). Nothing is landed. Thresholds unchanged.
- Rank 6 (gate-silence-23-of-37), REJECTED E1. E0 PASS: 20 of 34 corpus files gate-silent at the corpus gain, the archived 20. V0 PASS: none of them has a voiced block end in base-gain. V1 PASS: one corpus file silent on the normalised gate, balloon_pop_transient. E1 FAIL: balloon_pop_transient has no gate-ready sample after 1.0 s on the normalised gate (rms 0.1, its scale capped by the 0.9 peak). Report: base-gain silent 22 of 40 inputs under the raw rule, the 20 gate-silent files plus crotale_high_C7 and vocal_melody_twinkle_CC0, which are gate-ready but unvoiced (two of rank 8's three, now named); 23 under the pin rule (plus sine_55.69). base-norm silent: raw rule 1 of 40, pin rule 4 (balloon_pop_transient, cymbal_inharmonic, piano_low_A1, sine_55.69). Reading: the gain convention explains the silence of 20 corpus files, but the normalised convention does not make every input scoreable, so the energy check does not join test-pitch-tracker.yml (it would fail on balloon_pop_transient).
- Rank 11 (defect-piano-low-a1-tau-sensitive), REJECTED R2. T0 PASS: the flip reproduces on the base, 5251 raw voiced blocks at tau 0.01, every one the 60.0 Hz clamp, and none at tau 0.02. T1 PASS: the candidate publishes none at either tau. R1 PASS: every input without a 60.0 Hz block end is bit-identical. R3 PASS. R2 FAIL: the clamp was overwriting held readings that are themselves wrong, and the candidate publishes them: cymbal_inharmonic unvoiced to 827.586 Hz (both taus), violin_high_sulE_C7E7 780.611 to 61.224 Hz, xylophone_run_C7B7 572.991 to 539.326 Hz (-104.8 c), vocal_tenor_operatic_PD 137.459 to 119.893 Hz (-236.7 c), and at tau 0.02 vibraphone_mid_C5B5 +11.3 c and violin_low_sulG_G3B3 -5.6 c; readings of exactly 60.0 Hz above the floor remain on violin_high_sulE_C7E7, xylophone_run_C7B7 and vocal_female_vibrato (1 to 8 block ends). Reading: the row's flip is the 60.0 Hz clamp alone and is invisible under the pin rule; a candidate that removes it must also stop the hold from publishing the stale value under it.
- Rank 12 (defect-marimba-c2-3p6-685hz-segment), REJECTED M3. M0 PASS: base-raw median over 3.6-6.0 s 685.714 Hz (809 block ends). M2 PASS: base-norm median 66.946 Hz, +45.5 c from 65.21 Hz. M3 FAIL: 187 of 951 voiced block ends over 3.6-5.6 s read above 600 Hz in base-norm, all in 5.2-5.6 s. Report: the C2 tail over 3.6-5.2 s reads 65.8 to 67.0 Hz at both gains with no block end above 600 Hz; the raw gate is ready on 5 to 49 % of that tail, the normalised one on 32 to 100 %. A low-level event at 5.23-5.48 s (raw rms 0.0026 to 0.0051, before the strike at 5.64 s, located from 20 ms rms of the file) reads 827.6, 800.0, 685.71, 1528.75 and 1423.34 Hz in turn at the normalised level (5.2-5.6 s median 685.71 Hz at the raw level, 202 block ends above 600 Hz); in base-norm the gate falls at 5.49 s and the strike publishes the 60.0 Hz clamp to 5.69 s; over 5.6-6.0 s the median is 716.86 Hz at both gains (230 of 300 and 300 of 300 block ends above 600 Hz). Reading: the 685.7 Hz median is the raw gain convention, but the tracker reads high partials on the event and the strike at both gains, so the row stays open as a DSP defect on those two events.
- Rank 13 (defect-pin-vocal-tenor-137-vs-certified-114), not admitted, no verdict on its rules: neither candidate compiles inside `-t 600`. Changing corrPeakAt's denominator stops the codegen both ways tried: a sqrt of two smoothed energies (v1) and an arithmetic mean with a table read of the existing energy smoother and clamps (v2). The base job builds in 6 to 8 min and nodemote, without demotion, in 2.3 min. Report only, computed with the registered judge's own functions on this run's base-norm and nodemote-norm artifacts, not a verdict: N1 would pass (base 137.459 Hz); N2 would fail, 0.186 of 2317 scored block ends lie an octave below their window reference and 0.224 on it. Per note in base-norm: 1.0-1.75 s median 263.5 Hz against 255.4; 1.75-3.0 s 237.5 Hz against 233.4; 3.25-4.5 s 115.4 Hz against 272.5. nodemote-norm has no block an octave below and reads 232.4 Hz over 3.25-4.5 s. So the third note is never tracked: the output holds the second note's reading through it, an octave down while demoted (115.4 Hz, half of about 231 Hz), and the 137.459 Hz median mixes those holds with the first two notes. The comb's 114.18 Hz lies within about 19 c of that held sub-octave; it is not a reference for this file (0.5 s windows certify any value from 101.8 to 154.0 Hz). Since N2 fails at its registered 0.5, a compiling demotion candidate under these rules would read NOT-REPRODUCED, so none is registered under them. The row's premise is refuted and it is re-scoped to the stale hold across the second-to-third note change.
- Harness after the run: pitch-ranks-render.yml runs on workflow_dispatch only, so a later push under tools/corpus-level/ does not repeat the amdemote leg that cannot build.

## Pre-registration v2: a below-floor reading publishes nothing, 2026-12-21 (rank 11, row defect-piano-low-a1-tau-sensitive)

- Scope, variants (with floorzero in place of floorconf), rules T0, T1, R1, R2 and R3 and the verdict criteria: unchanged from the rank 11 pre-registration above.
- Evidence before this text: the v1 verdict (run 50866016823): T0, T1, R1 and R3 pass; R2 fails because a below-floor reading that is no longer accepted leaves the output holding the value under the clamp (cymbal_inharmonic 827.6 Hz, violin_high_sulE_C7E7 61.2 Hz); exact 60.0 Hz readings were still accepted (1 to 8 block ends on three files).
- Candidate v2: `docs/witness/pitch-ranks/pitchtracker_ac_floorzero.dsp`, sha256 48350470f62c5093414aa4ff50597fa39b41b4f4e453aa8f4b0a04b51b9f47fd. holdLastGood takes inTrackRange = rawFreqUnclamped > minTrackHz (strict); a ready, confident reading inside the range is accepted as before, and a ready, confident reading at or below the floor clears the output to 0, as a falling gate edge does. Where base publishes the 60.0 Hz clamp and then holds it, v2 publishes 0 and holds 0; everywhere else the two are identical. Both 60.0 and 0 are outside the pin-rule fields, so settled_hz and voiced_blocks should equal base on every input and only the raw fields fall.
- Run: pitch-ranks-render.yml (sha256 40cd63ae4a2923c64fe994eafdfe39f096dbe6b77328a5fe61eb6f35a494916b) by workflow_dispatch on the commit carrying this text, matrix base-norm, base-norm-tau02, floorzero-norm, floorzero-norm-tau02, native floorzero, judges rank 11 only (`tools/pitch-ranks/judge-all.sh` sha256 8f668b859de7464d6302945b24a27c552cb71bf038a2d2a20d5cceb846019a77 takes the ranks to judge).
- Judge v2: `tools/pitch-ranks/judge_rank11.py` sha256 83462b90eb535e246a3829e3f59987b348230a5b7d5fba0bbe6faa678b5875ac (v1 with the candidate name as one constant; self-test on the synthetic tables: ADMIT exit 0, absent root REFUSED exit 2).

## Run 3 record: pitch-ranks-render run 50869917202 on 7abf484b, rank 11 v2, 2026-12-21

- No rule was read. The floorzero candidate at the shipped tau compiled inside faust `-t 600` (7.7 min job) and rendered, but the floorzero + corr-tau-0.02 codegen stopped on the `-t 600` alarm (exit 142 at 10.0 min), so floorzero-norm-tau02 has no table and the judge printed REFUSED before any rule. The same patch on floorconf needed a 9.1 min job in run 1, so the tau 0.02 builds sit at the edge of the 600 s budget.
- Harness change for the rerun, no rule or threshold changed: the two corr-tau-0.02 builds, which are the row's probe and no shipped configuration, get `-t 1500`; the shipped-tau builds keep `-t 600`, the budget every pitchtracker_ac compile in CI has and the landing condition for the candidate. Workflow sha256 5d79ab42375ed4c3c70cec5649964f49f0789782b673f9abcef7c16f9a7a5ec9.

## Verdict v2 and pre-registration v3: rank 11 (row defect-piano-low-a1-tau-sensitive), 2026-12-21

- Verdict v2, run 50872363467 on 4574f592 (judge rank 11 only, read once): REJECTED R2. T0 PASS (5251 raw voiced blocks at tau 0.01, all the 60.0 Hz clamp, none at 0.02), T1 PASS (none at either tau), R1 PASS, R3 PASS. R2: every input with floor blocks in base keeps settled_hz and voiced_blocks identical in floorzero at both taus (piano_low_A1, cymbal_inharmonic and sine_55.69 stay unvoiced; violin_high_sulE_C7E7 780.611 Hz, vocal_tenor_operatic_PD 137.459 Hz, xylophone_run_C7B7 572.991 Hz unchanged), but at tau 0.02 one vocal_female_vibrato block end still reads within 0.001 Hz of 60.0 (a reading just above 60.0 Hz, accepted by the strict comparison, inside the pin rule's 0.001 Hz tolerance), and R2 requires none. Codegen: floorzero-tau02 built in 7.6 min this time against the alarm in run 50869917202.
- Candidate v3: `docs/witness/pitch-ranks/pitchtracker_ac_floorband.dsp`, sha256 9a0c3b14869ff8ac311c90d1a8cb42113a407ddb07b0d5f839b3af29ca07a647: v2 with inTrackRange = rawFreqUnclamped > minTrackHz + floorToleranceHz and floorToleranceHz = 0.001, the band render_corpus.py's pin rule already treats as the floor. Such a reading comes from a refinement at the 60 Hz grid floor that barely moves (lag 800 plus a vertex shift under 0.002 of the 16-sample spread), so it is the floor, not a measurement.
- Scope, variants (floorband in place of floorzero), rules T0, T1, R1, R2, R3 and the verdict criteria: unchanged. Run: pitch-ranks-render.yml sha256 1785356a4b62acb6b875fd85c95013f4f123e36b87a5502106ae14c422bef9ce by workflow_dispatch on the commit carrying this text. Judge v3: `tools/pitch-ranks/judge_rank11.py` sha256 40fc0e99aadf596a220fe7bf2f33a46524efb639d62e17ee550a2a786d30cf18 (the candidate constant only; synthetic self-test ADMIT exit 0).

## Run 5 record: pitch-ranks-render run 50874589856 on 134e7633, rank 11 v3, 2026-12-21

- No rule was read. The floorband codegen at the shipped tau stopped on faust's `-t 600` alarm on the arm build leg (exit 142 at 10.0 min), and in the x86 native leg the timbre-shift script's own compile (test/pitch-tracker-transient/pt_render.py, `-t 600`) died on SIGALRM, so its exit 1 is a compile failure, not a check result; the steady-state check passed. floorband-tau02, the same expression tree with another pole, built in 7.9 min in the same run, and floorzero, one folded constant away, built inside 600 s in run 50869917202. The pitchtracker_ac codegen time on hosted runners spans about 6 to over 10 min for one source, so the 600 s budget decides by runner speed, not by the source.
- Harness change for the rerun, no rule or threshold changed: every build leg gets `-t 1500`, and the native leg raises pt_render.py's `-t` to 1500 in the runner's copy only, so R3 reads the checks and not the compile budget. Workflow sha256 9febf89affba39082fd1ff08594989b96a74e27ff67c625697c1adcd3f2d8a35.

## Verdict v3: rank 11 ADMIT, landed, 2026-12-21 (row defect-piano-low-a1-tau-sensitive)

- Run 50877688063 on 46b9eb18 (judge rank 11 only, read once): RESULT ADMIT. T0 PASS: the flip reproduces on the base, 5251 raw voiced blocks of piano_low_A1 at tau 0.01, every one the 60.0 Hz clamp, none at 0.02. T1 PASS: floorband publishes none at either tau. R1 PASS: every input without a floor block is unchanged. R2 PASS: all 33 input and tau rows with floor blocks keep settled_hz and voiced_blocks identical to base and carry no floor block. R3 PASS: timbre shift and steady state exit 0.
- Landed: `effects/pitchtracker-src/pitchtracker_ac.dsp` is now the floorband candidate (sha256 9a0c3b14869ff8ac311c90d1a8cb42113a407ddb07b0d5f839b3af29ca07a647). The reference tracker publishes nothing for a confident reading at or within 0.001 Hz above the 60 Hz floor, where it published the clamp, so the 60.0 Hz half of the pin rule has no source left in the DSP; render_corpus.py keeps the rule for the 192.0 Hz pins and for older traces. The pin-rule fields of every corpus file and sine are unchanged; only the raw fields drop the 60.0 Hz blocks.
- Codegen budget: the floorband codegen took about 10 min on ubuntu-24.04-arm in both of its runs (alarm at 600 s in run 50874589856, an 11.7 min job under 1500 s here), against 6 to 8 min jobs for the base and floorzero and an alarm for floorzero-tau02 once. The landing push runs test-pitch-tracker.yml and pitch-2093-render.yml, whose faust calls keep `-t 600`; an alarm there is the codegen budget, which this record names before the run.

## Landing of rank 11 v3 reverted: the codegen exceeds the CI budget, 2026-12-21

- After 65dcb789 four of the CI compiles of the landed file stopped on faust's `-t 600` alarm (exit 142): test-pitch-tracker run 50880346745 pitchtracker-render coarse-gate and corr-tau-0.02-thr-0.80, build-lv2 run 50880346708 pitchtracker-lv2, pitch-2093-render run 50880346709 render (base). The base, corr-tau-0.02 and floor-50 renders and the native checks passed. The previous file has built inside that budget in every recorded run, so the change, not the runner, tips it over.
- Reverted: `effects/pitchtracker-src/pitchtracker_ac.dsp` is the 9277cc2a file again (sha256 74198abbd954b48553ef72af1c66b62547e07b114e212695ddd0314ab1f0b0eb). The v3 ADMIT stands on its rules; the row stays open as admitted but not landable until the same behaviour builds inside `-t 600`.
- Codegen record for the rank 11 candidates on ubuntu-24.04-arm: floorconf (accept gains one condition) 6.2 min job; floorzero (a second branch in holdLastGood's recursion) 7.7 min, its tau 0.02 build once over 600 s; floorband (the same plus one folded constant) over 600 s or about 10 min in every run. Next candidate: keep holdLastGood unchanged and pass it `ba.if(inTrackRange, rawFreq, 0.0)` as the frequency, which publishes the same values (an accepted below-floor reading publishes 0, then the hold keeps 0) with no new term inside the recursion.

## Pre-registration v4: rank 11, the floor reading passes through the hold as 0, 2026-12-21 (row defect-piano-low-a1-tau-sensitive)

- Candidate v4: `docs/witness/pitch-ranks/pitchtracker_ac_floorpass.dsp`, sha256 3e0c2d5d5ce6e0860ab7edc97852c4b8fbae2be0a47094d32ff04adb5f2caccb. holdLastGood is the base's, unchanged; process hands it ba.if(inTrackRange, rawFreq, 0.0) with inTrackRange = rawFreqUnclamped > minTrackHz + floorToleranceHz (0.001). An accepted reading at or within 0.001 Hz above the floor publishes 0 and the hold keeps 0, the values floorband publishes, with no new term inside the recursion.
- Rules T0, T1, R1, R2 and R3 and the verdict criteria: unchanged (floorpass in place of floorband). Added before the run, because v3 was admitted and could not land:
  - R4: in one codegen-time job on one ubuntu-24.04-arm runner, faust codegen of the base and of v4 alternated twice (base, v4, base, v4, `tools/pitch-ranks/codegen-time.sh` sha256 d899e2fc003ce1737c800a6b6c7e0e74fc697760f82768d4d3874daa7782ac2a), the mean v4 time is at most 1.10 times the mean base time. The base builds inside `-t 600` in every CI workflow, so a v4 within 10 % of it lands inside the same budget.
- Landing on ADMIT: v4 replaces effects/pitchtracker-src/pitchtracker_ac.dsp, and the landing push's test-pitch-tracker, build-lv2 and pitch-2093-render runs are the landing witness; an alarm there reverts it as for v3.
- Run: pitch-ranks-render.yml sha256 f8c33286f11a63dec0e712ab737de53dcb825ce981fa21dc71d3b73695f4b0ab by workflow_dispatch on the commit carrying this text. Judge v4: `tools/pitch-ranks/judge_rank11.py` sha256 ba70175f935ee42fc49ad5113732821646f4f4c3004afd8dba1da00e6435d4a0 (candidate constant and R4; self-test on synthetic tables: timings 1.025 ADMIT, 1.19 REJECTED R4).

## Verdict v4: rank 11 REJECTED R4, not landed, 2026-12-21 (row defect-piano-low-a1-tau-sensitive)

- Run 50883730109 on 8af9ee60 (judge rank 11 only, read once): RESULT REJECTED R4. T0 PASS (5251 raw voiced blocks of piano_low_A1 at tau 0.01, all the 60.0 Hz clamp, none at 0.02), T1 PASS (none at either tau), R1 PASS, R2 PASS (33 rows, pin-rule fields identical to base), R3 PASS (timbre shift and steady state exit 0).
- R4 FAIL: codegen on one ubuntu-24.04-arm runner, alternated: base 445.3 s and 443.9 s, floorpass 833.9 s and 830.8 s, ratio 1.872 against the 1.10 limit. 832 s is past the `-t 600` that build-lv2, test-pitch-tracker and pitch-2093-render give every pitchtracker_ac compile, so v4 would turn them red as 65dcb789 did. Not landed; `effects/pitchtracker-src/pitchtracker_ac.dsp` stays the 9277cc2a file.
- Finding: one select2 on the frequency that holdLastGood receives, outside its recursion, nearly doubles the codegen time of the whole tracker; the same values cost the same as v3's change inside the recursion (about 10 min). Every rank 11 candidate that publishes nothing at the floor has cost 6 to 14 min of codegen against the base's 7.4 min, so the behaviour is not landable inside the 600 s budget in this form. The row stays open: the flip is the 60.0 Hz clamp alone and is invisible under the pin rule, which already excludes it from every render gate.

## Rank 13 rerun with a 1500 s codegen budget, 2026-12-21 (owner request; row defect-pin-vocal-tenor-137-vs-certified-114)

- The owner asked for both rank 13 candidates to get the 1500 s codegen budget the rank 11 legs got (46b9eb18, 4574f592) and to be judged by their pre-registered rules. Neither has been rendered before, so no rule of either has been read; the run 50866016823 numbers in the verdict section above were computed from the base and nodemote tables only.
- Harness for this run, no rule or threshold changed: build legs base, nodemote, symdemote (v1, sha256 8b90d095) and amdemote (v2, sha256 0a4d194a), every faust call `-t 1500`, each fresh codegen timed and uploaded as codegen-<build>.txt; renders base-norm, nodemote-norm, symdemote-norm, amdemote-norm; native legs symdemote and amdemote on ubuntu-24.04-arm (the x86 runner was shut down inside the symdemote codegen in run 50857058505) with pt_render.py's `-t` raised to 1500 in the runner's copy. Workflow sha256 c26e97eb5c027602b4f0502605e6242b9c20e9fc1886bb14a0abf41714764ff2, dispatched on the commit carrying this text.
- Judge: `tools/pitch-ranks/judge_rank13.py` sha256 24bbd1a1043f801c7b8f7ef1c069dda71863fb7272a922de6088a082b5dea58a takes the candidate as an argument and reads its codegen time: v2's pre-registered B13 (codegen inside 600 s) is judged from it; v1 had no build rule, so its time is reported. `tools/pitch-ranks/judge-all.sh` sha256 b121c2cdf1c8a09d5897d189943e54cd15571219bd330013865f9e4af8a8a317 takes rank:candidate tokens. Self-test on synthetic tables: both ADMIT; amdemote at 700 s REJECTED B13.
- If either codegen does not finish inside 1500 s, rank 13 closes on its refuted premise.

## Rank 13 closed: neither candidate compiles, the premise is refuted, 2026-12-21 (row defect-pin-vocal-tenor-137-vs-certified-114)

- Run 50900308357 on cab10e55 (read once): the symdemote (v1) and amdemote (v2) codegens did not finish inside the 1500 s budget. Both build runners were shut down during faust (amdemote 9.6 min in, symdemote 13.5 min in), as were both native legs on ubuntu-24.04-arm; earlier, both stopped on the 600 s alarm (runs 50857058505 and 50866016823) and the x86 native runner was shut down inside the symdemote codegen (run 50857058505). No candidate table exists, so both judges printed REFUSED and no candidate rule was ever read. base-norm and nodemote-norm rendered as before.
- Premise refuted, from the base render (run 50866016823) and the input analysis in the pre-registration: vocal_tenor_operatic_PD is three sung notes of about 255 Hz (0.25-1.75 s), 233 Hz (1.75-3.25 s) and 273 Hz (3.25-4.5 s). The tracker reads the first two within about 30 to 55 c (medians 263.5 and 237.5 Hz) and never tracks the third: over 3.25-4.5 s it holds the second note's reading, an octave down while demoted (115.4 Hz), and 232.4 Hz without demotion (nodemote). The 137.5 Hz settled median mixes those holds with the first two notes. The comb's 114.18 Hz is no reference for this file: on its 0.5 s windows the comb certifies a different value in every window, from 101.8 to 154.0 Hz, and its whole-file value lies within about 20 c of the held sub-octave. "137.5 Hz is 321.7 c from a certified 114.18 Hz" therefore compares two artefacts and names no defect of its own.
- Closed. The remaining tracker behaviour, holding the second note through the third, is the stale-hold class already on record (archive#energy-floor-sweep, the hold that never releases on a note change); a candidate for it needs its own row and pre-registration, and any change to corrPeakAt's denominator is outside the codegen budget.

## ADR-091 — The KO follows the loops: Link is steered to them, and the clock never bursts or jumps (2026-12-22, specs/mc-420-ko-sync.md)

**Partly replaced by ADR-168:** a receiver starts with the first loop, on that loop's top, not on the first bar after power-on, and gets its clock ahead by its own lead. Steering Link to the loops and pulses that never burst stand.

**Context.** On a field trip heavy APC25 use seemed to displace the KO's position. `tools/ko-sync` runs the real aloop on a virtual sound card with a fake APC25 (1000 messages a second) and a fake KO port, timestamps every clock byte and the instant every loop click is heard, and replays the bytes into two model receivers: one that applies Song Position while playing and one that ignores it. The old build failed all six 10-minute scenarios, the one without any APC traffic included. Live latency stayed at about 5.5 ms in all of them: position moved, latency did not.

**Causes.**
1. With no Link peer nothing tied the loops to Link. Loops advance by audio samples, the clock by the system clock, so crystal mismatch accumulated and every xrun shifted the loops for good. Telemetry's phase error read 0 because that branch wrote 0.
2. Every 64 beats the clock sent Song Position in place of a pulse: a receiver that ignores it lost a pulse, one that applies it jumped to Link's absolute beat, although it had been started at an arbitrary one.
3. A deadline that landed a microsecond early was read as unknown and waited a quarter pulse: ticks were 15.7 to 25.9 ms apart (nominal 20.8).
4. After a delay up to 24 pulses went out back to back.
5. A full MIDI port (EAGAIN) was taken for an unplugged one: closed, reopened up to 2 s later and started again.

**Decision.** With no peer `LinkBridge::followLoops` (`src/link/loop_steering.h`) moves the Link beat to the loops, at most 2 ms per 200 ms, so the KO, the metronome and any later peer share the loops' timeline; with peers the loops still trim to Link. `ClockFollower` (`src/control/clock_follower.h`), one per output, sends every pulse once and in order, at 2/3 to 3/2 of the nominal spacing while it catches up. A jump of over a beat, or a new loop length the receiver is not aligned to, restarts it on the next loop top (Stop, Song Position 0, Start, tick; the top is the loop length rounded up to whole bars, at most 16 beats). Song Position is never sent while a receiver plays. The first Start also waits for a loop top; ticks run before it. The clock thread only reads the lock-free Link snapshot, sleeps to absolute deadlines and writes; another thread scans cards, opens and closes ports and logs. Telemetry `midi_clock`: `outputs`, `ticks`, `restarts`, `port_full`, `max_late_us`.

**Witness.** `tools/ko-sync/matrix.sh <aloop> <out> 600`, worst per-minute displacement of the KO against the loops (receiver ignoring / applying Song Position), old build then new:

| scenario | old, ms | new, ms |
|---|---|---|
| no APC traffic | 208 / 149 | 0.5 |
| APC flood | 95 / 318 | 0.2 |
| flood, card +100 ppm | 84 / 295 | 0.5 |
| flood, 70 ms audio stall every 20 s | 937 / 879 | 1.3 |
| flood, 180 ms clock stall every 600 writes | 284 / 238 | 0.2 |
| flood, port full every 1500 writes | 945 / 315 | 0.4 |

In that run the clock-stall case still failed on 48 pulses sent right after a stall inside the port write; pulses are now stamped after the write. The final build passes all six (240 s each, no short interval, per-minute displacement at most 1.4 ms). An xrun or stall still displaces the KO at that instant (69 ms and 117 ms worst in the final run); it is steered back within seconds instead of staying. `test/clock-follower` runs the follower and the steering in CI (red check: without the shortest spacing the stall case fails). It replaces `midi-clock-pulse-resync.js`, a model of the old code whose receiver obeyed Song Position mid-play and so passed.

**Clock thread.** 1.10 % CPU and 237 wakes a second before, 0.20 % and 95 after (host, `tools/ko-sync/threads.py`).

**Not measured on hardware.** The host has no real-time priority and no real KO. How an EP-40 takes Stop and Start within a millisecond, and its phase against aloop's audio over an hour with the real APC25, is stage 3.

**Supersedes** the phrase-turn relocation and the 24-pulse burst.

**Revised 2026-12-22 (specs/mc-420-better-instrument.md item 19; decision: the KO starts on the next bar, never a whole phrase later).** The restart top is one bar (96 pulses) at Link beat 0 mod 4 for every loop length; the follower takes no loop quantum, so a quantum change or a clear-all never restarts a receiver. A jump of more than a beat, such as a new first loop, restarts it on the next bar: Stop, Song Position 0, Start, tick. It never waits for a loop top: the spec's phrase anchor (Link beat 0 mod 16) could hold the KO silent for up to 16 beats. `midi_clock_lead_us` (default 0) sends every pulse that much earlier for the receiver's own response time; the 2/3 to 3/2 interval clamp absorbs the step. No playback delay is added, because the Link timeline is already the heard time (b5e8c969). The clock goes out of every rawmidi card that is not a controller, and out of every cable of a USB MIDI interface, so a KO or drum machine on DIN out follows like one on USB. Witness: `test/clock-follower` (a KO plugged in at any beat starts at most 4.000 beats later on a bar; a 16-beat first loop restarts 4.000 beats after the press, a 3-beat one 1.000 beat after; a clear-all causes no restart; a 10 ms lead and a 15 ms delay held within 0.7 us), `test/clock-routing` (Pisound, MIDISPORT 4x4 one port per cable, VirMIDI), and the host virmidi witness (F2 00 00 FA F8 101 us from the bar line, 24 pulses a beat, worst 994 us off the Link pulse).

## ADR-092 — The MIDI thread sleeps to the metronome flash instead of spinning (2026-12-22, specs/mc-420-efficiency.md stage 6)

**Context.** The MIDI thread, SCHED_FIFO on the shared control core, busy-waited up to 2 ms before every beat-pad change, and under controller traffic a flash waited for the next 10 ms housekeeping pass.

**Decision.** `ppoll` with a microsecond timeout to the next change; a wake at or past a due flash runs housekeeping at once.

**Witness.** `tools/ko-sync`, 30 s windows, old then new: thread CPU 1.13 to 0.20 % quiet, 3.87 to 2.43 % at 1000 messages a second. Flash lateness (`leds.py`, 95th percentile) 0.02 to 0.22 ms quiet, 8.28 to 0.18 ms under flood; 134 of 134 beats flashed in each run.

## ADR-093 — The audio thread remembers its last tan, pow and log (2026-12-22, specs/mc-420-efficiency.md stage 6)

**Context.** The generated Faust stages compute `tan(pow(...))`, `log`, `pow` and `tanhf` per sample from controls and pitch values that hold still for thousands of samples. The per-sample loop phase took a double `fmod` whose result is the input, or the input less one loop length.

**Decision.** `src/dsp/remembered_math.h`: inside the two Faust namespaces those functions return their last result while the argument's bits are unchanged, and `foldOnce` replaces the `fmod` (a compare, a subtraction below two lengths, `fmod` beyond). The .dsp files and the Faust flags are unchanged.

**Witness.** `tools/efficiency/faust-stage.cpp`, pre plus post stage, callgrind instructions per audio second less set-up: idle 91.2 M to 79.4 M (-12.9 %), noise input 129.3 M to 117.9 M (-8.8 %). Output hashes over 10 s of each are identical with and without it. `test/remembered-math` (CI): 12 million results equal to libm and `fmod` bit for bit. CPU of the whole audio thread did not separate the builds: this host's noise is larger than the gain.

## Cause of the tracker's codegen time, 2026-12-22 (rank 11, row defect-piano-low-a1-tau-sensitive)

- Measured with pitch-codegen-profile.yml, faust 2.70.3 built from its release source with counters, on ubuntu-24.04-arm (Neoverse-N2). No render and no rule of this row was read from it.
- First hypothesis, refuted by run 50942520155: the vector compiler's recursion walk (`generateCodeRecursions` re-walks shared signals). Remembering walked signals cuts the walk from 126990 to 5854 calls and leaves the time unchanged (base 497.0 s against 499.4 s). In every arm the time is block-diagram evaluation: base 487 of 497 s, floorband 474 of 483 s, floorconf 537 of 548 s, floorpass 921 of 941 s, floorzero 702 of 723 s; code generation itself takes 0.2 s.
- Cause, run 50948508230: when a named function is applied, `applyList` in the evaluator prints each argument as unshared text to build a cosmetic name, then keeps at most 1023 characters of it. The tracker's shared signals are small as a graph (about 2070 signals) and very large as text. In the base this prints 10.09 GB in 414 s: 8.78 GB inside `ba.if`, which is a library function, and 1.13 GB for the three arguments of `holdLastGood`. With `-sn` (simple names, no argument text) the base takes 76.0 s and the generated C++ is identical.
- This is why v3 and v4 cost so much: they put new `ba.if` calls or new named arguments around the tracked frequency, so its text is printed again. The recursion is not the cause, and the record's earlier suspicion of a term inside `holdLastGood`'s recursion is withdrawn. `select2` and the infix operators are primitives, not named functions, and print nothing.

## Pre-registration v5: rank 11, one gate on the published output, 2026-12-22 (row defect-piano-low-a1-tau-sensitive)

- Candidate v5: `docs/witness/pitch-ranks/pitchtracker_ac_floorgateprim.dsp`, sha256 8c1af935ddf4aa02380a9c394d7fccab1fb2a742c7e6cf28eb428d0b5afb9ca0. Two changes from the base. The output is `select2(heldHz > minTrackHz + floorToleranceHz, 0.0, heldHz)` with floorToleranceHz 0.001 and heldHz the base's holdLastGood, outside every recursion. Every `ba.if(c, t, e)` after pickFundamental is written as `select2(c, e, t)`, which is ba.if's own definition.
- Same behaviour as v3: v3 publishes and holds 0 where the base accepts a reading at or under 60.001 Hz; the base holds the clamped reading there, at most 60.001 Hz, until the next accepted reading or falling gate edge, and v5 publishes 0 for exactly that time. The gate could equally sit where a consumer reads the output (render_corpus.py's pin rule already does this for the settled fields); it goes in the DSP because this row is about what the tracker publishes.
- Known before this text, from the codegen profile only: the generated C++ of v5 differs from the base's in one statement, the output, which becomes `((fRec0[i] > 60.001f) ? fRec0[i] : 0.0f)`, apart from the declared file name; its instrumented codegen took 59.5 s against 492.2 s for the base. No v5 render exists.
- Variants: base-norm, base-norm-tau02, floorgateprim-norm, floorgateprim-norm-tau02 (normalised gate). Rules T0, T1, R1, R2 and R3 unchanged, with floorgateprim as the candidate, and v4's R4 unchanged (alternated twice on one runner, mean candidate time at most 1.10 times the mean base time). Added:
  - R5: every candidate codegen exits 0 in under 540 s: on ubuntu-24.04-arm the shipped source, corr-tau-0.02, coarse-gate, floor-50, corr-tau-0.02-thr-0.80 and the lv2.cpp architecture; on ubuntu-latest every faust call of the two native checks; and both alternated rounds. A missing leg is REFUSED. The limit applies whatever the runner; the CPU model of each leg is recorded.
  - R6: at both taus and for every input, each candidate block end equals the base block end with values at or under 60.001 Hz replaced by 0.
- Regression list on landing: test-pitch-tracker, build-lv2, pitch-2093-render and ceiling-dedup green on the landing commit; any red reverts it.
- Verdict: ADMIT when T0, T1 and R1 to R6 pass; T0 failing is NOT-REPRODUCED; otherwise REJECTED with the failing rule names. The judge is read once.
- Run: pitch-ranks-render.yml sha256 c8bbc45cfde85cff3b256a70dba147a7f4d16669d2d9175b68554f835996aa12 by workflow_dispatch on the commit carrying this text, timings through `tools/pitch-ranks/timed-faust.sh` sha256 0dd5a3d014d67a692903728828adf811f5ea0e667ec2465a1e8284538de94e9a and `tools/pitch-ranks/codegen-time.sh` sha256 d899e2fc003ce1737c800a6b6c7e0e74fc697760f82768d4d3874daa7782ac2a. Judge v5: `tools/pitch-ranks/judge_rank11.py` sha256 3ff569d419c077ced9d4495726c7ff200e41f3cf0e3756ea12b2788398ebca98; self-test on synthetic tables: ADMIT for consistent tables; REJECTED T1,R2,R6 with the clamp left in, R6 for one changed block, R4 for ratio 1.11, R5 for a 541 s leg; REFUSED for a missing leg and for an absent root.

## Verdict v5: rank 11 ADMIT, landed, 2026-12-22 (row defect-piano-low-a1-tau-sensitive)

- Run 50950509222 on d6f2e39a (judge rank 11 only, read once): RESULT ADMIT. T0 PASS: 5251 raw voiced blocks of piano_low_A1 in the base at tau 0.01, all the 60.0 Hz clamp, none at 0.02. T1 PASS: v5 publishes none at either tau. R1 PASS. R2 PASS: all 33 input and tau rows with floor blocks keep settled_hz and voiced_blocks and carry no floor block. R3 PASS: timbre shift and steady state exit 0. R6 PASS: every block end is the base's, with values at or under 60.001 Hz replaced by 0.
- R4 PASS: on one runner, alternated, base 290.8 s and 291.4 s, v5 36.3 s and 36.4 s, ratio 0.125.
- R5 PASS, limit 540 s. ubuntu-24.04-arm (Neoverse-N2): shipped source 52.6 s, corr-tau-0.02 52.2 s, coarse-gate 52.2 s, floor-50 52.5 s, corr-tau-0.02-thr-0.80 52.5 s, lv2.cpp 52.8 s. ubuntu-latest (Xeon 8573C): 51.9 s and 9.9 s.
- Profile leg finished after the pre-registration (run 50948508230): v4 floorpass prints 19.59 GB of argument text against the base's 10.09 GB, 1.94 times, which matches its 1.872 codegen ratio.
- The hosted arm runners are not all the same CPU (Neoverse-N2 and Neoverse-V3 were seen), so one source's codegen time differs between runs. Compare two sources on one runner only.
- Landed: `effects/pitchtracker-src/pitchtracker_ac.dsp` is v5, sha256 8c1af935ddf4aa02380a9c394d7fccab1fb2a742c7e6cf28eb428d0b5afb9ca0. The landing witness is test-pitch-tracker, build-lv2, pitch-2093-render and ceiling-dedup on this commit; any red reverts it.

## ADR-094 — A step back in the master phase is not a turn, and lost time is skipped (2026-12-22, specs/mc-420-ko-sync.md)

**Context.** The owner heard the bassline loop move by exactly one beat, several times, after a while of playing. The loop engine counted a turn of the first loop whenever its phase was lower than one sample before. Shuffle moves that phase back by up to 40 ms at every off-beat cell, and its four pads are the flashing metronome pads. Every loop longer than the first one then moved by a whole first loop: one beat when the first loop is one beat long. Loops as long as the first one, or shorter, never moved.

**Decision.** A step counts as a turn only when it is longer than half the first loop, and it has a direction: down is one turn on, up is one turn back. `dsp/loop.dsp` and `tools/loop-quantization-sim/looper.js` carry the same rule.

An xrun or discarded capture also paused every loop while the KO played on. `LostTime` (`src/dsp/lost_time.h`) counts those frames, exactly for a discard and from the clock after an xrun, and `LoopEngine::skip` moves the loops, the running takes and the sample count over them. Playing loops fade back in over 5 ms. The KO is no longer pulled back to late loops. Telemetry: `skipped_frames`.

CLEAR_ALL also puts the shuffle and gate pads back to off, as it already did for the sound. `ko2_device_match` takes a comma-separated list: the owner's KO is an EP-133.

**Witness.** `test/loop-slip` runs the real engine. Before: shuffle moved a 4-beat loop over a 1-beat first loop by 2 beats (net) and a 16-beat loop over a 4-beat one by 4; a 100-sample step back moved it by exactly +1.000 beat. After: 0.000 in all eight cases, with stalls of 5000 and 60000 samples and one inside a take.

**Hour run, same scenario as ADR-091's matrix.** 61 minutes, 175,671 clock ticks: the KO stayed within 0.82 ms of the loop in every minute (median error per minute), 0 bursts, 0 position changes while it played, latency 4.7 to 5.7 ms with no trend. The largest single error, 125.8 ms, is the clock-thread freeze the test injects.

## ADR-095 — Sound starts before networking and sshd (2026-12-22, specs/mc-420-efficiency.md stage 6)

**Partly replaced by commit 14fa44d8 (docs/BOOT-TIME.md):** `sound-prep`, `audio-setup` and `aloop` are in the boot runlevel, ahead of `local`. Sound before networking and sshd stands.

**Context.** ADR-041 says no network on the way to the first audio block, but aloop's service said `after local`, and Alpine's `local` says `after *`. OpenRC therefore started every other service first and dropped aloop's own `before sshd` without a message. The netboot image also had networking in the boot runlevel. Sound waited for eth0's DHCP and for sshd to make its host key.

**Decision.** aloop is `need localmount; before autoap networking sshd`, autoap is `need localmount; before networking sshd`, and networking is in the default runlevel on every image. The boot runlevel, with `local` and the RT tuning in it, still ends before the default one starts, so nothing is lost. Adding `before networking` alone was tried first and changed nothing. `image/sound-first.sh` checks it in both image validators and in `test/sound-first`.

**Witness.** `tools/efficiency/boot-vm.sh`: Alpine 3.20.3's own packages and our netboot overlay in an emulated 4-core Cortex-A53. Seconds of VM time until the aloop process exists (emulated CPU, so compare the columns, not a Pi). The runs shared the host with others, so 1 to 3 s of each figure is load.

| | before | after |
| --- | ---: | ---: |
| no DHCP server answers | 47.5 | 26.0 |
| end of `local` to aloop, no DHCP | 2.9 | 1.3 |
| DHCP server answers | 25.9 (run alone) | 26.0 (three at once) |

DHCP without an answer costs about 18 s, a real-time timeout, so a Pi loses the same. With an answer, networking and sshd now start after aloop, but the two runs are not comparable enough to give a gain. Not yet timed on a board.

## ADR-096 — The playback gate comes down to what the last 20 seconds needed (2026-12-22, specs/mc-420-ko-sync.md)

**Replaced by ADR-099:** the gate covers the second-largest stall of the last 180 s.

**Context.** ADR-090's gate decays after 20 s with no stall at all, and a stall is anything over 96 frames of lateness. The owner's direct soak (snd-aloop, no PipeWire, ring 1024) showed the result: one xrun at 117 s doubled the gate from 576 to 960, the round trip went from 640 to about 1015 frames (13 to 21 ms), and it stayed there, because a stall of 5 ms came about every 10 s. Such a stall needs about 300 frames. Monitoring and sampler notes go through the same buffer, so they become late together.

**Decision.** The gate remembers, per level, until when that level is needed (20 s after the last stall that asked for it) and steps down, one period every 2 s, to the highest level still needed. Raising is unchanged. A large stall that returns after the gate has come down costs one more xrun; before, it was bought off with permanent delay.

**Reach.** The gate can only rise when the ring holds more than the floor: a KO as the instrument (1024 frames) or `instrument_periods`. At block 64 an interface with 2 to 4 periods cannot show this growth. At blocks of 128 and more a two-period ring had room above its start, so the gate could rise there until the amendment below.

**Witness.** `test/playback-pacing`, one 30 ms stall, then 5 to 6 ms every 10 s: before, final gate 960 and round trip 1024, 3 xruns; after, 576 and 624 to 640, 3 xruns. The other patterns are unchanged (28 xruns against 24 for the fixed ceiling, floor held, burst decays).

KO rig, 4.7 minutes of the jam, ring 1024, a 6 ms stall every 8 s and one 45 ms freeze at 60 s:

| | before | after |
| --- | ---: | ---: |
| gate at the end, frames | 960 | 640 |
| round trip at the end, frames | 1024 | 757 |
| monitoring latency, median | 21.4 ms | 15.9 ms |
| sampler note, median (holds a fixed lead-in of the test sample) | 27.3 ms | 20.6 ms |
| xruns | 6 | 3 |

**An hour of jam with ring 1024 and no slack.** About 1,775 actions per run; the stalls are this desktop's own. Old is the build before ADR-091, stuck is ADR-094 with ADR-090's gate rule, now is 1e9ec63b.

| | old, seed 1 | now, seed 1 | stuck, seed 2 | now, seed 2 |
| --- | ---: | ---: | ---: | ---: |
| dropouts in the hour | 8337 | 15 | 9 | 12 |
| whole-beat loop moves | 1298, from minute 2.87 | 0 | 0 | 0 |
| KO off the loop, worst minute | 11 s | 3.9 ms | 3.9 ms | 3.8 ms |
| monitoring latency, mean | 5.7 ms | 10.3 ms | 12.8 ms | 10.7 ms |
| monitoring latency, 95th percentile | 6.3 ms | 18.2 ms | 21.4 ms | 18.4 ms |
| time with a round trip over 15 ms | 0 % | 11 % | 28 % | 12 % |

The old build keeps its latency by dropping out 2.3 times a second. The gate now returns after each stall instead of staying up, and no run ends higher than it began. It still rises for 20 s or more after a stall of 10 ms or longer, which this desktop has and a Pi with the RT kernel should not; that reading is open.

**The owner's direct soak** (70 minutes, snd-aloop, a build before this change): click round trip 13.4 ms, then 21.0 ms from minute 2 to the end, gate 960, 4 xruns, no trend after the step. Its report said `FLAT`, because it compared the last five minutes with the first five. It now says `STAYS_UP` (`floor_rise_ms`).

**Amended 2026-12-23 (owner: no delay that changes by itself).** On a two-period ring the gate keeps its starting value at every block size, also in a storm of dropouts: `risingCeilingFrames` lets it rise only to a ceiling of two periods or more. No two-period ring reaches that, because its ring less one block is always under two periods. A longer ring whose configured ceiling is under two periods does not adapt either. A two-period ring is not paced (ADR-100), so the old rise moved `playback_gate_samples` and the unused setpoint, not the delay; `test/playback-pacing` storms rings of 2 x 32 to 2 x 512 frames at margins of 64, 192 and 640 and reads the same round trip before, during and after. With the old rule the same test fails at 128, 256 and 512.

Earlier jams showed no growth because the rig's host slack hid late blocks and its ring was 256 frames; `KO_PERIODS` is new. The sampler probe now matches a chirp in the sample instead of a loudness threshold, whose readings (2 to 55 ms) were not latencies.

## ADR-097 — The first loop is timed from its own press (2026-12-22, specs/mc-420-ko-sync.md)

**Context.** An hour jam put the KO 512 ms away from the loops from minute 16 to minute 23. When the first loop ends, the control thread writes `cmd/master_len`, prints the tempo line to the log, and only then writes `rec` 0. An audio block that ran in between created the master with the press and the length of the take before it. The loops then went on from a wrong position and Link, and with it the KO, was set to an old press. A slow log write makes the gap longer, and one in the field goes to an SD card.

**Decision.** The control thread names the looper in `cmd/master_looper` before it writes `cmd/master_len` (release and acquire), and the audio thread takes the phase and the Link origin from that looper's own press, whether its take has already stopped or not. This is thread order only: `dsp/loop.dsp` and the simulator have no such gap and stay as they are.

**Witness.** KO rig, 7 minutes, a first loop about every 10 s, distance between the loop phase and the samples counted since the press (more than 1.5 ms is a miss):

| | before | after |
| --- | ---: | ---: |
| 3 ms stall in the log line (`KO_TEMPO_LOG_STALL_MS=3`) | 38 of 39 missed, up to 2317 ms | 0 of 39 |
| no stall | 0 of 39 | 0 of 39 |

Without a stall it is rare: 1 of 44 first loops in four hours of jams.

**Hour jams, the build before ADR-091 against ADR-094.** Two seeds, 60 minutes each, about 1,800 actions: record, overdub, erase, clear, mute, tempo changes, knobs, keys, shuffle, sampler notes.

| | before | ADR-094 |
| --- | ---: | ---: |
| loops first move by whole beats | minute 2.85 and minute 0.30 | never |
| moves counted over all loops | 1727 and 1686 | 0 and 0 |
| KO off the loop, worst per minute, median | 114 and 73 ms | 1.9 and 1.7 ms |
| KO off the loop, worst | 247 and 186 ms | 4.4 ms, and 513 ms from the fault above |
| monitoring latency, 5-minute medians | 5.3 to 5.7 ms | 5.3 to 5.8 ms |

Gate, round trip, memory, pool, MIDI and LED times did not grow in any of the four. These runs had a 256-frame ring and host slack, so they cannot show the latency growth of ADR-096.

## Landing of rank 11 v5 confirmed, row closed, 2026-12-22 (row defect-piano-low-a1-tau-sensitive)

- On 4d771ac2 all four landing workflows are green: test-pitch-tracker 50952559215, build-lv2 50952559262, pitch-2093-render 50952559240 (all five legs) and ceiling-dedup 50952559426. ceiling-dedup issues no verdict: its baseline is anchored to an older tracker, so it compiles nothing and only records the stale baseline.
- Step times on 4d771ac2, codegen plus C++ build, each under `-t 600`: test-pitch-tracker base 40 s, corr-tau-0.02 58 s, coarse-gate 57 s, floor-50 58 s, corr-tau-0.02-thr-0.80 59 s; pitch-2093-render base 57 s; build-lv2 pitchtracker-lv2 82 s including the bundle.
- The row is closed: the reference tracker publishes nothing for piano_low_A1 at either tau. It still does not track 55.69 Hz, which is below its 60 Hz grid.

## ADR-098 — A first press shorter than one beat at 999 bpm sets no tempo, and a take that never ran frees its pad (2026-12-22, specs/queue/mc-420.md item 3)

**Context.** The first direct soak logged 25 `[diag-finish-stuck]` lines, "finish pending about 500 ms, 3,600 to 12,000 frames short". All 25 are takes stopped early that the quant list extends (6.4 beats to 8, for example). At about 505 ms they had recorded the press length plus 503 ms at full speed, and they went on to their target. The path cannot move a loop by a beat: the length is fixed at the press. The line fired after 500 ms whatever the wait was.

The same line, 531 times in one jam whose audio card never opened, was a real fault. A first loop stopped before audio reached it was rounded up to 64 samples, set the session to 45,000 bpm, and its pad then refused every press. A bounced pad does the same to the tempo with audio running.

**Decision.**

- A first loop shorter than one beat at 999 bpm (60 ms, the fastest tempo Link carries) is dropped and erased. Tempo, phrase and Link stay as they were, and the next press records.
- A pending finish counts as overdue only after four times its remaining length plus 500 ms (varispeed slows the write head). If the engine then shows no take running, the pad is freed; otherwise the line is logged.
- `tools/loop-quantization-sim` has the same rule; `exponent-quantize.js` checks bounces of 0, 20 and 50 ms.

**Witness.** KO rig, 2 minutes, a 20 ms double press before each of ten first loops (`KO_BOUNCE_MS=20 KO_CLEAR_EVERY=9,14 tools/ko-sync/jam.sh`):

| | before | after |
| --- | ---: | ---: |
| bounces that changed the session tempo | 10 of 10, to 999 bpm | 0 of 10 |
| KO off the loop, worst | 3,603 ms | 0.4 ms |

## ADR-099 — One stall costs its own dropout, and the gate stays under 15 ms unless stalls come in a storm (2026-12-22, specs/queue/mc-420.md item 1)

**Context.** After ADR-096 every stall over 96 frames still raised the gate for 20 s or more, by twice its lateness, and an underrun doubled it. One stall of 10 ms took the round trip to about 21 ms, and an hour of jam spent 11 to 47 % of its time above 15 ms.

**Decision.** The gate covers what recurs, not what happened once.

- A stall the floor already covers is ignored. Stalls within 50 ms count as one. A stall needs its lateness plus 2.5 periods.
- The gate covers the second-largest stall of the last 180 s, and at most 640 frames (round trip 14.7 ms). One stall therefore changes nothing.
- Four stalls within 20 s that each need 576 frames or more are a storm: the gate goes to `playback_gate_ceiling_frames` (960), as before. That is the EP-133 as the instrument, with 3.6 such stalls a second. It never happened in the four jam hours.
- It steps down one period every 2 s, as before.

**How the numbers were chosen.** A replay of the stalls of four recorded hours, checked against the gate and the dropouts those hours really had (gate within 3 %, dropouts 16, 15, 51 and 50 against 20, 18, 61 and 59). A first version, the second-largest stall of 60 s, ran for two of those hours: 10.5 ms mean delay against 13.2, but 64 and 66 dropouts against 24 and 24, so it was not shipped.

**Witness.** `test/playback-pacing`: one 10 ms stall in 900 s leaves the gate at 192 and costs one xrun; the EP-133 pattern costs 41 xruns over ten runs (28 before, 24 with the gate fixed at 960; the difference falls in the first minute); 0.5 to 1 ms jitter never leaves the floor.

KO rig, 60 minutes of jam, ring 1024, no slack, both builds at the same time on their own cores:

| | before, seed 1 | now, seed 1 | before, seed 2, with a 10 ms stall every 400 s | now, seed 2, same stalls |
| --- | ---: | ---: | ---: | ---: |
| dropouts in the hour | 26 | 19 | 34 | 31 |
| time with a round trip over 15 ms | 23 % | 0 % | 47 % | 2 % |
| monitoring latency, mean | 12.4 ms | 11.3 ms | 15.3 ms | 11.4 ms |
| monitoring latency, 95th percentile | 21.8 ms | 14.7 ms | 22.3 ms | 14.7 ms |
| gate changes a minute | 6.5 | 0.9 | 8.7 | 1.0 |
| KO off the loop, worst | 5.2 ms | 4.6 ms | 5.2 ms | 4.4 ms |
| loop slips | 0 | 0 | 0 | 0 |

The stalls are this desktop's own; how many a Pi has is still to be read there. While stalls recur the gate sits at 384 to 640 frames, not at the floor.

**Also seen.** A take keeps the punch speed that is held when it ends. In seed 1 a half-speed punch pressed 0.15 s after the stop press, while the take ran on to 16 beats, left that loop at half speed. That was the rule until ADR-102; `jam-report.py` lists such takes as `takes_ended_in_a_punch` instead of counting 127 slips.

## ADR-100 — A two-period ring paces itself; the capture ring stays two periods (2026-12-22, specs/queue/mc-420.md item 00)

**Amended by ADR-155:** the ring paces itself, and its round trip is held after a silent USB gap.

**Context.** Since ADR-087 (8f70538b, 2026-12-19) the audio thread slept whole periods before each capture read, to hold playback at the gate. On a ring of two 64-frame periods (128 frames) there is no room for that sleep: 3 frames (60 us) of oversleep overrun the capture ring. The Pi 4 overran it 149 times a second and lost about 80 % of the audio. 99015bbf answered with a 1024-frame ring; the owner rejected the added latency and f927371e withdrew it.

**Decision.**

- The ring stays two periods. No fix deepens it.
- Where the ring is shorter than one block plus two periods, the blocking capture read is the only clock: no pacing sleep, no capture discard, no servo step. After an xrun, playback is refilled to exactly one ring.
- Rings of three or more periods keep the pacer, the gate and the servo.

**Witness.** Pi 4, MC-420 (`hw:A4`) at 64 x 2, buffer 128 frames in both logs, 2.6-minute sessions with loops, played notes and 82 probes, round trip by sound from the injected note to the Scarlett (synth included). Medians of the three probe blocks of each session, valid captures only:

| build | sessions | dropouts a minute | round trip by sound |
| --- | ---: | ---: | ---: |
| 7b6029f1, before 2026-12-19 | 1 | 0 | 10.1 to 10.8 ms |
| c066174b, paced | 1 | 8,859 | 28.9 to 29.1 ms |
| 0a85024e, this rule | 4 | 0 | 8.8 to 9.1 ms |

A three-period ring with the gate at 192 frames reads 11.6 to 12.8 ms with 0 to 1.5 dropouts a minute. Two more sessions of the fix and four of the old build also had 0 dropouts, but the host lost capture audio during them, so their latency is not used. `test/playback-pacing`: 0 xruns held by the ring against 135,206 paced.

## ADR-101 — No state of a Pi waits for a hand on its power (2026-12-22, specs/queue/mc-420.md item 0)

**Partly replaced by ADR-116 (a dead or hung aloop is restarted within a second, without a board reset) and ADR-119 (the deadlines in the initramfs).**

**Context.** A panic, a hung kernel, a dead aloop or a failed boot step left the Pi stopped or in a shell nobody could reach, until someone cut the power.

**Decision.**

- `kernel/cmdline.txt` carries `panic=10 oops=panic`.
- aloop feeds the hardware watchdog (`hardware_watchdog` in `aloop.conf`; the Pi images set it, host rigs do not) once a second, 15 s timeout, and only while its control loop and, once it has started, its audio loop advance within 30 s. A control loop that never starts has 60 s. A clean stop leaves 120 s to start again.
- `image/patch-initramfs-init.sh` patches `/init` in every Pi image: each emergency shell and a failed overlay download reboot after 5 s, and the watchdog covers the initramfs with a 180 s deadline plus 60 s. `debug_init` on the kernel command line keeps the shells. The build stops if `/init` is not the one the patch knows.

**Witness.** Netbooted Pi 4, each failure caused on purpose, no hand on the power. A normal reboot takes 40 s, before and after.

| failure | how | aloop answers again after |
| --- | --- | ---: |
| aloop dead | `kill -9` | 53.7 s |
| aloop hung | `kill -STOP` | 52.8 s |
| kernel hung | panic with `kernel.panic=0` | 53.9 s |
| kernel panic | sysrq c, `panic=10` | 49.0 s |
| overlay missing on the server | file moved away | retries every 38 s, up 23 s after the file was put back |
| package repository missing | wrong `alpine_repo` | retries every 38 s, up 62 s after it was put back |
| init hangs | endless sleep in `/init` | 303 s |

**Not covered.** The stretch from power-on to the kernel belongs to the firmware: a TFTP transfer that stalls there is not watched. The rule that a stuck audio thread alone starves the watchdog is checked by `test/hardware-watchdog` only. The Orange Pi keeps its own watchdog service, which does not watch aloop. SD-card boots, the Pi 3 and the Pi 5 use the same patched `/init` and watchdog driver but were not run.

## ADR-102 — A take keeps the punch held at the stop press (2026-12-22, specs/queue/mc-420.md item 08)

**Context.** The quant list lets a take run on after the stop press, up to the beat value it is nearest to. The engine read the half-speed or double-speed punch when that run ended, so a punch pressed after stop left the loop at half or double speed, and one released after stop was lost.

**Decision.** The punch is latched when stop is pressed (the rising edge of the finish request while a take runs). Pressing or releasing it afterwards changes the live sound and nothing in the take. A take that ends without a stop press keeps the punch at its end. A SHIFT resample still bakes no punch, because it is already in the captured audio. `src/dsp/loop_engine.cpp`, `dsp/loop.dsp` and `tools/loop-quantization-sim` carry the same rule.

**Witness.** `tools/loop-quantization-sim/punch-after-stop.js`: six cases pass, and four of them fail with `--legacy`, the old rule. `tools/loop-engine-parity/run.sh` checks both directions in the engine against `loop.dsp`. On the KO rig, `KO_PUNCH_AROUND_STOP=1` makes the jam press or release a punch about 0.1 s after stop, and `jam-report.py` fails a loop that does not play at the speed held at the stop: over two 10-minute jams (run 51068449771) 79 of 79 takes play at that speed, 0 of 79 before.

## ADR-103 — Sampler states on the arrangement buttons (2026-12-22, specs/mc-420-performance-save.md stage 1)

**Context.** The owner wants to store the whole sampler on an arrangement button and switch between stored ones while playing, in a colour of its own, and wants clear-all to keep samples and drop only the arrangements.

**Decision.** Sustain plus a press stores; a plain press switches, on the press and not on the release, because a performer places the switch in time. A slot may hold a state and a pause arrangement: the press switches the sampler and the release applies the arrangement. A state and a stored drum never share a slot. Gestures and lights are in `docs/CONTROLS.md`.

Pool chunks count their owners. A stored state, a stored drum and the live sampler hold the same chunks, so storing copies no audio, takes nothing from the pool and cannot fail for lack of room. No copy-on-write is needed: only a loaded clip is shared, a recording clears its clip before it writes, and a loaded clip is never written. The block-by-block drum copy is gone with it.

The sampler plays from one of three banks. A switch shares the slot into a silent bank and makes it live at a block boundary; voices of the old bank fade over 10 ms while it stays alive under them, and it is released when the last one ends. A key held on the keys sample starts again in the new sound, unless the new state has a drum on that key. Drums played from the arrangement bank belong to no state and ring on.

**Witness.** `test/sampler-states`: 100 switches between four states each play sample for sample as recorded; the largest step across a switch is 1944 against 2015 allowed by the two sounds and the fade, and 15177 with the fade removed; 13,835 switches in 200,000 random blocks lose no chunk, under the address and undefined-behaviour sanitizers. `test/preset-buttons` covers the gestures and both clearing rules. Telemetry `sampler_states` gives the filled slots, the switches and the longest store or switch. The Pi 4 witness is stage 4 of the spec.

## ADR-104 — REC saves the whole performance from shared snapshots (2026-12-22, specs/mc-420-performance-save.md stage 2)

**Partly replaced by ADR-138:** the files on the drive are format 2. Saving from shared snapshots stands.

**Context.** The clip export recorded each looper's output for one full pass before writing. That took up to a minute, needed as much free pool memory as the loops themselves, saved a paused loop as silence, and knew nothing of the sampler.

**Decision.** `PerformanceStore` (`src/storage/performance_store.*`) replaces it. The control thread hands over the button and tempo state. The audio thread shares the pool chunks of each settled loop and each sampler bank, one per block, and copies no audio. A take is settled when its length and the 243 samples after it are written; from then on the engine does not change it, and erasing or recording again takes new chunks. Each take carries a serial number, so a loop recorded again during those blocks is left out, never mixed. A worker at nice 10 writes the files and gives the chunks back.

The files hold what the looper plays: one cycle with the seam crossfade applied, at full level. Loop volume is in `performance.json`. The old export had the volume, the sidechain and any punch of the moment in the audio. The positions of the loops against each other are saved as well, which stage 3 needs to load them.

A save is written to `.saving-<name>`, every file and folder is synced, and the folder is renamed last. The next save removes what an interrupted one left. A performance takes the free arrangement button with the lowest number for stage 3, or the button of the oldest one shown when all ten are taken; nothing is deleted from the drive.

**Witness.** `test/performance-save` (CI, on tmpfs under the address and undefined-behaviour sanitizers, and on a loop-mounted FAT32 image): 20 loops and 10 sampler states; every loop file equals what the engine plays and every sample file equals the sampler's audio, sample for sample; a save killed halfway leaves the earlier one readable; the pool gets every chunk back; the REC light is logged. The snapshot takes 32 blocks, the longest 3.1 µs on the x86 host. The cost on a Pi is not measured yet (stage 4).

## ADR-105 — Play mode on pad 30, parameters on pad 38 (2026-12-22, specs/mc-420-arp-sequencer.md)

**Partly replaced by ADR-135:** how the double tap on pad 38 is judged.

**Context.** The owner asked for a play-mode button beside the beat-quantise button and a parameters button next to that. All pads that touch pad 6 have a job: 5 is a looper, 7 the gate modifier, 14 an input, and the owner fixed 14 and 22.

**Decision.** The free pads of the same column take them: 30 and 38. Every controller that maps the 5 by 8 grid gets them without a change; nanoPAD2, X-TOUCH MINI and Mackie-style surfaces get them on spare buttons. A controller with no spare button that we know the number of is left alone rather than given a guess, so on those the feature is not reachable. The pattern plays on in red and yellow, because the owner's green is "play a sequence then it repeats" and an arp over a running pattern needs both.

**Witness.** `test/play-grid` presses the real grid's pads, keys and dials and reads its lights; `test/play-mode`; `controller-profile-harness`, 36,464 checks over 73 profiles.

**Revised by ADR-135.** The pad 38 double tap is exactly two taps within 400 ms with no third, committed 400 ms after the second; SHIFT+PLAY brings a cleared pattern back (ADR-134).

## ADR-106 — Notes are scheduled on the audio thread from the loops' own phase (2026-12-22, specs/mc-420-arp-sequencer.md)

**Decision.** `NoteSequencer` runs once per block on the audio thread and gives each note a sample offset. Its beat position is the master phase the loops read, so there is no second clock to drift. Before the first loop it follows the Link beat, and with no Link the groove tempo. A cursor marks how far it has played: a small step back repeats nothing, a small step forward plays what it passed at once, and a jump of a quarter beat or more lets go of what sounds and continues from the new place.

The sampler splits its render at each offset. The synth renders three blocks ahead (ADR-078), so its notes are asked for that much earlier; Surge starts notes only at its 32-sample blocks, so they land up to 16 samples away. Nothing is added to the audio path, and with red and no pattern the sequencer costs one check per block.

**Witness.** `test/note-sequencer`: 30 minutes per rate with tempo changes, every step struck once, within one sample of the loop clock. `test/sequencer-voices`: a drum at each of the 64 offsets of a block, sample for sample; synth notes at most 16 samples off. `surge_lookahead timed` (CI `test-synth-timing`) on the real Surge engine: 15 samples early to 16 late over the 64 offsets.

## ADR-107 — A pattern is a plain value with dial moves as results (2026-12-22, specs/mc-420-arp-sequencer.md)

**Decision.** `NotePattern` (`src/dsp/note_pattern.h`) is about 9 KB with no pointers: 512 notes and 1024 dial points at 960 ticks per beat, and the 16 parameters. Copying it is storing it; `writePattern` and `readPattern` give the versioned bytes for a saved performance. Recorded dials hold the value the dial produced, not the turn, so a replay does not depend on where the knob stands. Notes are kept as played, and quantise, swing and length apply on playback.

Stop all and clear all stop the pattern and keep it, because it belongs to the sampler state and the owner wants clear all to keep samples. Only the double tap on pad 38 empties it. Latch, length and record are settings and are not recorded as moves: a pattern that changes its own length or stops its own recording cannot be followed by a player.

**Witness.** `test/note-sequencer`: 100 passes through tempo changes and 10 ms stalls repeat the same 40 notes and 160 dial points; 300 random sessions leave no note hanging. The beat count restarts with each new first loop, so times kept in beats move with it: before that fix (found by a 30-minute rig jam, run 51076496411) a pattern recorded at beat 100 stayed silent until beat 100 came round again.

## ADR-108 — A double tap on the drum button clears the drums (2026-12-22, specs/mc-420-arp-sequencer.md)

**Partly replaced by ADR-135:** exactly two taps, committed 400 ms after the second. SHIFT+PLAY brings the drums back (ADR-134).

**Decision.** Two presses within 400 ms, the window of the arrangement buttons, clear all 25 slots. A drum recorded between them cancels the double tap, so two quick takes in a row never erase the kit. The clear moves the keys sample to a silent bank as a state switch does (ADR-103): sounding drums fade over 10 ms, held keys play on unchanged, and every drum chunk returns to the pool.

**Witness.** `test/sequencer-voices`: 25 drums cleared, a held key identical sample for sample through the clear, no chunk lost.

**Revised by ADR-135.** Exactly two presses within 400 ms with no third, committed 400 ms after the second; repeated note-ons never count (ADR-112); SHIFT+PLAY brings the drums back (ADR-134).

## ADR-109 — Saved performances load and delete with SHIFT and the arrangement buttons (2026-12-22, specs/mc-420-performance-save.md stage 3)

**Partly replaced by ADR-137 (a load takes a second press) and ADR-138 (the format, and a delete that can be undone).**

**Context.** The owner wants saved performances to light the arrangement buttons while SHIFT is held, a press to load one and a hold to delete it.

**Decision.** A load happens on the release, because a press may still become the 1 s hold that deletes. A worker reads the whole performance into pool chunks while the current one plays on; any missing, damaged or foreign file refuses the load before anything changes. This is the one place that takes pool chunks outside the audio thread. The current loops and voices then fade (at most 20 ms), and in one block the audio thread swaps every loop, sampler bank and stored drum by exchanging chunk maps. That block is also the press of a first loop at the saved tempo, so the master phase starts at zero and Link gets tempo and phase the way it does for a recording (ADR-034). The old chunks are released by the worker, not by the audio thread.

A loaded loop keeps the latency offset it was saved with, folded into its position; the running latency correction leaves it alone until the looper records again. A delete renames the folder to a hidden name first, so an interrupted delete never leaves half a performance on offer.

**Witness.** `test/performance-save`: after a restart, 20 loops including one at double speed play sample for sample as the saved ones over two turns, and so do the live sampler and all ten states; a performance with a cut-off file is refused; no chunk is lost; a delete removes only its folder. It drives the loop engine, the sampler and the store. On the Pi 4, with 20 loops, a pattern and the user's USB drive, saves, loads and a delete gave no xruns, a load shows within 268 ms, and tempo, pattern and Link phase are back (archive#performance-save-pi4-2026-12-22). The play mode is not part of a performance.

**Revised by ADR-137.** A load needs a second press of the same button within 3 s; the hold delete is cancelled by SHIFT release, another press or a lost controller, and SHIFT+PLAY undoes it until the next save (ADR-134, ADR-138).

## ADR-110 — Factory kits lie on the boot medium and load one second after the sound starts (2026-12-22, specs/mc-420-performance-save.md stage 5)

**Context.** Five drum kits (10.3 MB of WAV) must fill one column of the arrangement buttons at every power-on without delaying the first sound.

**Decision.** The kits are plain files beside the overlay on the boot medium, not inside it: Alpine unpacks the overlay into RAM before anything starts, so 10 MB there would delay every boot. A netbooted Pi has no boot medium; there a service ordered after aloop and networking fetches `factory-kits.tar` from the server that gave it its overlay. The performance store's worker (nice 10) looks for the kits once the audio thread has run for one second, then once a second for a minute, and reads them into the sample pool. Each kit is handed to the audio thread as an exchange of chunk maps, in order with the other button events. A button the player has already used keeps what it has, and a performance loaded meanwhile is not filled up with kits. A damaged kit leaves its button dark and a line in the log.

**Headroom.** The sampler's mix is a wide integer sum that nothing clips until the end of the master chain, so each kit needs only its own gain, which kit.json carries and the loader applies once.

**Cost.** 21.6 MB of the sample pool. The Orange Pi's pool grows from 64 to 88 MB so that the loops keep what they had.

**Witness.** `test/performance-save`: all 25 drums and the keys of every kit sound, and every pairing of kick, snare and bass at velocity 127 peaks between -1.7 and -1.0 dBFS. On the Pi 4 the kits do not delay the first sound. A pad struck again plays over its own tail, which this rule does not cover: every kit can then pass full scale, EDM by 5.1 dB (archive#factory-kit-overlap-2026-12-22). Open: the sampler should fade a drum's own earlier voice when it is struck again. At an interface rate other than 48 kHz the loader converts each clip once with a 96-tap filter (replacing the first version, which left the buttons dark): 48 to 44.1 kHz is 84.9 dB accurate up to 18 kHz and folds nothing back above -84 dB. Playing costs the same at any rate. A saved performance still loads only at the rate it was saved at, because its loops carry the grid in samples.

## ADR-111 — An efficiency change must sound right loud, not match the old output (2026-12-22, specs/queue/mc-420.md item 02)

**Context.** Efficiency work was held to the same output to the last bit, which ruled out cheaper maths and rewrites that nobody could hear. The owner: "it a live performance instrument all that matters is that it sounds great when played loud".

**Decision.** A change may alter the sound as long as nothing is audible at loud playback. Its commit states the measured peak and RMS difference in dBFS and the material it was measured on; a change of character, such as a filter's jump, is also listened to through the Scarlett. Any part may be rewritten, including Faust stages by hand-written C++. This replaces the exact-match requirement wherever an earlier decision or a baseline names one.

**What stays exact.** Recorded takes and saved files, sample-format conversions, the loop grid, and the round trip, which must not grow.

## ADR-112 — One input-edge layer per source, and a lost source lets go of everything (2026-12-22, specs/mc-420-better-instrument.md item 1)

**Context.** A controller unplugged or reset mid-press left its keys held: PLAY kept CLEAR_ALL high and wiped every loop on every block, SHIFT stayed on, a held loop pad erased its loop at 1 s, button 66 stayed in drum-record mode. The APC Key 25 also re-sends note-on for a held pad, and only two handlers guarded against it, so a repeat cleared the drums (66), the pattern (38) or restarted a sampler take (65).

**Decision.** Every message passes `InputEdges` (`input_edges.h`) before the grid. Each source (each surface, each tcp/9401 client, the remote queue) has its own held set over 16 channels x 128 notes and a pedal flag. A repeated note-on and a note-off for a note not held are dropped; when two sources hold one note, its press passes on the first and its release on the last; CC64 passes only its down and up edges. When a source that holds anything closes, the grid first abandons its gestures (`ApcGrid::abandonGestures`) so the releases that follow complete none, then the layer sends a note-off for every note the source held and lifts the pedal. The dispatch lives in `grid_dispatch.h` so the tests drive the real path. Raw MIDI is read with kernel timestamps on CLOCK_MONOTONIC_RAW (`rawmidi_stamps.h`), and each message's stamp travels with the looper commands it causes.

**Witness.** `test/input-edges` (test-controller-profile.yml); `test/play-grid` cases routed through the layer; `test/din-virmidi` on the host (repeat and clock byte dropped, half-pedal dropped, stamps 16-24 us after the write).

## ADR-113 — tcp/9401 asks a Wi-Fi client for the remote token (2026-12-22, specs/mc-420-better-platform.md item 5, specs/mc-420-better-instrument.md item 21)

**Amended by ADR-162:** each device makes its own token, none is shipped.

**Context.** tcp/9401 accepted raw MIDI from anyone, and the ticker AP is open, so a phone on the stage Wi-Fi could send CLEAR_ALL or a SHIFT hold that deletes a saved performance.

**Decision.** A connection whose local address is on a wireless interface (`/sys/class/net/<if>/wireless` or `phy80211`) must send the `[remote] token` as its first line; until then nothing it sends is read, and a wrong token, a line over 256 bytes or an empty configured token closes it. Loopback and wired links (eth0, the USB gadget) pass as before, and a token line sent over them is skipped. The comparison takes constant time. Network tools send `PI_TOKEN` as their first line when it is set. Binding to lo and eth0 only was not chosen: the host reaches the Pi over the ticker AP, and the witnesses need to inject there.

**Witness.** `test/inject-gate` (device-agnostic.yml). On the Pi: `nc` over Wi-Fi without the token leaves telemetry `midi.events` unchanged (pending, docs/PENDING_VALIDATION.md).

## ADR-114 — Looper commands are queued, applied once per block in order, and every wipe keeps one undo step (2026-12-22, specs/mc-420-better-instrument.md items 5 and 8)

**Context.** ARM, FINISH and ERASE were float levels in ParamStore, with FINISH and ERASE as 50 ms pulses released on a wall-clock timer. An audio stall of 50 ms or more (the KO rig injects 70 ms) swallowed a pulse: a lost FINISH left the pad a no-op until CLEAR_ALL, a lost ERASE left audio the grid showed as gone. A wipe needed its level held until the 5 ms fade ended, and a single press destroyed a loop for good.

**Decision.** The grid pushes typed commands (`looper_commands.h`: Arm, Finish with its target, Erase, ClearAll, Restore, Forget) onto one single-producer queue, each with the kernel stamp of the press. The audio thread's `LooperDesk` (`looper_desk.h`) drains it at the top of each block and applies at most one command per looper per block, deferring the rest in order, so a stall neither loses nor merges commands. Arm holds rec until Finish; Finish raises finishreq for one block (the engine latches it); Erase and ClearAll hold the wipe until the tracks are empty. Before a wipe each settled take is shared into an undo slot through the pool's owner counts, so nothing is copied; Restore adopts the takes back, in phase with the master, also over a take still fading. A slot is dropped by the next ARM of that looper, the next action of the same kind, Forget, or the pool falling below an eighth free. The engine still sees edges, so `dsp/loop.dsp` parity holds. Backdating the take to the press sample needs a pre-roll in the loop engine and is left to the audio side; the stamp is kept for it.

**Witness.** `test/loop-undo` under ASan, UBSan and TSan (device-agnostic.yml).

## ADR-115 — The control loop wakes on events while patterns replay and lights blink (2026-12-22, specs/mc-420-better-instrument.md items 13 and 14)

**Context.** While a recorded sound dial replayed, the control loop woke every 5 ms (every 2 ms during a pattern store or load), and each wake ran full housekeeping; a surface that blinks its lights in software held the loop at 33 ms wakes whenever Link ran.

**Decision.** The sequencer writes an eventfd when it pushes sound points, finishes a copy or takes a load, and the reader polls it instead of a timer, so replayed moves land within a wake of their block and the loop sleeps otherwise. A software-blink surface wakes at its 250 ms blink edges only while some light blinks. The pattern is re-sorted only when sequence length, grid, quantise or swing change or a pattern loads (item 27).

**Witness.** `test/note-sequencer` (0 re-sorts over 100 replayed passes, 1 after a swing change). On the Pi: `tools/ko-sync/threads.py` wakes a second with a recorded sound lane, and power-sampler context switches (pending).

## ADR-116 — A dead or hung aloop is started again within a second and keeps its samples (2026-12-22, specs/mc-420-better-platform.md items 1 and 3)

**Context.** ADR-101 brought a dead aloop back by resetting the whole board: 53 s of silence for a `kill -9`. The service file said `respawn_delay=2 respawn_max=0`, but those are supervise-daemon settings and the service ran under start-stop-daemon, which never restarts anything. The sample pool lived in the process, so any restart lost every loop.

**Decision.** Four tiers, each the shortest silence for what it can see:

| what stops | who sees it | after | what happens |
| --- | --- | ---: | --- |
| one stream stalls | the audio thread's stall watcher | 250 ms | the same devices are reopened in process (audio thread, b5e8c969) |
| the audio loop stops | the watchdog feeder thread in aloop | 2 s | aloop ends itself with SIGKILL; supervise-daemon starts it again at once |
| aloop dies | supervise-daemon | at once | started again; 5 starts in 60 s and it gives up, so the hardware watchdog resets the board |
| the process is stopped (SIGSTOP, a debugger) | the service health check every 3 s | 3 s | its state is T: killed and started again, about 5 s in all, inside the 15 s watchdog |
| status.json stops changing (a control deadlock) | the same check | 10 s | killed and started again |
| the kernel or everything | the hardware watchdog | 15 s | board reset (ADR-101) |

- `tools/netboot/etc/init.d/aloop` is the one service file for SD images, netboot roots and `refresh-apkovl.sh`: `supervisor=supervise-daemon`, `retry="SIGTERM/2/SIGKILL/2"`, `healthcheck_delay=10`, `healthcheck_timer=3`. `respawn_delay=` is set empty: Alpine's `/etc/rc.conf` gives every supervised service `respawn_delay=2`, which added 2 s of silence to every crash (test/service-respawn measured 2030 ms), and supervise-daemon refuses `--respawn-delay 0`, so the empty value passes no flag and its own default of 0 applies. `healthcheck()` kills a stopped or silent aloop itself and reports success, so supervise-daemon sees an ordinary crash and respawns at once: reporting failure makes it walk its whole stop schedule even for a dead child, which cost 4.5 s on the Pi 4. The next aloop takes over the armed watchdog and the loop pool, as after any crash.
- The service sets `ALOOP_SHARED_POOL=/dev/shm/aloop-pool`. The pool and a two-slot journal live in that tmpfs file, locked by one owner, and a respawned aloop adopts every chunk the journal names (`src/dsp/sample_pool.*`, `test/pool-restart`). `rc-service aloop stop` and `restart` delete the file, so a deliberate restart starts clean, as the lab's scenarios need; only a crash keeps state.
- autoap and the new net-idle watcher run under supervise-daemon too.
- The RT arena stays private: it holds Surge objects whose vtables and heap pointers belong to the dead process.

**Replaced.** The spec asked for a supervise-daemon health check every second for the 2 s tier. supervise-daemon runs each check through a full `openrc-run`, a shell and several processes, once a second for the life of the set. The feeder thread already wakes to compare the audio loop counter, so the 2 s kill there costs nothing and reacts within 2.5 s. The service check stays, every 3 s, for what the thread cannot see: the whole process stopped. It reads the child's state from `/proc` (supervise-daemon records `child_pid`), because a status file that is 10 s old would be found after the 15 s watchdog had already reset the board.

**Witness.** `test/hardware-watchdog` (device-agnostic.yml): a stalled audio loop is ended between 1.5 and 2.5 s, before the board reset, a running or not yet started one never. `test/service-respawn` (test-image-services.yml): the real service file under OpenRC in Alpine 3.20, `kill -9` replaced within 1 s, `kill -STOP` replaced within 10 s by the health check, the child's environment carries the pool path, a stop deletes the pool. `test/pool-restart` (test-pool-restart.yml): 100 checks under ASan and UBSan, SIGKILL mid-publish and at random, every recovery the last whole publish.

**On the Pi 4 (2026-12-23, by /proc/uptime).** Sound back after `kill -9`: 0.29 and 0.34 s. After `kill -STOP`: 6.67 to 7.27 s with the failing health check, 2.11 to 3.19 s (four runs) with the killing one. `rc-service aloop stop`: no reset in 18 s, `/dev/shm/aloop-pool` gone.

**Not measured on hardware.** Loops surviving a crash.

## ADR-117 — Wi-Fi does not reach SSH or the UDP control port; the lab uses the wire (2026-12-22, specs/mc-420-better-platform.md item 5)

**Amended by ADR-162:** the token is each device's own, not shared by every unit.

**Context.** The ticker AP is open. Anyone in the audience who joins it could log in as root by password, or send `REBOOT`, `LOGTAIL` and `MIDI` verbs to `udp/4446` with the token every unit shares. `tcp/9401` already asks a Wi-Fi client for the token (ADR-113).

**Decision.**

- `image/config/stage-firewall.nft`, loaded by the `stage-firewall` service after aloop and before autoap, networking and sshd, drops `tcp/22` and `udp/4446` arriving on `wlan0`. Link (`udp/20808` and its unicast ports), DHCP, DNS, the read-only status on `udp/4445` and the token-gated `tcp/9401` stay open, so the host can still watch and inject over ticker. The table needs only nf_tables, no connection tracking.
- sshd also refuses every user arriving on the AP address (`Match LocalAddress 192.168.4.0/24`, `DenyUsers *`), in case the table is not loaded.
- eth0 and lo are untouched: root password SSH and `udp/4446` work over the netboot wire as before.
- `wifi_control_ports = open` under `[wifi]` in `aloop.conf` leaves `udp/4446` open over ticker; `tcp/22` stays dropped (ADR-177).
- `nft` and `amixer` come from Alpine's aarch64 `nftables` and `alsa-utils` packages at build time (`image/fetch-alpine-tools.sh`), copied into the overlay with every library they need, because a diskless Pi has no package source at boot.

**Replaced, and since then replaced again by ADR-162: each device now makes its own token.** The spec offered a per-image reboot token. The token stays static: with `udp/4446` closed on Wi-Fi it can only be used from the wire, where root SSH already reaches everything, and a per-unit token would break `image/aloop-reboot.js` and the lab scripts without protecting anything more.

**Witness.** `test/stage-firewall` (test-image-services.yml): two network namespaces, the real ruleset, a "phone" on wlan0 and a "lab" on eth0. Over Wi-Fi `tcp/22` is dropped and `udp/4446` gets no answer; over the wire both answer; `udp/4445`, `udp/20808` and `tcp/9401` answer over Wi-Fi; a connection the Pi opens over Wi-Fi gets its answer. The stage-tools job runs the vendored `nft` and `amixer` on a bare arm64 Alpine. validate-image.sh checks the table, the sshd block and both tools' libraries.

**Not measured on hardware.** A phone on ticker against a Pi: SSH and `aloop-reboot.js` refused, a Link peer still counted in `peers`.

## ADR-118 — Wi-Fi switches off when nothing uses it, a gesture brings it back; Ethernet powers down without a cable (2026-12-22, specs/mc-420-better-platform.md item 8)

**Partly replaced by ADR-151:** Wi-Fi goes off after 300 s without use, not 120 s.

**Context.** The radio beaconed and scanned for the whole set, even with no Link peer and nobody joined. A Pi 4 or Pi 5 also kept its gigabit PHY powered with no cable plugged in.

**Decision.**

- The `net-idle` service watches every 5 s. With no Link peer in `status.json` and no station on the AP for `radio_idle_seconds` (120 by default; 0 keeps the radio on), it stops autoap, hostapd, dnsmasq and wpa_supplicant, takes `wlan0` down, blocks it with rfkill, unloads its driver, and sets `wifi_role` to `off`. Being joined to another AP does not count as use: only peers and stations do.
- The radio comes back when `/run/aloop/radio-wake` appears: the controller gesture writes it (instrument implementer's handoff), and `rc-service net-idle wake` or `/opt/aloop/net-idle.sh wake` over SSH does the same. Then the driver loads, rfkill is cleared and autoap starts.
- A watcher that is started again while the radio is off waits for the wake, rather than counting a missing `wlan0` as no Wi-Fi.
- Ethernet: on an SD boot, `eth0` without a cable for `wired_carrier_seconds` (30) goes down, which powers off its PHY. A netbooted board, recognised by `ip=` on the kernel command line, never touches its boot link. The wake brings `eth0` up again. SD images link at 100 Mb/s (`dtparam=eth_max_speed=100`) and turn the Ethernet LEDs off; netboot roots keep gigabit, because the whole system comes over that link.

**Witness.** `test/net-idle` (test-image-services.yml): with stand-in tools and sysfs, a station or Link peers keep the radio on, nothing for the idle time unloads the driver, stops autoap, sets rfkill and `wifi_role`, the wake reverses each step, and a cable-less Ethernet goes down except on a netbooted board.

- Bluetooth is left alone: only rfkill entries of type `wlan` are blocked and only the Wi-Fi interface's own driver (`brcmfmac`) is unloaded. The Pi's Bluetooth sits on the same chip but has its own power line and UART, so Bluetooth MIDI keeps playing with Wi-Fi off.

**Not measured on hardware.** There is no inline power meter, so efficiency is judged by battery runtime from a full charge and by SoC temperature and clock (`vcgencmd measure_temp`, `measure_clock arm`) with the radio on and off, Ethernet at 100 Mb/s against gigabit and with the PHY down. Measured on the Pi 4 (archive#pi4-session-wifi-portal-2026-12-23): about 2.9 C cooler with the radio off at the same clock, and the access point is back 8.2 s after the wake.

## ADR-119 — The initramfs watchdog resets a boot step that stops making progress (2026-12-22, specs/mc-420-better-platform.md item 6)

**Context.** ADR-101's initramfs armed the watchdog with a single 180 s deadline plus 60 s, which is why an init that hangs took 303 s to come back. The Orange Pi fed its watchdog from a busybox service that kept feeding while aloop was hung.

**Decision.**

- `image/patch-initramfs-init.sh` puts a progress mark before each of Alpine's four slow steps (loading boot drivers, mounting the boot medium, loading the overlay, installing packages). Each mark gives the step 60 s, the package install 120 s so a slow SD card cannot loop reboots; a step that takes longer stops the feeder and the 15 s watchdog resets the board. The patch refuses an `/init` where it does not find all four steps. A boot counter on the FAT partition, which the spec offered as the backoff, was not used: it would write the card on every boot from an initramfs that mounts it read-only.
- At `switch_root` the feeder keeps running for 45 s, so the watchdog stays fed until aloop opens it.
- The Orange Pi's initramfs gets the same patch, its busybox `aloop-wdt` service is gone, and aloop feeds its watchdog with the same health rule as on the Pi.

**Witness.** test-image-services.yml patches Alpine 3.20's real `initramfs-rpi`: four progress marks (one at 120 s), two hand-overs, the 15 s feeder, and `sh -n` passes on the result. validate-image.sh checks that `initramfs-opi` is patched and that no `aloop-wdt` service is left.

**Not measured on hardware.** The time back from an endless sleep in `/init` (expected about 115 s against 303 s: 60 s to the deadline, 15 s of watchdog, then a normal 40 s boot), and the Pi 4/5 EEPROM `BOOT_WATCHDOG_TIMEOUT` for the stretch before the kernel.

## ADR-120 — USB host interrupts run on the control core above every other interrupt; network and storage move to core 0 (2026-12-22, specs/mc-420-better-platform.md item 13)

**Context.** `kernel/rt-tune.sh` put every network, storage and USB interrupt on the control core at the default threaded-IRQ priority of 50. A Wi-Fi burst or an SD write then competed with the USB audio and MIDI interrupts on one core, at one priority.

**Decision.** On boards with four cores the Wi-Fi, Ethernet and SD/MMC interrupts go to core 0, which runs no aloop thread. The USB host controller interrupts (dwc2, xhci, ehci, ohci, musb) stay on the control core, and their interrupt threads run at SCHED_FIFO 90: under the audio thread (95), over MIDI (40, 41) and every other interrupt thread (50). Two- and three-core boards keep every interrupt on the control core, as before. The rule in ADR-062 still holds: no FIFO thread on the control cores outranks the USB interrupt threads.

**Witness.** test-image-services.yml parses `rt-tune.sh` under busybox ash; the steering and priority are read on the board.

**On the Pi 4 (2026-12-23).** Until then no image had `chrt`, `rt-tune.sh` hid the error, and the USB and Bluetooth UART threads stayed at 50. With `chrt` in the image both read 90, and a missing one is logged as a warning. The Pi 4's xHCI interrupt refuses an affinity and stays on core 0 with the network and storage interrupts; its thread may run on cores 0 and 2 (archive#pi4-usb-irq-and-leds-2026-12-23).

**Not measured on hardware.** The Pi 5's RP1 interrupts (MSI, which may refuse affinity), and xruns under Wi-Fi load before and after.

## ADR-121 — Every image boots a pinned PREEMPT_RT kernel from a permanent release (2026-12-22, specs/mc-420-better-build.md item 5; specs/mc-420-better-platform.md items 6 and 9)

**Context.** The Pi kernel was built from whatever rpi-6.12.y held that day and handed over as a 3-day workflow artifact. When the artifact had expired, `build-image.yml`, `lib-boot-tree.sh` and `serve-netboot-win.js` each fell back to Alpine's stock kernel without failing, so an image could ship without PREEMPT_RT and nobody would know. The Pi kernel had no lockup detectors, and the Pi 5 ran the bcm2711 kernel.

**Decision.**

- `kernel/rpi.commit` pins raspberrypi/linux (73f9ff1d, 6.12.123); `kernel/opi.pin` pins the Orange Pi kernel tarball and the Armbian base image by sha256. The Armbian image is mirrored to a release here, because armbian/community prunes old builds.
- `build-rt-kernel.yml` and `build-rt-kernel-opi.yml` publish each boot set once as the release `rt-boot-pi-<commit12>-<inputs8>` / `rt-boot-opi-<version>-<inputs8>`, with a sha256. `<inputs8>` hashes the fragments, scripts, patches and the boards, overlay and kconfig columns of `config/audio-setups.conf`, so any change to what the kernel must contain names a new release. A tag already published is not built again.
- `image/fetch-rt-boot.sh pi|opi <dir>` downloads the tag the checkout names, checks the sha256 and runs `image/check-rt-kernel.sh`, which refuses a kernel without `CONFIG_PREEMPT_RT=y`, the lockup panics, nf_tables, or the `-aloop-rt` release. `build-image.yml` waits for a kernel build of the same commit, then fetches; `lib-boot-tree.sh` stops without `RT_BOOT_DIR` (`STOCK_KERNEL=layout-only` for a tree that is never played); `serve-netboot-win.js` keeps the root it serves rather than build one on a stock kernel; `validate-image.sh` runs the check on the image's own boot files.
- The Pi boot set holds two kernels: bcm2711 (`boot/vmlinuz-rpi`, 4K pages, every Pi) and bcm2712 (`kernel_2712.img`, 16K pages), each with its own initramfs and modloop; `usercfg.txt`'s `[pi5]` block picks the second. The Pi 5's RP1 interrupt-affinity fix (raspberrypi/linux PR 7302) is carried as two patches on 6.12.
- Lockups: soft-lockup and hung-task detectors with panic, the buddy hard-lockup detector (no Pi has GICv3 pseudo-NMI), `panic=10`.
- `kernel-upstream-report.yml` reports every Monday how far the pins are behind upstream; moving a pin stays a reviewed commit.

**Witness.** `check-rt-kernel.sh` against fake boot sets (a stock config, a stock image, a swapped image, no release, no nf_tables: all refused), `fetch-rt-boot.sh` with a tampered asset (refused), `git apply --check` of the Pi patches at the pinned commit. The first kernel runs and `build-image.yml` are the CI witnesses.

**Not measured on hardware.** `uname -v` naming the tag on a Pi 4, a soft lockup on a housekeeping core rebooting the board, and on a Pi 5 `uname -r` ending in `-aloop-rt-2712`, `effective_affinity` of the RP1 interrupts, and a 20-minute pi-jam with 0 xruns.

## ADR-122 — One table of audio setups drives the image, the kernel and aloop; the Zero 2 W is a Codec Zero board (2026-12-22, specs/mc-420-better-platform.md items 10 and 12)

**Context.** Sound cards were USB only, chosen by aloop at run time. The Zero 2 W image was a Pi 4 image, although the Zero's sound is the Codec Zero HAT on I2S and its one USB port is the UAC2 gadget. I2S DACs, codecs, microphones, S/PDIF, HDMI and the onboard jack had no way in, and adding one meant code in the image, the kernel config and aloop.

**Decision.**

- `config/audio-setups.conf` has one row per setup: `name|boards|overlay|dtparams|card|hat|capture|playback|formats|rates|mixer|kconfig`. 22 rows: `usb`; output only `pcm5102` (also the pHAT DAC), `hifiberry-dacplus`, `hifiberry-dacpro`, `hifiberry-amp` (Amp2/Amp4), `rpi-dacplus`, `rpi-dacpro`, `rpi-digiampplus`, `max98357a`, `hifiberry-digi`, `hdmi`, `onboard-jack` (Pi 3/4); codecs `codec-zero`, `hifiberry-dacplusadc`, `hifiberry-dacplusadcpro`, `wm8960`, `fe-pi`, `audioinjector-stereo`, `audioinjector-octo`, `pisound`, `opi-codec`; input only `i2s-mic` (INMP441/SPH0645). Rates start at 48000.
- The image reads it at build time (`audio.txt` with the row's overlays, included by `usercfg.txt`; `audio-setup.txt` naming the row) and at boot (`image/audio-setup.sh`: the row named on the boot partition, else the image's own, else `usb`; a changed overlay rewrites `audio.txt` and reboots once; the card goes to `instrument_device_match`; the mixer is set once the card appears). The kernel build fails unless every row's kconfig symbols and overlays are in the boot set, and the release tag hashes those columns (ADR-121). `src/dsp/audio_setups.h` parses the same table for aloop.
- pi-zero2 is its own board and image: Zero 2 W firmware and `bcm2710-rpi-zero-2-w.dtb`, setup `codec-zero` (`dtoverlay=rpi-codeczero`, the DA7213 routed AUX in to ADC and DAC to headphone at 48 kHz), USB a peripheral. The `usb` row does not list it.
- Choices made against the request: `hifiberry-dacplus` uses `hifiberry-dacplus-std` (the Pi drives the clock, works on the Pi 5, where the auto overlay needs `,slave`); `hifiberry-amp` is the current Amp2/Amp4 on that overlay, not the old TAS5713 one; `hifiberry-dacpro` was added. No Orange Pi I2S row: no H5 overlay exists and I2S0's data-in pin is the Prime's USB-ID pin. No ReSpeaker row: its overlay is not in the Raspberry Pi tree. The Orange Pi kernel gains `CONFIG_SND_SUN4I_CODEC` for its analog codec.

**Witness.** `test/audio-setups` (test-audio-setups.yml): the table's shape, card lines from real `/proc/asound/cards` output, HAT names, 16 broken tables refused, under ASan and UBSan, and `check-kernel.sh` for every Pi board against the pinned bcm2711 and bcm2712 configs. `test/audio-setup-script` (test-image-services.yml): every row gives clean `config.txt` lines and suits its boards, a setup named on the boot medium rewrites `audio.txt` and reboots once, a HAT EEPROM picks its row, the 27 Codec Zero controls reach `amixer`, an unsuited name falls back to the image's own row. validate-image.sh checks `audio.txt`, `audio-setup.txt` and each overlay's `.dtbo`.

**Not measured on hardware.** Every row needs a bench check; the list is in the 2026-12-22 handover. The HAT product strings of the Raspberry Pi boards, the Codec Zero and pisound are unverified, so `auto` does not detect them yet.

## ADR-123 — The instrument shape comes from the cards (2026-12-22, owner request (PCM5102 and other popular devices); specs/mc-420-better-platform.md items 10 and 12)

**Context.** A PCM5102 I2S DAC has no capture device; I2S mics have no playback; boards pair a DAC with a mic on two cards; USB users name two interfaces. aloop opened capture and playback of one card or waited forever.

**Decision.** The shape is read from `/proc/asound` (`pcm*c`, `pcm*p`), never from a flag: duplex (one card, one clock), split (two cards, the duplex servo across them), playback-only (the playback clock paces the loop with `snd_pcm_wait` before processing, so the latency stays two periods; inputs read silence and the loops and sampler record what is played) and capture-only (paced on `readi`, nothing written). `src/dsp/audio_setup.h` names the setup as a `capture|playback` route key; `instrument_device = <capture>|<playback>` pairs two cards; a single-direction card auto-pairs only with the sole onboard card of the other direction (a USB capture-only card is often a webcam); HDMI and the Pi headphone jack are used only when named. A direction whose PCM is absent (ENOENT, ENODEV, ENXIO) stays closed. Duplex and KO2 choices are unchanged. Witness: `device-shapes.yml`, `test/alsa-device-select`, `test/route-follow`; KO rig with `KO_SHAPE=playback`.

## ADR-124 — One output time per block for Link (2026-12-22, specs/mc-420-better-audio.md item 4)

**Context.** The Link target, the published loop phase and the sequencer's Link beat each read the clock when their line ran, so wake jitter and the earlier stages' run time became phase error, which the servo turned into varispeed (5e-5 per sample of error), and nothing added the output delay, so aloop played late against every peer by its whole output delay.

**Decision.** Once per block the playback status read before the write gives the time the next written frame is heard (status timestamp, CLOCK_MONOTONIC via `tstamp_type`, plus `delay`); a 1 Hz delay-locked loop (`BlockClock`, after Adriaensen 2005) filters it, and half the latency trim is added as the DAC's share. That one value, `blockOutputMicros`, is the Link target time, the time of the published loop phase, the sequencer's Link beat and the first loop's phase impose (the time its phase 0 is heard). Link times in aloop are CLOCK_MONOTONIC; `link_bridge` converts an impose to Link's own clock with a paired read. A loop phase stamped up to 100 ms ahead counts as fresh. Capture-only and a restarted clock fall back to the time the block started. Witness: `audio-timebase.yml` (block time spread 147 us raw, 13 us filtered; trim wobble 0.61 against 0.055 cents).

## ADR-125 — A soft knee at -3 dBFS on what is played and recorded (2026-12-22, specs/mc-420-better-audio.md item 10; specs/mc-420-better-instrument.md item 6)

**Context.** Overs were clamped in the format conversion, folding every sample above full scale back as odd harmonics, loudest exactly when played loud.

**Decision.** Master and cue pass `softKneeBlock` after the mix and before interleave and the OTG mirror; the sampler record path passes `softKneeOf` before int16. Below -3 dBFS the signal is untouched bit for bit; above, knee + (1 - knee) * tanhRational((|x| - knee) / (1 - knee)), slope 1 at the knee and never above full scale (0 dBFS in leaves at -0.63 dBFS, +3.5 dBFS at -0.022 dBFS). Samples in the knee and at full scale are counted (`knee` telemetry). Recorded takes keep their level up to the knee. Witness: `test/output-mix`.

## ADR-126 — The audio thread heals a stalled device itself, and re-primes a quiet boot (2026-12-22, specs/mc-420-better-platform.md items 3 and 4; specs/mc-420-better-audio.md items 11 and 13)

**Context.** A wedged USB interface left the audio thread blocked in ALSA until the 2 s process restart (ADR-116) or the 15 s board reset; boots landed on round trips from 147 to 191 frames depending on how the streams started.

**Decision.** A watcher thread sees the audio loop stuck for 250 ms, drops the streams it is blocked on (every blocking ALSA call sits inside `g_inAlsaWait`), and the audio thread reopens the same devices in process with the same shape and restarts them; a failed reopen marks the route failed for the standby path. Streams start linked (`snd_pcm_link` before the first primed write, unlink after), so capture and playback start on one trigger; recovery stays per stream. Once `/run/aloop/boot-done` exists and nothing plays, records or sounds for 0.5 s below -90 dBFS, the streams are re-primed once, and again only after an xrun while idle. Witness: build; Pi: replug under load, 15 boots.
- **A card that comes back is looked for at once** (2026-12-23). With the card pulled the control loop looks every 200 ms instead of every 2 s, and the ten seconds that a refused stand-in has to wait no longer hold up another card (`StandbyRetry`): on the Pi the sound had come back 13 s after a pull of 3 s, 10 s of them that wait. While the card is gone the audio thread sleeps a block between looks; it had spun at 180,000 failed reads a second, each counted as an xrun. `KO_CARD_PULL=1` with `KO_REPORT=card-pull-report.py` pulls the card of the simulated Pi.

## ADR-127 — The pre stage and the dub post stage are block C++ (2026-12-22, specs/mc-420-better-audio.md items 1, 2, 5, 6 and 12)

**Context.** The Faust stages ran every voice, tracker and effect every sample whether or not anything was engaged, and the dub gate stepped once a block (images around 1000 +- 750 Hz).

**Decision.** `aloop::PreStage` (`pre_stage.h`) replaces `AloopPreDsp` and the audio thread's lead tracker; `aloop::PostStage` (`post_stage.h`) replaces `AloopPostDsp`. Same inputs, outputs and zone labels. Trackers analyse only while a key, a voice or the guard's warm-up needs them; the poly voices share one input ring; every effect whose smoothed amount is 0 is skipped with its oscillators advanced in closed form; gates are evaluated exactly at every sample from the block's phase span; the square dub LFO is slewed over 1 ms. Pitch stage latency 80 to 64 samples. aloop includes no Faust-generated stage; the `.dsp` files stay as parity references (`test/pre-stage-parity`, `test/post-parity`). User effects stay LV2. Differences are judged by ADR-111: idle bit-identical, filters within -49 dBFS peak and -90 dBFS RMS, effects engaged within -80 dBFS RMS; the shifter's splices land elsewhere because the engine is primed from the tracker's history.

## ADR-128 — The synth renders inline when measured headroom allows (2026-12-22, specs/mc-420-better-audio.md item 3; amends ADR-078)

**Context.** ADR-078 put the synth on a worker at depth 3 to keep the audio thread's worst block short, at 4 ms of key-to-sound.

**Decision.** The synth starts on its worker at depth 3. A start-up probe (an 8-note chord, 200 blocks, on a second engine pinned to the worker core, timed in thread CPU time) plus the graph's rolling p99.9 (`noteGraphWork`, fed every block by the audio thread) decides once per process: if together they fit under half a period, the synth renders inline on the audio thread from the next quiet moment. Keyboard notes get 4.0 ms faster; sequenced notes keep their depth-3 lead. Any inline block whose time plus the graph p99.9 goes over half a period sends it back to depth 3 for the rest of the process, with a faded 2-block gap and no silent block. Telemetry `synth.inline`, `probe_p999_us`, `graph_p999_us`, `inline_fallbacks`.

## ADR-129 — The sequencer follows solo Link and skips a stall (2026-12-22, specs/mc-420-better-instrument.md item 7; amends ADR-106)

**Decision.** Before the first loop the sequencer follows the Link timeline whenever Link has a valid phase, with or without peers ("no Link" means a build without Link or with Link disabled). A timeline error under one block is pulled in at 1 % a block; from one block up to a quarter beat the sequencer skips: notes more than one block late are dropped, as the loops skip lost time (ADR-094), and a key never sounds twice on one sample. The arp index counts grid steps since the chord began and Random hashes the grid step, so a stall never changes the order. The Link beat is read at the block's output time (ADR-124). Telemetry `play.skips`, `play.stacked`.

## ADR-130 — The master phase is double, and loops copy whole samples (2026-12-22, specs/mc-420-better-audio.md items 7 and 8; specs/mc-420-better-instrument.md items 11 and 29)

**Decision.** The master phase is double from the audio thread through `LoopEngine::Inputs` and `fillGrooveBlock` (float steps reach 1/8 sample above 2^20 samples, about 22 s, which under Link slope puts 10 kHz content at -26.5 dB). LoopEngine copies `t[lead+i+1]*gain` when every read position of a run is a whole sample (bit-exact against Catmull-Rom at fraction 0; `pool.whole_sample_renders`). The groove gate's release is a recurrence (one exp per block) within one float step. Parity: the C++ engine stays within -60 dB of the float `dsp/loop.dsp`, read head within 0.5 samples and exact meters, fed either phase; the double phase is judged against long double in `phase-precision.cpp` (below -90 dB of the signal, never worse than float).

## ADR-131 — Knobs pick up where their value stands (2026-12-22, specs/mc-420-better-instrument.md item 15)

**Decision.** Every bank and SHIFT layer uses the synth's scaled takeover: a turn moves the value toward the end the knob turns to, in proportion to the knob's remaining travel, starting from the target's current value (param store, LV2 or chain control cell, stored dial). A bank switch, a SHIFT layer or CLEAR_ALL's store reset never jumps. The LP slope is not decoded as relative again: profiles decode relative encoders (`Xform::Relative2s`). At an end stop the knob cannot push further. Open: the parameters page still sets the sequencer lane absolutely.

## ADR-132 — One voice per drum key, a hat choke, takes that never erase, one-shots at full gain (2026-12-22, specs/mc-420-better-audio.md item 9; specs/mc-420-better-instrument.md items 2, 4, 10 and 24)

**Decision.** The sampler renders in float at full scale straight into the audio thread's mix; voices at rate 1 play stored samples unchanged and transposed voices read Catmull-Rom (at -5 semitones 10 kHz droops 0.8 dB instead of 2.3 dB; in-band images 14 dB lower; near the transposed Nyquist images stay where they were). The event ring is the SpscRing (one producer, the control thread; one consumer, the audio thread; 256 deep, drained at most 256 a block, overflow counted). A retrigger of the same drum key fades the earlier hit over 48 samples, keys 6, 8, 10 and 17 choke one another, and a kit can list "ringing" keys that layer as before or replace the "choke" group (a musical change, so a kit option). Steals take released or fading voices first, then the oldest one-shot, never a held key (the note is refused and counted); a victim fades in one of 16 tail slots. A take records into a scratch clip: a silent take never replaces the loaded drum or keys sample; a take with sound fades the old voices and swaps in. One-shots start at their target gain (the old 1 ms fade-in blunted the first millisecond by 0.3 to 4.4 dB on the factory kits).

## ADR-133 — Grid gestures act on the press; a hold acts only after a press that did nothing else (2026-12-22, specs/mc-420-better-instrument.md items 3, 4, 8 and 16)

**Context.** Stage safety: nothing a performer does by accident may lose work. A loop pad muted on the release, so its 1 s hold timer started on a press that might also be an ARM or FINISH: holding FINISH a moment too long erased the take just finished. PLAY cleared on the release. An arrangement applied on the release, so a hold could not tell a deliberate clear from a slow tap. A preset hold-clear switched to the button's state first and then cleared it. A recording pad held 1 s killed the take as a self-heal for a FINISH lost in an audio stall.

**Decision.**

- The decisions already made stand: a 1 s hold clears an arrangement slot or erases a loop, SHIFT plus a 1 s hold deletes a saved performance, PLAY clears all. Each now acts on the press edge, and each hold fires only when its press did nothing else.
- A loop pad with content mutes or unmutes on the press. Its 1 s hold erases only after such a plain press, never after ARM or FINISH. Any other control press (grid pads, arrangement buttons, SHIFT, 65, 66, the FX banks, REC, shuffle, gate mod, microrepeat, the live toggle, stop-all, PLAY), the pad's release, or its source closing (ADR-112) cancels it. Keybed keys do not, so a loop can be erased while playing.
- PLAY pushes CLEAR_ALL on the press; its release does nothing. SHIFT+PLAY is undo (ADR-134).
- An arrangement applies on the press. A preset hold clears only when the press neither switched to another sampler state nor changed which loops play; any other press cancels it. To clear a button whose contents are not what plays, tap it once and then hold it. A drum button plays on the press and its hold still clears, otherwise a drum slot could never be cleared.
- Every take action is a looper command (ADR-114): ARM pushes Arm; every finish (first loop, later takes, stop-all, a load over a recording) pushes Finish with its target; a hold erase and an abandoned take push Erase; PLAY pushes ClearAll. The grid writes no `rec`, `finishreq`, `finishtarget`, `erase` or `cmd/clearall` zone and keeps no release deadlines.
- A finish whose take never reaches its target is given up 5 s after it is due, so no path leaves a pad waiting. This replaces the hold-to-kill self-heal, which was an erase after ARM.
- Each keybed note-off goes where its note-on went (pattern, synth, sampler, drum record or transpose, `m_keyRoute[128]`), so key down, 66 down, key up still ends the note and closes the transpose gate.
- An abandoned source drops every held pad, preset hold, performance hold and arm, and every pending double tap (`ApcGrid::abandonGestures`) before its synthetic releases arrive.

**Why not a confirmation step for every hold.** A press that changes nothing and is then held is already deliberate; a second confirmation would slow the one gesture players use mid-song. Two presses are used only where the action is large and rare (ADR-137).

**Witness.** `test/play-grid` (test-play-sequencer.yml, run 51110504512 green): repeated note-ons at +150 ms on 66, 38 and 65 change nothing; a source closed while a loop pad, SHIFT or PLAY is held pushes no Erase and no further ClearAll, and the next loop stands at 1.2 s; FINISH held 1.2 s pushes no Erase; mute lands on the press; the keybed routing case. `test/preset-buttons` (run 51105372392 green): a hold after a switch clears nothing, a hold is cancelled by another press.

**Not measured on hardware.** USB unplug of a real APC while a loop pad, PLAY or SHIFT is held.

## ADR-134 — SHIFT+PLAY undoes the newest destructive action, sharing the audio it kept (2026-12-22, specs/mc-420-better-instrument.md item 5)

**Context.** CLEAR_ALL, a loop erase, a pattern clear, a drum clear, an arrangement overwrite or hold-clear and a performance delete each lost work with no way back. Copying loops to keep them would cost memory and time on the audio thread.

**Decision.**

- SHIFT+PLAY undoes the newest destructive action, one step per kind; the newest valid step of any kind is the one undone.
- PLAY is the clear-all button and SHIFT is a modifier that destroys nothing on its own, so the pair sits where the biggest loss happens and needs no free pad. A double tap of PLAY was rejected: PLAY clears on its press, so a second tap would be a second clear. While SHIFT is held the PLAY light is green when an undo exists and dark otherwise.
- Loops: the audio thread keeps each erased or cleared take in an undo slot that shares the pool chunks by owner count (`LoopEngine::shareTake`, ADR-114). Nothing is copied. Restore adopts the take with its position from `rsm`/`coff`, so it lands in phase as if it had never stopped. Kept takes give their chunks back when fewer than an eighth of the pool is free.
- CLEAR_ALL undo also brings back the params (not the live pitch bend, monitor fold, sustain or transpose voices), mutes, sidechains, master length, recorded tempo, the shuffle and gate modes, the arrangements and a running pattern, then pushes Restore(every); only takes still kept come back. It expires at the next ARM of any looper (Forget(every)), the next CLEAR_ALL or a load.
- Loop erase undo pushes Restore(looper) and brings back the loop's mute from before the press, its sidechain and its arrangement bits. It expires at the next ARM of that looper (of any looper if the erase emptied the set), a CLEAR_ALL or a load. An erase of a take that never settled keeps the earlier erase's slot (49324e9b).
- A pattern clear keeps a copy taken through the sequencer mailbox before the clear.
- An arrangement overwrite or hold-clear keeps the old slot, sound and state pattern; the sampler's state and drum clears are deferred until the step expires and skipped if the slot was refilled.
- A drum clear first stores the bank into a free hidden state slot of the left column (bottom row first, never the kit column) and applies it back on undo. No sampler hook is needed. With all five left-column slots holding states a drum clear has no undo.
- A performance delete renames the folder to a hidden trash name; undo renames it back on the store's worker (ADR-138).

**Witness.** `test/loop-undo` (device-agnostic.yml): four loops cleared with one CLEAR_ALL command keep the pool's free count unchanged, the wipe's largest step 0.0203 against 0.0326 while playing, and after 0.6 s every loop is restored sample for sample in phase over two turns (worst difference 0); erase, re-arm and forget return every chunk; under ASan, UBSan and TSan. `test/play-grid`: SHIFT+PLAY after PLAY pushes Restore(every), after a hold erase Restore(looper). `test/play-mode`: undo brings a cleared pattern back. `test/performance-save`: delete, undo, delete twice, the next save purges.

**Engine fix found by the witness.** The wipe dropped a settled take's seam tail on its first sample, which lost the seam crossfade mid-fade (a 0.38 step, a click on any erase or clear within 240 samples after a loop top) and let the idle write head zero a sample of chunks an undo slot shares. The tail is now kept until the fade reaches silence (cb9d444a).

**Not measured on hardware.** PLAY then SHIFT+PLAY, and a hold erase then SHIFT+PLAY, on the Pi.

## ADR-135 — A double tap is exactly two taps within 400 ms, committed 400 ms after the second (2026-12-22, specs/mc-420-better-instrument.md items 3 and 16)

**Context.** The drum button (66), pad 38 and the arrangement store acted on the second of any two presses within 400 ms. Taps at musical rates (sixteenths at 100 bpm are 150 ms apart), or an APC Key25 re-sending note-on for a held pad, cleared all 25 drums or the pattern mid-song.

**Decision.** Repeated note-ons never reach the grid (ADR-112). A double tap counts presses and commits only when exactly two fell inside 400 ms and no third followed, 400 ms after the second. A clear therefore lands about 400 ms after the second tap. Pad 38 still turns its page on every tap, so a double tap leaves the page where it was. The arrangement double-tap store takes the loops that were playing before the first tap and puts that mix back, because the first tap already applied the button. A drum button never takes the double-tap store. The documented gestures are kept; only their accidental triggers are removed.

**Witness.** `test/play-grid`: taps at 0, 150, 300 and 450 ms on 66 and 38 clear nothing, a clean double tap does. `test/play-mode`: pad 38 taps at 150, 300 and 450 ms keep the pattern; a double tap clears after its window (befbb17c fixed the check to wait from the second press). `test/preset-buttons`: two hits 125 ms apart keep a drum, an overwrite stores the pre-tap mask.

## ADR-136 — Loop lights stay still while loops play (2026-12-22, specs/mc-420-better-instrument.md item 14)

**Context.** Loop pads showed level colours, which changed every frame while loops played, so the control loop woke every 33 ms and wrote LEDs for as long as anything played: battery and heat for a display nobody reads mid-song.

**Decision.** A loop with content is steady green while it plays, blinks yellow while paused and red while recording; a take running on to its length blinks green (new). The level colours show only while SHIFT is held. `changesWithoutInput` is true only while SHIFT is held, so playing loops no longer keep the grid awake. The software blink wakes on its own 250 ms half period only when a software-blink surface shows a blink (ADR-115).

**Witness.** `test/play-grid` and `test/led-beat-pad` (run 51105372363 green).

**Not measured on hardware.** LED writes per second with four loops playing and SHIFT up, which should be none.

## ADR-137 — A saved performance loads on a second press (2026-12-22, specs/mc-420-better-instrument.md item 16; supersedes the load gesture of ADR-109)

**Context.** SHIFT and one short press replaced everything playing with a saved performance. SHIFT is held for many other gestures, so a stray arrangement press while reaching for SHIFT+sustain or SHIFT+CLOUD loaded a performance over the live set.

**Decision.** SHIFT and a press on a saved performance arm it (hardware green blink, shown with or without SHIFT). A second press of the same button within 3 s loads on the press. Any other press disarms; SHIFT press or release does not, so SHIFT can be let go between the presses. Unsaved buttons do nothing. The SHIFT plus 1 s hold delete is kept and is cancelled by releasing SHIFT, any other press or a lost controller; SHIFT+PLAY brings a deleted performance back until the next save (ADR-134).

**Witness.** `test/preset-buttons`: performance arm, confirm and delete.

## ADR-138 — Performance format 2: each clip once, factory kits by reference, one sync per save, a delete that can be undone (2026-12-22, specs/mc-420-better-instrument.md items 5, 17, 23 and 28; extends ADR-104 and ADR-109)

**Decision.**

- Sampler clips sit once in `clips/`, keyed by every pool chunk the clip uses plus origin and length (not the first chunk alone, so two clips can never share a file). kit.json names them with `"clip"`. A load reads each file once and shares it, so a loaded performance uses the pool memory it was saved with.
- A bank equal chunk for chunk to a resident factory kit is saved as `{"factory", "sha256"}`; the digest is SHA-256 over the kit's audio as the store holds it. The drive keeps one copy per kit and digest under `aloop-performances/.factory-kits/<name>-<sha16>`, written once per drive, so a reference still loads when the kit is not resident or has changed.
- A save writes without per-file fsync and without sleeps, then syncfs, fsync of `aloop-performances`, one rename and fsync. strace on tmpfs and FAT: 1 syncfs, 2 fsync, 1 rename.
- A delete renames the folder to `.trash-<name>`; only the newest is kept, the next good save purges it, and `restoreRemoved()` runs on the store's worker so undo never touches the drive on the control thread.
- Format 1 (`"file"` entries, `slot-NN/drum.wav`) still loads.
- The kit wait sleeps on an eventfd, inotify on the kit folders and mount-table changes, with no give-up, and the fetch script retries with doubling waits up to 60 s.
- The store side of phrase-timed adoption (`adoptBlock(..., PhrasePosition)`) starts the fade 960 frames before the phrase top and adopts in the block holding it; the audio thread does not call it yet.
- `UsbRecorder` drains on its own nice-10 thread started once by `start()` after the audio starts; a full ring drops the incoming block and counts it.

**Witness.** storage.yml run 51107142274, all three jobs green: `test/performance-save` (dedupe, format 1 load, factory references and drive copies, delete/undo/delete twice/save purges, adoption landing on the top at offsets 0 and 47, kill halfway, SHA-256 vectors), `one-save-syncs.sh`, `test/usb-storage` (one gap of 40 blocks with no repeats, 2000 control ticks completed while the drain was stalled, clean under TSan; 3,500,032 samples converted with none different), `test/netboot-fetch/factory-kits.sh` (the store still waiting at 65 s, all five kits read 68.1 s after two server failures).

**Not measured on hardware.** A REC save to a real FAT stick during a KO jam: duration, block writes, xruns and recorder overruns while syncfs runs; the recorder thread's nice and core.

## ADR-139 — The Pi 4 keeps its full clock and stock voltage; RCU polling goes (2026-12-22, specs/queue/mc-420.md item 02)

**Decision.** `rcu_nocb_poll` leaves the kernel command line. The Pi 4 stays at 1500 MHz with the firmware's own voltage. No undervolt goes below `dvfs=1`, and `dvfs=1` itself is not used.

**Why.** Measured on the Pi 4 with 20 loops, sampler and synth playing (archive#pi4-clock-and-voltage-2026-12-22). Without polling there are 14 to 26 % fewer interrupts and nothing else changes. The core voltage reads 850 mV at 1500, 1000, 800, 700 and 600 MHz, and at 1500, 1000 and 800 MHz with `dvfs=1`, so a lower clock saves no voltage: 800 MHz ran 1.2 degrees cooler and took the longest block from 582 to 834 us of 1333. That headroom is worth more than a degree. 600 MHz overran a block (1457 us) and added 50 frames of round trip.

**Rejected.** A negative `over_voltage` or `over_voltage_delta`: too low a voltage can stop the board before Linux, where no watchdog of ours runs, and only a hand on the power brings it back. Raspberry Pi also warns that an undervolted Pi 4 can lose PCIe, which carries its USB ports.

**Not measured.** Supply current: the board has no meter. The Pi 3B+ and Pi 5 were not on the bench; the Pi 3B+ still needs its 1.2 GHz pin against the thermal limit.


## ADR-140 — A take arms at the press sample (2026-12-22, specs/mc-420-better-instrument.md, the instrument implementer's arm handoff)

**Decision.** The audio thread turns each arm press (`LooperDesk::takeArmPressMicros`, CLOCK_MONOTONIC_RAW from the kernel-stamped MIDI read) into a lead in samples against the capture time of the block's first record sample: the capture htstamp (CLOCK_MONOTONIC) minus the capture backlog, or `blockOutputMicros` when nothing captures. The offset between the two clocks is read around the arm, only when a press is pending. A positive lead backdates the arm through a 4096-sample pre-roll that `LoopEngine` keeps of its record input; a negative lead arms inside the block at that sample. The press phase is the master phase at the arm sample (`masterPhase - lead x phasePerSample`), and `armSampleOfLooper` is the sample count minus the lead. A finish's length is corrected in `apc_grid` by the samples from the published write-index time to the press.

**Why.** An arm used to land on the first sample of the next block after the control thread read the press: 0 to 1.3 ms late plus the read delay, different on every take. The press is the musician's moment; the lead puts the take's first sample there to the sample, at no latency.

**Evidence.** test-loop-arm-lead.yml run 51144521655 (x86 and arm): a lead of 0 renders bit-identically to an arm without a lead; every lead from -63 to +4096 keeps the loop length at its target, the press phase equal to the phase at the arm sample, and nothing of the take before the arm sample; a press 1 ms before the block leads by 48, 0.5 ms into it arms 24 in, later than the block arms on its last sample, 200 ms back clamps at the pre-roll, an unreadable time does not lead; the mark-to-press correction is within 2 samples of -48. Clamped leads are counted (`arm_leads_clamped`).

**Rejected.** Moving the press stamp onto the audio clock in the control thread (it does not know the capture backlog); a pre-roll in the pool (a lead never exceeds 85 ms, and the engine already holds the input).

## ADR-141 — A loaded performance starts on the phrase top (2026-12-22, specs/mc-420-better-instrument.md item 17)

**Decision.** The audio thread passes `adoptBlock` the phrase position of the next block's start (master phase, master length, phase slope), so a loaded performance's loops start on the frame of that block where the phrase top falls, and `armSampleOfLooper[0]` is the sample count plus that frame. `captureBlock` takes N. The leftover `cmd/clearall` read went (nothing writes it).

**Why.** A load landed on the next block's first sample wherever the phrase was, so with Link peers or a running master it started up to a phrase off.

**Evidence.** syntax and build on Actions (build-binary on 53c4c4d7). Needs the Pi: a load with Link peers landing on the phrase top.

## ADR-142 — A re-hit keeps its attack over the stolen voice's fade (2026-12-22, specs/mc-420-better-instrument.md item 10; the Pi's clipping re-hits)

**Decision.** One voice per drum key with a 48-sample linear fade of the stolen voice stays; the new voice starts at full gain from its first sample. The re-hit test judges re-hits under 0 dBFS, sample for sample against that model, and rising less over one hit than two full voices would (+6.02 dB).

**Why.** Independent voices reached +2.47 to +5.80 dBFS with 15316 to 85297 samples at or above full scale per factory kit; through the sampler the worst re-hit is -5.41 dBFS with none. The 1 ms overlap still lifts a re-hit by up to +3.83 dB over one hit (edm +3.42, psytrance +1.63, lofi +3.83, boombap +2.05, percussive +0.25). Every fade step stays below the clip's own largest step (8335 against 8866 LSB at worst).

**Rejected.** Ramping the new voice in over the same 48 samples when it steals a sounding one: it holds re-hits to one hit's peak but takes up to 2.97 dB off a re-hit's attack, the softening instrument item 24 removed from one-shots. A shorter fade: the fade step would pass the clip's own steps and click.

**Evidence.** test-kit-rehit.yml run 51143612600 (figures above) and its pass on f93cd46d (run 51146973736); the groove (8 bars of all 25 pads, 360 hits) peaks -2.67 to +1.13 dBFS before the knee and -2.67 to -0.26 dBFS after it.

## ADR-143 — The USB gadget mirror runs only while a host listens; a stream start is not a stall (2026-12-22, specs/mc-420-better-platform.md items 3 and 14)

**Decision.** The stall watcher thread reads `/sys/class/udc/*/state` once a second (`usb_host_state.h`); the audio thread converts the master to int16 and writes the f_uac2 PCM only while a port reports `configured`. With no UDC class at all the mirror behaves as before. From each stream start until its first block has run, the watcher allows 1.5 s instead of 250 ms before the in-process reopen.

**Why.** With no host attached the mirror wrote every 64th block into a PCM that refused (-EAGAIN), and converted every block for nothing. The Codec Zero takes about 1 s to start each stream, so a 250 ms watch over a start would reopen it in a loop. The 2 s abort is the platform watchdog's; a second one here would race it.

**Evidence.** test-usb-host-state.yml (fake UDC trees: none, empty, not attached, suspended, configured, two ports, default, a near-miss state); status field `audio_device.mirror_host_listening`. Needs the Pi: `strace -c` of the audio thread with and without a host, and a Codec Zero boot without a stall reopen.

## ADR-144 — vc4 HDMI opens through the hdmi plugin (2026-12-22, specs/mc-420-better-platform.md, the platform implementer's handoff)

**Decision.** A card whose id or name says vc4hdmi or vc4-hdmi, and is not on USB, becomes `hdmi:CARD=<id>,DEV=<n>` in the route key; `cardIdOfDevice` reads the card of a `CARD=` name, so route presence, KO detection and the period choice work on it. HDMI is still chosen only when named.

**Why.** vc4-hdmi takes only IEC958_SUBFRAME_LE, so `hw:` refuses every linear format aloop offers; the hdmi plugin wraps the samples into subframes.

**Evidence.** device-agnostic.yml run 51148306755 (test/alsa-device-select: named, matched and plugin-named HDMI, the route key's card, presence and shape). Needs the Pi: HDMI playback-only at 64 frames, round trip and xruns.

## ADR-145 — Link has one writer, a seqlock snapshot and a wake fd (2026-12-22, specs/mc-420-better-instrument.md items 12 and 20)

**Decision.** Only the control thread commits Link session state: `imposeTempo` posts to a mailbox with a sequence number and signals an eventfd that `ControlLoop` runs `applyPending()` on; `controlTick` drains it too. The published snapshot and the beat reads include the pending tempo at once. `audioRead` is a seqlock over the snapshot (release stores, acquire loads), at most 8 attempts, then the thread's last consistent snapshot.

**Why.** The MIDI thread and the control thread both committed, so a steering commit held across an impose could revert the tempo, and the double-buffered snapshot could be read torn. A first-loop impose waited for the 200 ms tick.

**Evidence.** link-bridge.yml run 51146710028: under TSan 2,048,849 reads against 47,412 ticks and 82,217 imposes, 0 torn (the old double buffer: 10,373 torn); an impose reaches the snapshot in 0.047 to 0.101 ms instead of 35.8 to 180.1 ms (mean 101.8); red check on afbaaa5a fails four tempo checks, 5 torn snapshots and 20 TSan races. Cost: `audioRead` 15 to about 100 instructions, once per block.

**Rejected.** Running `controlTick` on the wake (it steers and shortens the peer settle); fences as in `LoopPhaseCell` (TSan cannot check them).

## ADR-146 — The loop phase with swing is written in runs (2026-12-22, specs/mc-420-better-instrument.md item 29; its gate gave way to ADR-182)

**Decision.** `fillSwungPhase` splits each block at swing-cell edges, placed with the per-sample expression, and writes each run from its first frame by copy or one compare-and-select.

**Why.** The per-sample loop took a `fmod` and a `floor` a sample.

**Evidence.** `test/swing-phase`: bit for bit against the per-sample loop in 2.4M blocks.

**Rejected.** Recurrences carried across blocks (the error grows over a set); placing samples by the reciprocal (run 51144869300 put 435 samples across the old steps).

## ADR-147 — Sampler clips are int16 in the pool (2026-12-22, specs/mc-420-better-instrument.md item 25)

**Decision.** `ClipTrack` stores sampler clips as int16 in the same pool, 8192 samples per 16 KiB chunk; loop takes stay float in `PoolTrack`.

**Why.** Every clip value was already an integer in [-32768, 32767] (record clamp, rounding on read, (short) trim fades), so float storage doubled the bytes for nothing.

**Evidence.** sampler-int16-clips.yml run 51141487911: sampler-states and sequencer-voices digests identical before and after; the five factory kits take 685 chunks (11.2 MB) instead of 1,304 (21.4 MB); bytes read per voice sample and reference-count operations on a state switch halve; the kit digest hashes the same bytes. The Orange Pi pool was raised from 64 to 88 MB for the kits (ADR-110) and could come back down.

## ADR-148 — Every image boots a prebuilt read-only root; the package install is the fallback (2026-12-22, specs/mc-420-better-platform.md item 11)

**Context.** Alpine's diskless boot unpacks the overlay and installs every package of its world into RAM at each boot: from the card on an SD image, from the lab server when netbooted. That is CPU and I/O between the kernel and the first sound, and a boot that depends on a package repository.

**Decision.**

- `image/build-root.sh` runs Alpine's own aarch64 `apk` in CI over the image's repository and its final overlay, with the options the initramfs uses, and packs the result as `aloop-root.sqfs` (zstd squashfs) beside the overlay. It carries the overlay's sha256 and its package list.
- `aloop_root=` on the command line names it: a file on the boot medium, or an http URL on the lab server. The patched `/init` (`image/patch-initramfs-init.sh`, `image/config/init-prebuilt-root.sh`) mounts it read-only with a tmpfs overlay on top, so a boot starts clean every time and writes stay in RAM.
- The overlay keeps its role. One that matches the root's sha256 is already inside it and is not unpacked; any other (an `lbu commit`, `refresh-apkovl.sh`, a hot deploy) is unpacked on top, keeping the accounts the root's packages created. A package the root lacks is installed from the repository.
- Every failure (no file, a failed download, a kernel without squashfs or overlayfs) unmounts what was mounted and runs the old package install, so the repository stays in the boot tree. `/etc/aloop-boot-root` and the console line `aloop-root:` say which one booted.
- The kernels build in `SQUASHFS_ZSTD` and `OVERLAY_FS`; `check-rt-kernel.sh` refuses a boot set without them.
- The overlay ships `/etc/conf.d/modloop` with `overlay_size=` empty. Alpine's default of 0 counts as set, so once overlayfs is built in its modloop service overlays `/lib/modules` and runs `depmod` over every module at each boot.
- `kernel/rpi-lean.fragment` drops the drivers nothing on the instrument uses and `kernel/select-firmware.sh` the firmware nothing declares: fewer modules to probe, less to fetch when netbooted. A driver missing from it comes back by deleting its line.
- The lab server cannot run Docker, so it serves the prebuilt root of the newest green image build with the overlay it assembles itself.

**Why not the spec's shapes.** One root inside the initramfs would be unpacked into RAM whole at each boot and could not fall back. A kernel without modules would need a build per board and would drop USB devices nobody listed.

**Witness.** test/prebuilt-root/run.sh (every choice and fallback), test/prebuilt-root/mount.sh (real squashfs, overlay and HTTP mounts), the patch on Alpine 3.20's real `initramfs-rpi` (test-image-services.yml), test/netboot-fetch (the validator refuses a missing or foreign root), validate-image.sh and validate-netboot.sh on every board, and boot-qemu.yml, which boots the Pi 3 image to aloop with `REQUIRE_PREBUILT_ROOT=1`.

**Evidence.** In QEMU (order only, the runner's speed varies) the package install reached aloop at 48.4 s (run 51162619463) and the first prebuilt root at 84.9 s (run 51165604821), 42.6 s of it in the modloop service's overlay step, which is why `overlay_size=` is empty. With that and the lean kernel it reaches aloop at 33.2 s with no package installed (run 51175594592). The kernel release falls from 106 to 71 MB and the Pi 3 modloop from 35.7 to 20.1 MB; the generated configs keep every symbol of the audio table and loadable modules fall from 1914 to about 890. About 5.5 s of the 33.2 lie between `/init`'s last line and OpenRC's first, against 1 s after a package install; the cause is not known.

**On the netbooted Pi 4** the first audio block comes 16.5 to 16.6 s after the kernel starts with the prebuilt root, 17.5 s without `aloop_root=`, 17.0 s when the root file is missing (archive#prebuilt-root-pi4-2026-12-23). About 6 s of each is the initramfs looking for boot media, which a netboot does not have. The 5.5 s gap of QEMU is not there: under 1 s.

## ADR-149 — The Pi 4 and Pi 5 images offer a bootloader with a boot watchdog, and flash it only when asked (2026-12-22, specs/mc-420-better-platform.md item 6)

**Context.** The initramfs watchdog (ADR-119) starts with Linux. A hang in the board's own bootloader before that waits for a power cycle. The bootloader's `BOOT_WATCHDOG_TIMEOUT` covers it, but it lives in the board's EEPROM.

**Decision.**

- `image/eeprom-update.sh` takes the pinned official bootloader (`image/eeprom.pin`, commit and sha256), keeps its default settings, and sets `BOOT_WATCHDOG_TIMEOUT=120`, self-update on, and network boot as the last boot mode. The SD image carries it in `bootloader-update/`, where the bootloader does not look.
- `/opt/aloop/bootloader-update.sh stage` copies it to where the bootloader does look. It refuses another board, a bootloader or update that is not older, and settings of the owner's that it would replace (`--replace-config` accepts that).
- The netboot root carries none of it, because the bootloader also updates itself over TFTP.

**Why not on every boot by itself.** The bootloader compares only timestamps and replaces the whole configuration, so it could undo the owner's settings, and a power cut during the write leaves a board that needs a rescue card. A flash that outlives the SD card is the owner's choice.

**Why 120 s.** A board without a card searches USB and then waits up to 45 s for DHCP before TFTP starts; 45 s could reset it in a loop.

**Witness.** test-image-services.yml, job bootloader-update: the written image differs from the official one only in its settings and timestamp, and the device script refuses each case above. validate-image.sh fails an image that would flash by itself.

**Not measured on hardware.** One staged update on a Pi 4: the settings read back, a normal boot afterwards, and that the bootloader's watchdog does not reset a boot that is going well.

## ADR-150 — Loops return after a crash, at the phase they had reached (2026-12-22, specs/mc-420-better-platform.md item 3)

**Decision.** `LoopJournal` (`src/dsp/loop_journal.h`) writes every settled take, each looper's play, volume, sidechain and latency bias, and the master into the shared pool's journal. The audio thread fills one preallocated snapshot when something changed, at most every 4096 frames, and once a second otherwise; a publisher thread outside the realtime class, woken by an eventfd, checksums and publishes it. A chunk named by a journal that recovery could pick keeps a journal share until a newer journal without it is published. A respawned aloop recovers before the first `acquire`, posts the session tempo to Link, and restores on the first block with a timed output (or after 64 blocks): each take resumes at its read position, moved on by the frames between the last heard sample and this block's. Nothing is published before that restore. The grid follows `restoredLoops()`, so the pads show the loops and a press does not record over one.

**Why.** The pool survived a crash (e8516fd6), but nothing named the loops in it, so a crash on stage still emptied the set.

**Evidence.** test-loop-journal.yml run 51155478736 (ASan with UBSan, and TSan, on x86-64 and arm64): killed at random times and inside a publish, restored takes equal the uninterrupted render bit for bit. The whole instrument (device-shapes.yml job crash-return, run 51189287548, x86-64 in a KVM guest with `snd-aloop`): three loops, two playing and one paused, came back after each of two `kill -9`, playing 0.56 s and 0.55 s later, with the same lengths, latency biases, master and play states, the same peak level (0.4444 before and after), and the phrase top 1.12 and 1.43 ms from its old line (bound 3 ms); a press on the paused pad played its loop. The Pi witness is in PENDING_VALIDATION.

**Limits.** `rc-service aloop stop` and `restart` still start clean. Kept undo takes, sampler clips, patterns and dial positions do not return. If Link starts late and the session tempo differed from the recorded one, loops play at the recorded tempo until Link is up.

**Rejected.** Publishing on the audio thread (a checksum and copy of up to a full chunk map); restoring on the very first block (its output time is not yet measured).
- **A loop without a sound in it is a loop** (2026-12-23). A finished take that holds only silence owns no pool chunk, so the engine called it empty and the journal left it out: after `kill -9` such a loop, and with it the tempo when it was the first one, was gone, while its play light stayed. The engine now remembers that a take was finished (`LoopEngine::holdsTake`), so it also comes back from an undo; payload format 3. Saved performances still leave silent loops out. `test/loop-journal` kills with silent loops, alone and beside others; `test/device-shapes/crash_return.py` kills the whole program 24 times at random moments while it plays, during a take, as a take ends and during an erase.

## ADR-151 — The browser portal is a separate process, and Wi-Fi stays up five minutes (2026-12-22, specs/mc-420-portal.md)

**Decision.** `aloop-portal` serves the pages on the access point and exchanges datagrams with aloop's control loop. It runs at nice 10 on core 0 of a four-core board and is the first process the kernel gives up when memory runs out. aloop knows nothing of HTTP.

- The page gets one binary frame when it opens and byte deltas after that: 30 a second while something changes or is touched, 10 otherwise, none while no page is visible.
- Beats are not sent. The frame carries the beat line (a beat, the time it is heard, the tempo), the page keeps its clock in step by an exchange over the socket, and each screen refresh draws the beat that is heard while it shows. Wi-Fi jitter moves neither.
- Anyone on the Wi-Fi may watch. Control needs a browser approved by the blinking gate-mod pad or three keys. With no controller attached and no browser paired yet, the first browser is accepted.
- A service worker was specified and cannot exist: 192.168.4.1 over plain http is not a secure context. Files are named by content and kept by the browser for a year instead, and the open page reconnects by itself.
- A portal control that can lose work acts after a half-second hold with a visible fill: a brushed touch on glass gives no feel of a button. Letting go early, sliding off, a hidden page or a lost connection cancels it. A browser that walks out of range closes nothing, so while it holds something the server waits 3 s for an answer, and 15 s otherwise: a page that only watches survives a weak spot. The instrument's buttons are unchanged. Record keys records from the press: the take is on trial (`src/portal/keys_take.h`), the old sample stays, and only a completed hold lets the take replace it when the finger leaves.
- Wi-Fi goes off after 300 s without a station or a Link peer (120 s before), and `wifi_always_on` keeps it on.

**Witness.** `test/portal/run.sh` against a simulated instrument, on the server built the way the image builds it; `test/portal/link-lost.sh` in a network namespace of its own (STOP ALL let go 3.4 s after the link was lost, 15.5 s with one wait for all); `test/net-idle/run.sh`. On the device: docs/PENDING_VALIDATION.md.

## ADR-152 — Bluetooth MIDI is a small GATT client inside aloop (2026-12-22)


**Decision.** `BleMidiCentral` (`src/control/ble_midi_central.h`) runs in the control loop: the kernel management socket, an L2CAP socket on the attribute channel that accepts the kernel's own reconnections, and a raw HCI socket that reads the interval the link got. It asks for 7.5 ms, latency 0, a 1 s timeout, and steps to at most 15 ms after two early drops. Packets are placed by the keyboard's own timestamps: the smallest arrival delay seen is the offset, and each note plays at its stamp plus that offset plus one interval and 1 ms. A dropped link closes its input source, so the unplug path (ADR-112) releases its keys. The scan runs only while pairing or while a remembered keyboard is away: fast for 30 s, then under 5 % of the time. With nothing remembered the controller is not powered. Raspberry Pi boards only.

**Pairing.** The radio offers a keyboard-only input, so a keyboard that wants a passkey can ask. Ordinary security is asked for first; protection against eavesdropping only when the keyboard refuses that. Outside the pairing gesture a keyboard with a saved key must encrypt with it before anything it sends is read, and passkey requests, confirmations and new keys are refused. After three refused keys it is tried once a minute until the player pairs it again; a keyboard that never encrypts has no such proof, and a device copying its address could play.

**Why.** BlueZ's MIDI plugin hands notes to the ALSA sequencer, which this image does not have, drops the packet timestamps, sets no interval and runs outside the realtime threads.

**Evidence.** test/ble-midi/run.sh, simulated radio: at 7.5 ms raw notes arrive 4.6 ms late on average with 6.8 ms between-note jitter; placed by timestamp, 9.2 ms and 0.9 ms. At 15 ms, 17.1 ms and 0.9 ms. With 2 % retransmissions 64 of 4000 notes come late. On a Pi 4 with an SMK-dee keyboard 15 to 29 % of packets came late, by whole connection events, depending on the Wi-Fi around it (archive#smk-dee-radio-2026-12-23).

**Image.** `disable-bt` is gone. The Broadcom patch files were already in the modloop. The Pi 3 and Zero 2 W lose the serial console: the mini UART would hold their core clock at 250 MHz.

**Rejected.** bluetoothd; no de-jitter (lower mean, but uneven notes); de-jitter shorter than one interval (late notes at random).

**Amended 2026-12-23: where the pairings are kept.** On the mounted boot medium, else on the USB drive as `aloop-performances/.aloop-ble-midi.conf`; a netbooted Pi has no boot medium and lost them at every restart. A drive that mounts after the start is read then. The log says saved only for one of these two (archive#ble-pairing-after-restart-2026-12-23).

## ADR-153 — The SMK-37 plays everything; fader 4 is the page (2026-12-22)

**Decision.** One profile for the SMK-37 PRO and ELITE over USB and Bluetooth, on the factory preset. The position of fader 4 picks one of five pad pages, with three steps of hysteresis, and the page survives a reconnect. Fader 1 sends CC 64, the same as a pedal, so both are sustain. The pitch wheel goes to the absolute bend, and a wheel at 64 releases it. A tapped tempo anchors the first loop's tempo solve in place of 120, while the session still has it, and never takes Link tempo ownership. The mod wheel has no centre spring, so it drives only the synth's modulation. New actions: note 88 taps the tempo while there is no loop, note 87 stops and starts the clocked receivers. Neither touches Link's transport.

**Why.** The keyboard shows none of our lights, so the page must be visible on the keyboard itself, and its other buttons send undocumented messages.

**Evidence.** controller-profile-harness replays every pad on every page and checks that every grid action is reachable. test/clock-follower: one stop within a pulse, clock kept, start on the next bar. The table is not checked on a real keyboard.

**Limits.** The keyboard reports a fader only when it moves, so the pads are drums until fader 4 is touched after switching on. It is also a USB sound card; device selection leaves it out (c9f3446f).

**Rejected.** A held page pad (costs a pad on each page, and nothing shows the page); Mackie Control on its third USB port (absent over Bluetooth, notes undocumented).

## ADR-154 — Screens draw on the heard beat, through KMS page flips on HDMI (2026-12-22, replaces the frame rates of c257b169, the idle rate of ADR-054 and ADR-053's rejection of KMS)

**Asked.** Earlier, the owner asked for the displays to run at a quarter of their rate, to spend less CPU (c257b169). On 2026-12-22 the owner reported that beat and metronome feedback was very slow on HDMI and on the Matrix Orbital, on every version, and wanted it on screen when it is heard. Both hold: a screen draws only when something it shows changed or a beat lands, on the control core. On 2026-12-23 the owner asked for the right moment and efficiency together, and dropped the Orange Pi Prime from the hardware check because the Matrix Orbital was as slow on a Pi 5.

**Cause.** The quarter rate left 528 ms between HDMI frames, 500 ms on text panels and 200 ms on OLEDs, and ADR-054 made that three times longer while idle. Free timers knew nothing of the heard time in the telemetry, so a beat showed anywhere inside a frame and some beats never showed. The framebuffer has no refresh time and no flip. The Pi images loaded no KMS driver. The Matrix Orbital got a beat only when its frame came round, then waited for the wire.

**Decision.** `BeatLine` (`src/display/beat_line.h`) turns the telemetry's `blockOutputUs` and `masterPhaseBeats` (Link's beat with peers and no loop) into the time of every coming beat. `KmsScreen` sets the mode, draws for the refresh a frame will be lit in and flips; `VblankClock` predicts refreshes from the flip events, `CommitLead` learns how late a flip can be committed. A beat goes to the refresh nearest to it. Text panels and OLEDs send a beat's cells ahead by their wire time and hold other updates clear of it. `GuiPainter` redraws only regions whose content changed. Display threads run at `SCHED_FIFO` 5 on the control core once their first picture is up, below MIDI, the clock and audio, since at nice 10 any control work delayed a beat. The Pi images load `vc4-kms-v3d,cma-64`; without DRM the framebuffer path stays. A Matrix Orbital stays at 19200 baud unless `matrix_orbital_baud` is set, because the module remembers the change after power-off.

**Amended 2026-12-23: no polling.** The first version still looked at every other refresh and every 50 ms on panels, 24 to 65 wakeups a second. Now a screen sleeps until the next beat edge (a beat, or the end of its 120 ms flash) or until `ShownState` (`src/dsp/shown_state.h`) reports a change. The audio thread compares each block's telemetry with the last reported state and makes one futex wake when record, play, content, modes, peers or tempo changed or the phase jumped by over 2 ms, and none when no screen waits; the loop journal and the sequencer already wake their readers this way. Meters, load and progress move when the flash ends. `ShownState` holds the peaks between looks. Without a beat a screen looks once a second, four times with an audible meter. Stopped loops without a Link peer show no running beat, so a stopped instrument rests. A panel sends the beat's own cells first and other changes after them: on the OLED, a recording start in the same look had widened the changed span from the digit to the whole row and made that beat 13 to 15 ms late.

**Evidence.** archive#display-beat-2026-12-23: the same beat error as the polling version at a sixth of its wakeups on HDMI and a quarter to a fifth on the Matrix Orbital, a press on screen in 13 ms on HDMI and 4 to 6 ms on the Matrix Orbital. archive#display-beat-2026-12-22: emulated panels and a `vkms` display, the display code before and after under one rig. Median beat error 223 to 276 ms before (OLED 97 ms), under 0.5 ms after; on HDMI 95 % of beats within half a refresh; no beat missed. `test/display-beat/units.cpp`: the partial painter equals a full redraw over 100000 random changes. `overlay-twice.sh`: with the `hdmi` audio setup, which names the overlay again, the device tree is the one it had before.

**Cost.** Playing at 127 bpm: 5 wakeups a second on HDMI and the Matrix Orbital, 14 on the HD44780 and Crystalfontz (each transfer or reply is one), 41 on an OLED (each I2C write is one). Stopped or empty: 1.4, OLED 2.8. HDMI takes 0.07 % of a CI core, about the quarter rate's cost. The audio thread's compare takes 26 to 56 ns a block on CI and the host.

**Late virtual CPUs.** Run 51194429949 had 95 % of the panels' beats within 13 to 18 ms. The rig now times a bare `SCHED_FIFO` sleeper beside the display. In run 51204158996, with CPUs allowed to halt, that sleeper was 2.1 and 3.4 ms late at 95 % and the display 2.2 and 3.5 ms; with CPUs kept awake the display was within 0.08 ms on the HD44780. So a long sleep on a halted virtual CPU ends late, whatever the thread runs; the first run had no sleeper beside it, so its larger figure is put down to the same cause. A Pi's idle state is not measured; the light-sensor check on a Pi decides it.

**Not measured on hardware.** Beat to light on a real monitor and panel, the CPU on a Pi, boot time and power with vc4 loaded, and xruns with a screen in use. Steps in `docs/DISPLAYS.md`.

**Rejected.** A higher fixed frame rate (still up to a frame late, and it draws when nothing changed); the `noaudio` parameter on the overlay (it could remove the sound card the `hdmi` audio setup uses); raising the Matrix Orbital's speed by default.

## ADR-155 — The two-period ring returns to a held round trip (2026-12-22, owner: no latency creep; amends ADR-100)

**Context.** On the Pi 4 the round trip by sound rose from 8.71 ms after boot to 11.32 ms and stayed there, with no xrun counted. snd-usb-audio sends no transfer when the ring holds less than one packet (6 frames at 48 kHz): `prepare_playback_urb` returns `-EAGAIN`. The ring still holds 1 to 5 frames, so ALSA sees no underrun. The card plays a gap, and everything after it is late by the length of the gap. Short stalls add up until the ring and the transfers are full, near 298 frames. ADR-100 rightly took the pacing sleep out of this ring, but the servo went with it, so nothing took the delay back.

**Decision.** `RoundTripHold` (`src/dsp/round_trip_hold.h`) reads the capture and playback delay every block and judges it on four-second means: the driver dates its in-flight audio to whole USB milliseconds, so in some streams a one-second mean swings by 28 frames every 3 to 5 s with no real change. A jump larger than that swing is acted on within a second. Above the held level by 8 frames, playback writes N-1 frames with a crossfade (`dropFrameSeam`), at most 32 times a second (0.07 % fast), until it is back where the streams started, but never below 160 frames: the streams start anywhere from 110 to 233, and a stream trimmed to 140 or 150 has too little audio in flight and runs dry. A start below 160 is left alone until something disturbs it. A start that already stalled is held at the ring plus three quarters of a period, 176 frames at 64 x 2; `round_trip_frames` sets another bound. It never adds a frame and never waits for capture, so ADR-100's overruns cannot return. Dropping on the playback side puts the loops back where they were heard against Link and the KO. A start too low to keep shows gaps at three separate times within a minute; the hold then gives 8 frames, at most the distance between the start level and that bound, and tries lower again after 10 minutes, then half as often each time. An xrun at or below the target gives a step at once. A burst of stalls counts as one time, so it wins no ground.

**Telemetry.** `round_trip_hold`: `target_samples`, `silent_gaps` (dropouts ALSA never counted), `gap_frames`, `dropped_frames`.

**Evidence.** `test/round-trip-hold`; archive#silent-usb-gaps-2026-12-22.

**Rejected.** Leaving the delay as a cushion against the next stall (the owner wants the delay flat). Dropping capture frames (the loops would stay late against real time). A deeper ring (ADR-100).

## ADR-156 — On SMK37 OPEN the track is the switch between the keyboard and the MC-420 (2026-12-23)

**Decision.** M-VAVE's open firmware gets its own profile beside the factory one, chosen by the names "SMK37 (Pro|Elite) Open" or USB id 3654:7756. Its tracks 1 to 4 stay its own and are ignored. Track 5 carries keys, wheels and pedal; pads on track 8 are loopers, 7 perform, 6 arrange, and two octaves up sound; the faders of tracks 5 to 8 are dials 1 to 4. No passkey is tried by default and nothing is sent to it.

**Why.** Its knobs and buttons send no MIDI, and it has no message for its lights. SHIFT + a pad moves the keys to a track in one gesture, its screen shows the track, held notes end on their old channel, and its factory projects leave tracks 6 to 8 empty.

**A pad press needs pressure.** On channels 6, 7 and 10 keys, pads, patterns and arpeggios send the same notes, and only a finger on a pad sends channel pressure above zero. `OwnSequencerGuard` (`src/control/own_sequencer_guard.h`, before the portal's learned map) holds each note there until pressure follows within 80 ms, then delivers it with the time it was struck, so a take still starts at the strike. Only pressure that rises from zero proves a pad, only when exactly one note waits, and never while another pad of that channel is held: a held pad keeps sending new values, and the second review cleared all loops with a key or a pattern note under a held pad. So pads count one at a time. The exception is our SHIFT: while it is held and no sequencer is known to run, PLAY (then undo) and LOFI (then the synth) pass, and nothing that can touch a loop.

**What is left.** A pattern or arpeggio note that falls in the same 80 ms alone with the finger's pressure, once per pad press at most. Muting tracks 5 to 8 on the keyboard stops it at the source, and the card asks for it. A key held on tracks 6 to 8 blocks the pads there until it is released. With SHIFT held, a key there on the PLAY or LOFI note still undoes or switches the synth; that loses no loop.

**Its sequencer.** Pattern notes use the channels of the keys and pads, and SEQ OUT is on by default. A Start is not always seen (a connection made while it plays, its MIDI clock mode), and a port recovery sends a Stop while it plays on. So transport guards only track 5, where a wrong note costs a sound and no loop; a Stop followed by all-sound-off within 100 ms is taken as a recovery. If it was a real stop just before one, track 5 stays silent until the next Stop. Clock, transport and song position never become a message, so they reach neither Link nor the KO.

**Recovery.** After a failed send the keyboard forgets what it held and sends all-sound-off, and no note-off follows. The guard then drops the hold gestures and releases what that channel held, so no synth note hangs and no held pad turns into an erase.

**Two links.** It sends to USB and Bluetooth at once; while it is on USB, everything but releases over Bluetooth is ignored.

**No clock to it.** It follows a clock only in its MIDI clock mode, where it stops sending transport.

**Evidence.** controller-profile-harness `smk37Open`, test/ble-midi. Read from the source of V01; the USB id, names and pairing constants from its prebuilt library. Not checked on a keyboard: how soon and how surely a short, soft tap sends pressure decides whether taps are missed.

**Rejected.** Shutting all notes between Start and Stop (697ea501: the independent review with the firmware's own simulator recorded, muted and erased loops through it). Proof only for record, clear and erase (one looper pad is record, mute and stop in one). The keys on track 1 (its patterns are there, and the keyboard would have no track to itself). Telling pattern notes by their place on the clock (it would drop a player who is on the beat).

## ADR-157 — Replaced by ADR-172 (the SMK-37 as a panel on M-VAVE's open firmware, 2026-12-23)

That firmware never ran on a keyboard. Its code, messages and tests are removed.

## ADR-158 — SMKSYNTH's MIDI MODE is the switch, held buttons are the pad pages, and a keyboard without a bond is found by its name (2026-12-23)

**Context.** The owner's SMK-37 ELITE runs SMKSYNTH 1.4.3 (GPL-3.0; read, never run or copied). Read from its source: in SYNTH it is an instrument of its own and Bluetooth is off; in MIDI MODE it is silent, its sequence stands still, and everything sends MIDI. The four MAPs are the same out of the box: knobs CC 70 to 77 absolute with acceleration, faders CC 20 to 23, pads notes 36 to 51 on channel 10, buttons CC 127/0, keys, wheels and pedal on channel 1. What it receives over Bluetooth is thrown away, so its lights and tempo cannot be driven. Its Bluetooth stack refuses pairing and encryption, and it makes a new random address at every power-on (it has no chip id to derive one from and does not keep one).

**Decision.**
- **No edits on the keyboard.** The profile uses the factory MAP. MIDI MODE is the switch between the keyboard and the MC-420.
- **Pages only while a button is held** (`Xform::PageHold`): REPEAT perform, SEQ arrange, FX sound, else the loopers. The pads have no lights we can set, so a page that stays would be invisible. A pad ends on the page where it began, and a held page is never resumed after a lost link.
- **Knobs are read as turns** (`Xform::EndlessAbsolute`, `ApcGrid::turnDialBy`). Their absolute values start at 0 at power-on and after a MAP change, and would throw a dial to zero. The first message, a jump of more than 63, and an all-notes-off only set the place; at 0 and 127 a repeated value still turns. The dial moves from where the sound is.
- **A lost release costs no loops.** The firmware sends its pads before its buttons in one pass, and when its Bluetooth queue overflows it drops releases. So clear all from a held page needs the pad held 1.6 s (`DeliberateClear`; undo stays immediate). CC 120 and 123, which it sends on every mode or MAP change and on GLOBE + PLAY, let go of everything it held and bring back the loopers; the modulation zero that follows them is ignored.
- **Over Bluetooth, for every keyboard, a loop is erased after 1.6 s instead of 1 s.** The link itself is only known to be lost after 1 s, so at 1 s a lost release erased the loop.
- **Reconnect by name.** While a remembered keyboard with a random address and no key is gone and no other keyboard is connected, the MC-420 searches for 1.5 s of every 3 in the first 30 s, then 1.5 s of every 9.5. One that offers the MIDI service under exactly the same name takes over the entry.
- By USB it is matched by its product name, Felucca; its USB id 1209:0001 is a shared test id. Its USB sound card is never the audio interface.

**What this costs.** Anything in range that calls itself SMKSYNTH can take the keyboard's place while it is off: this firmware offers no way to tell. Searching shares the radio with Wi-Fi on a Raspberry Pi; it stops as soon as a keyboard is connected. The first message of a knob after connecting moves nothing.

**Evidence.** test/controller-profile (every message of the factory MAP), test/play-grid (a dial turns from where it stands and reaches both ends), test/ble-midi (no key, a new address, another name, pairing by hand, the search rhythm). An independent review of the firmware source against this found the lost releases, the pad order and the erase time; all are fixed here. Not run on the keyboard.

**Rejected.** Relative encoders (an edit in each MAP, and a save). Pages that stay after a tap (nothing shows them). The keyboard's bank B (it only chooses key channels).

## ADR-159 — SMK-dee plays the MC-420 only in its controller mode, and nothing of its own sequence gets in (2026-12-23)

**Context.** The owner's SMK-37 ELITE runs SMK-dee 1.6.1 (GPL-3.0; read, never run or copied). Its synth and its MIDI controller mode are one gesture apart, and no message says which is on. In synth mode the keys and the sequencer also send, on channels 1 to 4. In controller mode the sequencer runs on, silent, and still sends on channels 1 to 4, while the keys send on channel 1 until the player moves them, which power-off forgets. By default it looks for a Bluetooth peripheral itself; set to VISIBLE it is one, and remembers that. It drops SysEx over Bluetooth. CCs sent to it change its sounds, and its autosave may keep them.

**Decision.**
- **Its mode is read from what only that mode sends** (`TwoModeKeyboard`): a knob or fader CC proves controller mode. The switch itself sends all-notes-off exactly four times, all on the keys' channel on the way in and one on each track's channel on the way out; its STOP sends eight, on channels 1 to 8, and one more for the drums. So the length of the burst tells them apart. No note is proof, because its extra tracks may use any channel. Until controller mode is proven nothing passes, so a synth-mode drum track can never press a loop pad.
- **Channels 1 to 12 play only when it is certain that the keys play them:** the keyboard leads (its clock is heard) and its sequencer is stopped. No guess from timing or velocity. On channels 13 to 16 the keys always play: its tracks use 1 to 4, its extra MIDI tracks 5 to 8 unless told otherwise. The card names 13 because it is a C.
- **A release passes only for a press that passed**, else its pattern would cut held keys. A key released on another channel than it was pressed on, after GLOBE + key, still releases.
- **Every all-notes-off lets go of what the keyboard held**, because a key held across the switch is released on the new mode's channel.
- **Pads 1 to 8 (notes 36 to 43) are the upper row**: SMKSYNTH, with the same pad table, was tested on a unit; one comment in SMK-dee says the opposite. Loops 1 to 8 are on the lower row, as on the other layouts.
- **Pad bank A is the loopers, bank B a page picked by fader 4** (as on the factory firmware). Bank A is always the same, so a wrong page never records or erases. Clear all needs 1.6 s. Both knob banks and both fader banks do the same, so a wrong bank costs nothing.
- **Clock out is off until the owner asks** (`keyboard_follows_our_clock`): following rewrites the tempo of the keyboard's project, which its autosave may store. When on, it is sent clock, and one Stop so that it follows; its pattern starts by a pad, on a bar (`KeyboardClock`). It is sent nothing else, ever: no notes, no CCs, no SysEx.
- Pitch bend is centred for a lost keyboard only if it was bent here, not by a keyboard whose bend never passed.

**What this costs.** Connected while already in controller mode, it needs one knob move first (within 10 s of a lost link the mode is remembered, so a keyboard switched off and on that fast may play its synth keys here; no pad or loop). After a gap in the radio while its pattern ran, channels 1 to 12 stay closed until it stops or is silent for 4 s, because it announces a start only once. Keys moved to channels 2 to 12 play once the MC-420 knows they are keys: after the pitch wheel moved (in controller mode only the keys' channel sends pitch bend; a note that came before the wheel may be a pattern's, so then four seconds without one are needed too), after its sequencer was started or stopped, or after four bars of its clock without a note (384 pulses, the longest pattern at its usual step). Until then they are silent, because the note could be a pattern's; the card names 13. A pattern already running at connection that stays silent for longer than four bars (slower steps, empty bars) is taken for a resting one until its next start. While its sequence runs, keys that were not moved are silent; GLOBE + the second C moves them, once per power-on. A sequence already running when it connects is only noticed by a note on another track or its next start.

**Evidence.** test/controller-profile (the map, the modes, the clock on a bar), test/ble-midi (its clock pulses pass), and a USB capture of the owner's ELITE in synth mode: clock at rest, keys and wheel on channel 1. Controller mode has not been captured. With ROUT at SEL its drums share the pads' channel; that is recognised only after it was heard in synth mode, so the card says to leave ROUT alone.

- **NOTE REPEAT swallows the release of keys held when it is switched on**, and sends nothing that says so. A guess (no repeat heard, a time limit) could cut a note somebody holds, so none is made. A key pressed again while it is still held here ends its old note first and plays, on whichever channel it was; before, that press was dropped. One more press therefore ends a hanging note, as does its STOP.
- **After a dropped link** every key and pad held is let go once, releases that come late end nothing, and the mode is remembered for 10 s (`ModesAcrossLinks`).

**Rejected.** Remapping it from here (only over USB, and the coordinator ruled out anything but clock). Channel 1 always (its track 1 would play into the loops). Channel 1 never (silent keys after every switch-on for a player who does not use its sequencer).

## ADR-160 — Any Bluetooth MIDI keyboard plays at once, and an unrecognised one is chosen from a list (2026-12-23)

**Context.** The owner ran three firmwares on one keyboard in a day. Each new name needed a profile before it paired or played well.

**Decision.**
- **What pairs by itself is unchanged:** a device that advertises the MIDI service, whatever its name, or a name with a profile. Everything else connectable with a name goes on a list of up to twelve, in the order found so that a row never moves under a finger, and is connected to only when chosen on the portal page. The choice stays open after the 30 s search. Only an address on that list can be chosen.
- **The map for any keyboard** (`bluetoothMidiProfile`): keys on every channel, pitch wheel as bend, modulation wheel, pedal. No other control does anything, so an unknown one cannot touch a loop.
- **The rest is taught in the portal's existing map**, under the keyboard's own name (`bleTaughtName`), so two unknown keyboards do not share what was taught. A known model keeps its profile's name.
- Names from the air are shown as plain ASCII (`plainName`): a broken name could otherwise end the page's connection or a line of the map file.

**What this costs.** 700 bytes of status. The pitch wheel of a keyboard without a profile bends now; before it was the modulation wheel. What was taught under "Bluetooth MIDI (no profile)" must be taught again.

**Evidence.** test/ble-midi (offered once, never taken by itself, chosen after the search, bounded), test/controller-profile (all 128 controllers and programs on 16 channels), test/portal (the list, the choice).

**Rejected.** Connecting to every named device to look for the MIDI service: it would ring and unlock strangers' devices.

## ADR-161 — Loop volume fades over 240 samples, two faders set it, and FORMANT has no hole around its centre (2026-12-23)

**Context.** The engine read `looperN/vol` once a block, so every fader step was a jump in the wave. FORMANT was cut to zero from 60 to 68 of 127 and jumped by 0.12 octave at both edges; a control that turns in steps could not leave that hole.

**Decision.**
- A changed volume runs in a straight line from the volume heard to the new one over 240 samples (5 ms), the length of the stop fade; a change during a fade starts again from what is heard. A loop that makes no sound takes the volume at once. The render paths are untouched: only during a fade a loop is rendered at full volume by itself, multiplied sample by sample and added. At rest that is one comparison a loop and block. A loop that is falling silent anyway keeps the volume it had, so clear all cannot lift a faded loop on its way out. Everyone who writes `looperN/vol` gets this.
- **Two faders** (`ApcGrid::onTouchedLoopVolume`, `onAllLoopsVolume`; SMKSYNTH faders 3 and 4, SMK-dee faders 3 and 2): the loop whose pad was pressed last, and all loops in their balance. They move the volume from where it is by the share of the way left (the knobs' takeover) and end exact; an unseen move of more than 48, a first message and a new connection only set the place.
- **What the fader for all loops does is reversible** (`LoopRide`): each loop follows one line, so back at the same place every loop is as loud as it was. A loop in balance keeps its share. One louder than the rest (a new take over quiet loops) runs from silence at the bottom through where it was when it joined to full at the top. If the rest are below a quarter when it joins, it stays put until they pass a quarter, else brushing a resting fader would silence the only loop heard. **The balance outlives silence** (`LoopBalance`, `src/dsp/loop_balance.h`): it is saved in the performance (`all_loops_volume`, and `fader_line` for each loop), written into the loop journal (format 2) at every change, and kept for the undo of clear all, so loops faded out come back exactly as they were. Only a performance saved by an older version while all its loops were silent has no balance; there all come back full.
- Each controller's fader has its own place, so two keyboards cannot make a volume jump.
- FORMANT is off exactly at the centre and one step beside it, and climbs from zero to the same 1.5 octaves at the ends.

**Sound.** With no volume moving every sample is the same as before. FORMANT away from the centre is up to 0.036 octave less than before, and a dial recorded at 60 to 62 or 66 to 68, off until now, is a slight shift.

**Evidence.** test/loop-volume (steps, both ends exact, samples before and after the fade equal to a loop never touched and to one always at that volume, at blocks of 32 to 512), tools/efficiency/loops-bench-ab.sh against ca66e9d5, the instruction budget, the parity against dsp/loop.dsp without the 240 samples of its one volume change, test/play-grid.

**Rejected.** Smoothing every sample always (it costs when nothing moves). Fading inside each render path (1.9 % more instructions at rest). A one-pole filter (it never arrives).

## ADR-162 — No secret is shipped: each device makes its own remote token and SSH host key (2026-12-23, amends ADR-113 and ADR-117)

**Context.** `config/aloop.conf` held the remote token in a public repository, so every MC-420 had the same published one. On the ticker AP, which is open, it let anyone play and erase through `tcp/9401`. The Orange Pi image also held an SSH host key made at build time, the same on every card written from it.

**Decision.**
- The portal makes the token (16 bytes from `getrandom`) when there is none, keeps it as `aloop-portal/remote-token` on the boot card and hands it to aloop in `/run/aloop/remote-token`, both mode 600. aloop reads that file at each use, so a new token counts at once and the audio path waits for nothing. When the portal restarts, the token in use wins over the one on the card, so a replaced token does not come back; the page says so when the card could not be written. Until it exists, everybody who needs a token is refused.
- The Access page shows it to paired browsers and makes a new one (`access.token.new`). A connection already open stays open.
- A `token =` line in `aloop.conf` is the owner's and wins; empty switches it off. The published value is known by its SHA-256 and counts as no line. The repository's history keeps the old value: it opens nothing on this version.
- No image holds an SSH host key; sshd makes one at boot. `image/validate-image.sh` fails on a shipped token or host key.
- The lab reads the token from the device over SSH (`tools/pi-lane/device-token.js`).

**Left open.** The root password: decided in ADR-177. The ticker AP is open on purpose, so whoever listens to it can read what the portal sends, the token included.

**Evidence.** test/portal/protocol.mjs (made once, kept over a restart, mode 600, replaced by the button, the owner's left alone, never in a log), test/inject-gate, test/remote-midi (a replaced token stops at once, an empty one opens nothing).

## ADR-163 — A lost keyboard never touches a recording (2026-12-23, extends ADR-159)

**Context.** The player must not lose a take when Bluetooth goes.

**Decision.**
- A lost link releases what was held as an abandoned gesture and tells the engine nothing. This holds for every controller, by USB and Bluetooth.
- On the original SMK-dee the mode outlives ten seconds; after that the pad of a loop that records still finishes it, and no other pad does anything until the mode is proven. In its synth mode it sends no pad notes, so that pad cannot be a drum.
- On SMK-dee bank B's page also turns with a lone tap on SHIFT (up to 350 ms, no other pad between). Fader 4 changes the page only when it crosses into another third.

**Evidence.** test/play-grid (a recording outlives the keyboard, pad held or not, finished by the same pad or another controller), test/controller-profile (absences of 2 s, 10 s and 10 min).

## ADR-164 — Replaced by ADR-172 (the first form of the keyboard's screen, 2026-12-23)

## ADR-165 — One press, fixed dials, holds instead of pages (2026-12-23, changes ADR-159)

**Context.** The player wants hardware directness: what plays is there at once, controls keep their place, nothing waits to be picked up, a held button lends the knobs its controls, and there is an easy way back.

**Decision.**
- The keys of every recognised controller play the synth without switching it on, unless the key has a sample, LIVE or MULTI KEY is on or a drum is being recorded. The wheels follow the last key. A plain MIDI interface is the exception: what comes through it may be a sequencer.
- On SMK-dee knobs 1 to 8 are always DUB's own eight, place for place: REVERB, DELAY, DLY TIME, HIGHPASS, RESONANCE, LOWPASS, PITCH, FORMANT (`played_dials.h`). The second knob bank is the chosen station, by default the synth.
- No pick-up on any controller. Turns are relative and go on from the sound. Faders and pots scale the way that is left, so the first step acts and both ends are reached; the first message after connecting is only a place.
- A held loop pad lends all knobs to its level. Turning takes the press back and cancels the erase. A held page does the same for its dials.
- CLEAR ALL, where releases may be lost: a tap up to 350 ms is undo; held, a touched control goes to its base and nothing is cleared. One gesture is one undo.

**Rejected.** Loop length by hold and turn on the MC-420: it is for the keyboard's own patterns.

**Evidence.** test/play-grid, test/controller-profile. Not yet played.

## ADR-166 — DUB, BUILD and CLOUD: three stations with one filter (2026-12-23)
- **Status:** accepted (2026-12-23, owner: each station must make sense, carte blanche for the two beside DUB; all three share DUB's filter dials).
- **What makes a station.** One job. All eight dials serve it, their ends are clean, every move is heard at once, and the held layer is the same job in finer detail. DUB throws echoes and space around what comes in. BUILD makes tension and release over everything that plays, on the finished mix. CLOUD keeps the last 2.7 seconds in the air, under or between the loops when they stop.
- **One filter.** Dials 4, 5 and 6 are HIGHPASS, RESONANCE and LOWPASS on all three. They are the same parameters, not copies, so going to another station changes nothing in the filter and its moves have one lane in the pattern. It works on the live path and the cloud, and on the loops while SHIFT is held.
- **Places.** REVERB is dial 1 and TIME dial 3 on every station. A held pad refines the dial in the same place where there is something to refine. DRIVE and SCATTER are set once and left, so they are on the holds. The filter's slope is dial 8 of DUB's second layer, the sampler's envelopes are SHIFT and BUILD, the synth is SHIFT and CLOUD, sidechain loops are chosen with BUILD held.
- **Getting back.** The pads act as they are let go, because pressing them lends the held layer. A tap on the selected station drops it to clean and the next tap brings it back.
- **Sound.** GATE and PUMP run on the beat grid, DRIVE keeps the loudness. KEYS goes through the grain sets from Glass over Cloud and Chop to Shatter; at 0 the keys play normally.
- **Patterns.** A saved pattern keeps station dials in file banks 10 and 11; points in the older banks are not replayed.
- **Loop lengths** are not touched by any station (owner).
- **Big moves.** Note 109 held lends the strongest dials of BUILD and CLOUD at once; tapped it drops both and brings both back, without touching the filter. It is meant for one button of a keyboard that does not visit the stations.
- **Measured.** At rest and after a drop the output is identical to the dry mix. No added latency. The cost is in docs/EFFICIENCY-BASELINE.md.

## ADR-167 — The synth opens fifty dials by number and carries 32 sounds (2026-12-23, extends ADR-046)
- **Status:** accepted (2026-12-23, owner: the keyboard should allow in-depth patching of the synth on board).
- **One model.** `synthpatch::Patch` holds every dial, the chosen sound and the text of each value on the control side; the sixteen dials of ADR-046 are sixteen of its fifty. A move travels to the rendering thread as one event, so nothing is read back from the engine and a build without Surge has the same model.
- **Numbers, not pages.** A dial's number never changes and new ones go on the end. A keyboard that lost its link or was restarted cannot be on a wrong page.
- **START stays the sound it was.** It is the first sound after switching on. At equal settings the engines without a random part are bit-identical to the synth before; the parts that were muted stay muted until their dial leaves its middle or zero.
- **WIDTH is after the voices.** Six copies of the finished sound, each a few cents off through a short delay that glides, instead of more oscillators for each note: it works for all sixteen engines, costs the same for one note and for eight, and the dry sound keeps its place in time. The path to the loops is mono, so nothing is spread left and right and the motion has no pan.
- **BITE is a multiplication.** Frequency modulation of the Twist oscillator renders one sample at a time and took 2.1 to 3.6 times the synth's time on a desktop; the product of the two oscillators needs only the second one, and INTERVAL then tunes the metal in it.
- **ATTACK to RELEASE move both envelopes** by the same distance, so a filter that closes faster than the loudness still does. The filter's own four move it alone.
- **On the beat.** SPEED and DLY TIME are lengths of the running tempo and follow it. Their first step is what the synth had: a free rate and 250 ms.
- **Smooth.** While notes sound a dial glides to its value in about 40 ms, block by block, and a part that comes in or goes out fades over about 13 ms. With no note sounding it is there at once, so the first note never slides in.
- **Cost.** Everything up at once takes about 2.2 times the plain synth on a desktop; the counted instructions are `surge/patched` in the budget. The voice governor of ADR-046 still watches over it.

## ADR-168 — The KO starts with the first loop, at the press (2026-12-23, changes ADR-091)

**Context.** Owner: "would be nice if it didn't play the KO2 every time it starts, but only when the first loop starts playing". Until now every clock receiver got a Start on the first bar after power-on, and again after each clear with undo, because the returning loops re-based the Link beat.

**Decision.**
- **Power-on:** every receiver has the clock and gets neither Start nor Stop.
- **First loop:** one Start, sent with the press that ends the take, whatever the loop's length. Owner: waiting for the loop's next top is about 8 s of silence with a four-bar loop. The KO's first hit is therefore late by its own delay (about 24 ms); the clock then runs a little ahead, at 0.96 of the usual interval for one beat, and from the second beat the KO sounds on the grid. The Start does not wait for the control thread: the audio thread that closes the take leaves the new grid for the clock thread and wakes it (`LinkBridge::clockRead`, `MidiClock::wakeFd`), and the control thread tells Link afterwards. Before, two of nine Starts on the Pi left 8.7 and 12.5 ms late, the others within 1.1 ms. A grid seen up to 40 ms late still starts the KO at once; beyond that it waits for the next bar.
- **A receiver plugged in while loops play** starts on the next bar, on the top only when the loop is a bar or shorter.
- **The KO's lead** is 24 ms without any setting, because an EP-40 sounds that much after its pulse (archive#ko-clock-lead-pi4-2026-12-22). `midi_clock_lead_us` replaces it for every output.
- **Further loops, undo, returning loops, a keyboard that reconnects:** nothing is sent. A grid that returns at the same tempo and the same place in the loop moves the count, not the receiver.
- **Clearing the last loop leaves the KO playing.** On stage a clear is mostly the way into the next part, and the drums carry it; a wrong clear is undone within seconds and must not leave a hole; and the start/stop pad is there for a real end. The next first loop has its own tempo and top, so it takes the KO along with Stop and Start at its press.
- **Play pressed on the device** is heard on its own MIDI output (Start or Continue more than 250 ms after ours): the first loop then sends no Start and no Stop. A device that does not report its play button gets the Start.
- **The start/stop pad (87)** stops what plays and starts on the next bar what does not, with or without loops. After a stop by hand no loop starts it.

**Rejected.** Two other ways, compared on the Pi with an EP-40 (archive#ko-start-three-ways-pi4-2026-12-23): four pulses at two thirds of the interval, whose second kick was as close (within 0.8 ms against 2.0 ms, inside the scatter of the settled kicks) and is the bigger jolt; and joining on the next beat by Song Position and Continue, which was as close (within 2.1 ms), starts a beat later, and could not be shown to be followed, because the pattern had the same kick on every beat. Planning the Start for the loop's next top: exact, but silent for the whole loop. Predicting the end of the first take: its length is free until the press.

**Evidence.** `test/ko-start` reads the bytes that the real clock thread writes; `test/clock-follower` runs loops of 3 to 64 beats with and without a lead, clear, undo and a new set. `tools/ko-sync/jam-report.py` fails a jam in which a Start comes before a loop. Heard on an EP-40 on the Pi 4 (archive#ko-start-three-ways-pi4-2026-12-23); whether an EP-40 reports its play button is open.

## ADR-169 — One part smooths every jump (2026-12-23)
- **Status:** accepted (2026-12-23, owner: a fix made for one setup that others need is made general).
- **One part.** `JumpSmoother` came from BUILD's beat roll. At a jump it keeps the distance between the last sample heard and the new one and lets it go over 240 samples. Nothing is delayed: the new sound is there from its first sample. The beat roll, microrepeat, the live pitch bend and the high-pass share it.
- **Microrepeat** is smoothed at each repeat, at a new length and when it is let go. A length longer than what was taken takes a new piece instead of playing what was left in the memory from before.
- **The high-pass** moves to a new position over about 6 ms, as the low-pass already did.
- **The pitch bend** splices only inside the history it was given. It used to guess a period of 600 samples at its start and could jump to sound from the previous bend.
- **Frozen live grains** keep their full length across the end of their memory; they were cut short there.
- **After any restart of the sound card's stream** — an underrun of an output-only card, a change of card, a stalled card — the sound fades in, as it did only after a dropout on a card with an input.
- **The USB recording** has the same soft knee as the outputs, so a loud set no longer clips in the file only.

## ADR-170 — A take that reaches the longest loop closes itself (2026-12-23)

**Context.** On the Pi a first take was stopped after 70 s. The grid asked the engine for a loop of 2,880,000 samples, and the engine's last write position is 2,879,999, so the take never ended: the pad showed a playing loop, nothing sounded, and the status went on showing the length of an earlier, erased loop. The same happened to a later take whose length on the grid came to a minute or more.

**Decision.** The longest loop is the buffer less the 244 samples of the seam: 59.995 s at 48 kHz. A take that reaches it ends there as if its pad had been pressed, and plays. A first loop keeps all of it. A later loop takes the longest length of its own grid that fits. `LooperDesk` never passes on a longer target.

**Rejected.** Recording on in silence and keeping only the first minute: the player hears nothing of what was lost, and the tempo comes from a length nobody played. A longer buffer: possible, the pool has room, but it changes the reference DSP and the crash journal.

**Consequence.** A pad pressed after the take has closed itself stops the loop, as on any playing loop. The next press brings it back in place.

**Evidence.** test/long-take drives the real grid, desk and engine; tools/loop-quantization-sim/longest-take.js. Not yet played on a Pi.

## ADR-171 — A special case is chosen by the trait that caused it; a board without a boot card keeps its setup on the USB drive (2026-12-23)

**Decision.** `docs/SPECIAL-CASES.md` lists what is written for one device and why. Where the cause can occur elsewhere, the choice goes by what a device can do or how it behaves; a name stays only for a fault, or a wish, that is that device's alone.

- Without a boot card, the page's settings, learned controls and layouts go to `aloop-performances/.portal-<serial number>/` on the USB drive, as the Bluetooth pairings already did (ADR-152). A board reads only its own folder.
- Paired browsers, the remote token and any setting that holds a secret are neither written to the drive nor read from it (user decision): a drive gets lent and lost. Such a board makes a new token at each power-on and pairs browsers again. `access.conf` and `remote-token` left there by the first version are deleted when a drive is mounted. With a boot card both stay on the card. A change made before the drive came wins over the drive.
- The boot medium is `mmcblk0p1`, `mmcblk1p1` or `sda1`, in that order, else any other SD card, USB disk or NVMe disk under `/media` that holds an MC-420 image. The portal, the pairings, `audio-setup.sh` and the crash records all use this.

**Limit.** The sound does not wait for the USB drive, so on such a board a setting that needs the sound started again is in `/etc/aloop.conf` a moment too late: the page shows it as waiting for "restart the sound". Nothing restarts the sound by itself.

**Evidence.** `test/base-state` and `test/audio-setup-script`: boards with a card behave as before. Not yet tried on a netbooted Pi or an NVMe disk.

## ADR-172 — The SMK-37 with our firmware is one instrument with the MC-420 (2026-12-23, replaces ADR-157 and ADR-164)

**Context.** The SMK-37 gets a firmware of our own (AnEntrypoint/smk37-instrument) that must feel the same alone and with the MC-420. docs/SMK-37.md is the card, docs/SMK37-LINK.md the bytes.

**Decision.**
- A keyboard is ours by its HELLO, not by its name, and there is one form of the link. Nothing is negotiated.
- Every control sends one number with one meaning (`keyboard_map.h`); a number without a meaning does nothing. What a gesture means is the keyboard's business, what a number does is ours. Loop pads and releases count on both sides of BT.
- Facts, not pictures: the MC-420 tells states, places and values, and the keyboard colours, draws and counts on with its own clock. Loops that just play need no message. A loop's level is not sent at all: its outline is, once, and the keyboard multiplies.
- States go first, and at most every second connection event carries a frame, so nothing on the screen delays a note. A dial is told when its turn rests.
- The keyboard passes our time on from BEAT, steered by the earliest of sixteen messages, instead of forwarding clock pulses that the radio delays.
- The keyboard's tempo counts only while its patterns play and we have nothing yet. A keyboard that restarts gets the whole state and changes nothing here. Nothing in the link asks it to store anything.
- What a loop holds comes from the notes and the input level during its take. A loop loaded from a performance says "not known".

**Evidence.** test/keyboard-link counts messages, bytes and times and fails when they grow; test/play-grid plays the map against the real grid. Air time is calculated, not measured on a radio. No keyboard has this firmware yet.

## ADR-173 — DUB's delay and reverb are part of the engine and never stop dead (2026-12-23)

**Decision.** `aloop::DubSpace` (`src/dsp/dub_space.h`) is the delay and the reverb of DUB; the engine loads no bundle for them. Same equations, same dial ranges. What is new:

- Amounts move over 5 ms, so turning DELAY or REVERB to 0 or up from 0 has no click.
- The delay hears the input even at 0. DELAY turned up just after a sound still echoes it, and an echo from an earlier passage never comes back.
- TIME that moved while the delay was at 0 is already there when it opens; moved while it sounds, it glides as a tape does.
- `throw/delay` and `throw/reverb` (0 to 1) feed a second delay and a second reverb only while they are up. After the release those ring out, over `throw/tail` and darker with `throw/tone`, while the dials stay where they are. `punch/freeze` above 0.5 holds the last TIME of the input for as long as it is held.

**Contract for the control side.** The five names are read when they are bound at start; all rest at 0. They are not bound to a control yet.

**Measured** (`test/dub-space`). Against the shipped equations at 24 dial settings: at most -80 dB apart. At rest the output is the input bit for bit. No added latency.

## ADR-174 — One level for the drums played live (2026-12-23)

**Decision.** `drums/level` (0 to 1, linear like a loop's volume) scales every drum voice of the sampler, from the keys or from a pattern, before the take is recorded. Loops already recorded and a sample played on the keys are untouched. A change runs in a straight line over 240 samples (`src/dsp/level_line.h`), as loop volumes do. Unbound it counts as 1; whoever binds it binds it at 1, which is the state at power-on.

**Measured** (`test/sample-path`): at 1 the render is the same bit for bit; at rest one comparison a block.

## ADR-175 — The mix functions the keyboard holds: one filter, low cut, sweep, tape stop, phaser or flanger, and four more dials for the echo and the reverb (2026-12-23)

**Decision.** `src/dsp/mix_controls.h` holds one table with the name, the place and the resting value of every mix function; the engine looks each name up at the start, and a name nobody binds stays at rest.

- `mix/filter` (rests at 0.5) is the one filter over everything: back a low-pass down to 150 Hz, forward a high-pass up to 2.5 kHz, 24 dB per octave, mild fixed resonance. It works on the finished mix after BUILD, so it is never recorded into a loop.
- `punch/lowcut` (200 Hz), `punch/sweep` (a high-pass that rises to 6 kHz in one bar) and `punch/tapestop` (stands still after one beat) act on the finished mix while they are held (above 0.5).
- `fx/swirl` (rests at 0.5) is a phaser backward and a flanger forward on the sound in hand; `fx/modrate` sets its round from 8 bars to 1/16.
- `fx/tail`, `fx/feedback` and `fx/tone` rest at 0.5 and `fx/warble` at 0. FEEDBACK reaches 110 %; from the middle of the dial on the loop limits itself and leaves out what lies below 25 Hz, or the smallest offset would grow with every repeat until only the offset is left. `test/runaway` holds 110 % for five minutes at 60 to 200 bpm and at TIME from end to end, with SHIMMER, SCATTER, tape stop and a held throw on top, and for half an hour in two of the cases. TAIL scales the reverb time by up to eight either way.
- `punch/cut` (`source_cut.h`) silences the loops and everything played live while it is held; only the echo and the reverb ring on, because the cut sits before them. Loops and a running take go on underneath. A take records the sound without the cut, except the echo of what was cut: the post stage puts what the cut took out through the same gate and LFO beside the rest (`PostStage::shapeBesideTheMain`), and the two add up to the take without a cut.
- A throw leaves out what lies below 180 Hz, so kick and bass stay dry. DELAY and REVERB are sends: turned to 0 they take nothing new and what sounds rings out.

SPREAD has no function: the output is mono.

**Measured** (`test/mix-punch`, `test/dub-space`). At rest the output is the input bit for bit. No added latency. With DELAY up and the new dials at rest the sound equals the version before within -138 dBFS, except DELAY full with TIME at 0, where the loop stands at its limiter at the same level in both. No click at a press, a release or a change of side.

## ADR-176 — From the top: every loop at its beginning on the next beat (2026-12-23)

**Decision.** A press raises `cmd/from_top`. In the block that holds the next beat (`from_the_top.h`, `LoopEngine::startEveryLoopAtTheTop`) every loop, muted ones too, gets the place that puts its beginning exactly on that beat; the end of its last lap leads into it as at every lap, and the shared jump smoothing covers the seam. A running take goes on, keeps its length and plays from its own beginning. A second press while one waits is the same press. Only a count that goes up by one is a press: a count that is reset, or put back after a reset, is not.

- Alone, the bar and the phrase start at that beat too, and Link's timeline with them. The tempo stays.
- With a Link peer, or while a KO or another device plays to our clock, only our loops move. A bar that somebody else plays to is never pulled away.

A take that is brought back by undo afterwards returns to the place it had against the bar, not to its beginning.

**Measured** (`test/from-the-top`): positions right to a hundredth of a sample, also three laps later.

## ADR-177 — Every MC-420 comes with the password mc420, and its Access page changes it (2026-12-23, amends ADR-117 and ADR-162)

**Context.** The root password was one published hash whose password only the lab knew. The owner wants a known default, mc420, that each player can replace.

**Decision.**
- One password: the line of root in `/etc/shadow`. The Access page checks the current password against it and replaces it; SSH over the cable reads the same line. The image ships the hash of mc420 (`kPublishedRootHash` in `src/storage/device_password.h`), and `image/validate-image.sh` fails on any other.
- The page needs a paired browser and the current password, and shows a notice while the default is in use. Nothing is blocked by it. A new password has at least 8 characters.
- The hash is SHA-512 crypt with 200,000 rounds and a random salt, computed at nice 10 on core 0. The boot card keeps it as `aloop-portal/password`, written once per change (new file, sync, rename); `aloop-portal restore` puts it into `/etc/shadow` before sshd starts, so it outlives restarts and updates that leave that folder on the card; a card written anew as a raw image starts with mc420. Half a file counts as none.
- A device without a boot card has no safe place, because the USB drive never holds a secret (ADR-171): the change lasts until it is switched off, and the page says so.
- The Wi-Fi is open and the page is plain http, so the passwords travel sealed: an X25519 exchange per change, bound to the browser's pairing token. Somebody who only listens learns nothing. The sealing does not cover somebody who actively puts a device between the phone and the MC-420: they can change the page itself on its way, and nothing over plain http prevents that. A change over the cable avoids it; the page and docs/REMOTE-CONTROL.md say so.
- A wrong guess costs 1 s, then 2, 4 and so on up to 300 s, for all browsers together. One is checked at a time.
- "Forgot it" sets mc420 again after a press on the blinking pad, or three keys, on a controller at the device. Presses from the page, `tcp/9401` and `udp/4446` do not count for this, though they still approve a pairing. Without a controller: delete `aloop-portal/password` from the card. Loops, saved sets and settings are not touched.
- While a take is recorded the change is refused, not queued.

**Nothing opens wider than before.** The old password was unknown to outsiders, so two gaps that did not matter are closed: `wifi_control_ports = open` now opens only `udp/4446`, SSH stays shut on `wlan0`; and sshd listens on IPv4 only, because its own refusal of the Wi-Fi subnet knows no IPv6 address. The remote token is still what `tcp/9401` asks for over Wi-Fi.

**Consequence.** Whoever can plug in a cable is root on a device that still has the default. Change it. The lab tools try their password file first and mc420 second (`tools/pi-window/pi-password.js`).

**Evidence.** test/portal/password.cpp (hashes made by OpenSSL, RFC 7748), test/portal/protocol.mjs (right, wrong and too many guesses, a take, a full card, every kind of power cut, restart, new image, reset by hand only, no boot card, nothing in logs or on the drive), test/stage-firewall. On a device: docs/PENDING_VALIDATION.md.

## ADR-178 — Switching off is an event every thread wakes for, and the KO hears Stop first (2026-12-23)

**Context.** SIGTERM and SIGINT ran a handler on whichever thread took them, and the threads found out from a flag after their next sleep: up to 500 ms for the watchdog, 100 ms for the screens. The KO got clock on through all of it, because the clock stopped second to last. Two runs of the same session ended 40 ms apart, with a recording on the USB drive of another length, and a restart asked over the network never told the KO at all.

**Decision.** `src/control/stop_signals.h` blocks both signals before the first thread starts and reads them from a descriptor in the control loop, so a stop comes in turn like any other event. The clock says Stop and ends first, also before a restart. The watchdog and the screens wait for a wake-up instead of a time. The two threads the rig's virtual clock starts before `main` leave both signals alone.

**Consequence.** A new thread that waits has to wait on something `main` can wake. Without `signalfd` in the kernel the handler still sets the flag.

**Evidence.** `test/stop-signals`, `test/hardware-watchdog`; the sound ledger renders the same session twice and compares the clock's last bytes and the length of what was saved. Rendered at 80d63dfc and at ceb706ca, Start, Stop and position fall on the same samples and the tempo is the same, 956.391674 samples a clock.

## ADR-179 — A loop's level is not shown as the brightness of its pad; it stays on SHIFT (2026-12-23, confirms ADR-136)

**Context.** The control map (section 12, item 12) kept one idea open: playing loop pads that show their level in four steps of brightness, only on grids with real brightness, and only if a measurement on the Pi found no later press, no more than 20 light frames a second and no heat worth naming.

**Decision.** Closed: not built, not measured, no switch for it. A playing loop stays steady green, and the level colours show while SHIFT is held.

**Why.**
- Lights that follow the level change for as long as anything plays. That is the wake-ups and LED traffic ADR-136 removed for battery and heat.
- A grid without real brightness, such as the APC Key 25 mk1, could not show it, so the same pad would mean different things on different grids.
- The level is one hold away on SHIFT.
- A measurement would first need the feature in an image, then time on the Pi, for a display that adds nothing to playing.

**Not measured.** The cost is reasoned from ADR-136, not taken from a device.

**The SMK-420 is no precedent.** It shows levels because it works them out itself from a loop's outline, place and volume, without messages while the loop plays (docs/SMK37-LINK.md).

**Revisit if:** the owner asks for it.

## ADR-180 — DUB's PITCH is a real dial: an octave each way, untouched in the middle (2026-12-24)

**Context.** Dial 7 of DUB was meant as a static pitch that the live bend adds to (6ebcc05e), and its zone goes from -12 to 12 semitones. The dial was connected without a scale, so it gave 0 to 1 semitone, and the pitch stage ran only while the wheel was bent. In practice the dial did nothing, and the SMK-420 showed -12 for a dial at rest.

**Decision.**
- The dial goes through whole semitones from -12 to 12 like CLOUD's PITCH, with its rest in the middle. The middle is about five steps of a 127-step knob wide.
- `fx/pitch` holds the semitones, 0 for untouched. Power-on and back to base therefore keep 0 there; only the dial's place has changed.
- The pitch stage runs while the dial is off the middle or the wheel is bent, and not otherwise. The sound at rest is untouched to the last bit and has no added delay.
- The dial's steps glide (`src/dsp/pitch_dial.h`, 6 ms, an octave within 50 ms), also into and out of the middle. Only the dial's part glides: the wheel on its own does what it did. Dial and wheel add up to two octaves each way; the stage holds pitch and level there.
- Performances never stored this dial. Patterns can hold moves of it: moves from before are dropped on reading, because they were not heard, and new ones are written under a lane of their own (`kDubPitchFileLane`), which an older version reads and ignores.

**Alternatives rejected.** Turning old moves into the middle: the dial would then jump back to the middle in every lap of an old pattern. Keeping the dial's place in `fx/pitch`: 0 would then mean an octave down, and every reader would need to know the middle.

**Evidence.** `test/play-grid` (ends, whole semitones, the middle, old and new patterns), `test/pre-stage-seams/pitch-dial.cpp` (rest to the last bit, pitch, no click while it turns), `pre/turning` in `tools/efficiency/budget.json`. By ear: not yet.

## ADR-181 — The page is a mirror of the controller, and a hold fills it (2026-12-24)

**Context.** The page had blocks of its own and names of its own. A player who held LIVE on the controller saw nothing of it on the phone.

**Decision.**
- The page draws the controller that was played last, with its real layout, its lights, what is pressed, and the hold buttons in their colours. With a controller plugged in this picture is there only while something is held, when pads and dials mean something else. At rest the loops have the place, because the names are printed on the instrument; a button whose print is missing or says something else shows its word when it is touched. Without a controller the picture stays, since the page is then the only way to the holds. The layout is `web/panels.json`, written by `controller-site --panels` from the same tables as `docs/controllers/`; the holds in it come from `src/control/hold_table.h`. A check compares the file with the tables, so no name or place is written twice.
- While something is held, its eight dials take the screen as pictures, in the places where they lie on that controller. Eight in one row fold into two rows of four on a narrow phone. The loops stay beside it only on a wide screen. On release they are back at once.
- A dial grows when a hand turns it. The control thread counts hand turns, so a repeating move that plays never looks like a hand.
- What returns shows its resting place dashed. In a held loop a repeating move is its curve over the loop's length with the running place, 32 points for each dial. The dial moved last has the curve; a flat setting is a straight line. What acts on everything has none, and neither has a loop's send, which follows the hand; `panels.json` marks those from `isASend`.
- The moved dial takes the full width, with the loop's curve under it, and shrinks back 0.9 s after the hand rests.
- The pictures are those of the SMK-420: its `instrument/screen/signs.h` compiled unchanged to WebAssembly by `web/signs/build.sh`, from the commit in `web/signs/signs.from`. The page's security policy therefore allows WebAssembly (`wasm-unsafe-eval`) and still no script from text.
- While LIVE or DRUM is held and sounds or kits are on offer, the stage shows them under the dials as the pads they lie on, each with the picture of its character from the same sheet; the title is the chosen one's name. Names and characters are `web/shelf.json`, written by `web/shelf/build.mjs` from the SMK-420's list, passed ones only.
- The frame grows from 482 to 800 bytes. Only changed bytes are sent, and only while a page is open.
- SHIFT held is a door, not a hold: the loops stay, the picture of the instrument comes back, and in it only what SHIFT opens at that moment is lit, each with its sign (`SHIFT_JOBS` in `web/src/catalog.js`). A take that comes back has the arrow of undo on its pad. On a phone held wide the instrument has the whole room. A touch says the word large, on a lit arrangement button the saved performance's name; a turned dial says what it is, with its value behind the word.
- Too loud is a red frame around the whole page, on every view and over a hold, without a word. It follows `masterWouldClipSamples`, which misses no block between two frames, and stays half a second like the message of the SMK-420.

**Alternatives rejected.** Names under the dials: the picture has to say it, and only semitones stay as a number. A layout written by hand for the page: it would drift from the tables. The pictures ported to JavaScript: every change of the sheet would have to be made twice.

**Evidence.** `test/portal/mirror.mjs` (each step changes its picture, no two kinds look alike, every hold and dial is reached from rest on the layouts, nothing covers anything), `test/portal/protocol.mjs` (hold, resting place, hand turns). In a browser at phone, tablet and laptop size against the simulator; not yet on a device.

## ADR-182 — Eight volume effects on each loop and on the live input, in place of the one gate (2026-12-24)

**Decision.** PUMP, GATE, OFFBEAT, GALLOP, TREMOLO, SHORTEN, SWELL and DROPS, each with one amount, act as a gain on the loop's playback, per loop, and separately on the live input. They multiply, none ever raises the level. Each amount and beat gives one level (`src/dsp/volume_shapes.h`), and the SMK-420 is to play the same set. The gate modes that lay over everything are gone; a performance saved with one maps by `nearestToOldGate`.

- **Place.** The beat is the song's beat at the loop's own place, so a pattern stays on its material through stop, start, from the top, half and double speed. A loop without a grid counts its own length as four beats.
- **A take under live effects** is recorded dry; the loop gets the amounts and plays them at the same beats, so its first pass is what was heard. Effects on input 1 or 2 alone act before the record tap and are recorded as played.
- **A loop resampled into another** is recorded as it sounds, once: the resample tap lies after the effects.
- **Edges** are 3 ms, rounded, and over exactly on the grid, so a note on the beat starts at full level. Nothing is delayed.
- **Clearing.** An erased loop fades with its effect as it stood; the next take starts without.
- **The first take of an empty song** starts the live beat at its own first sample.

**Why these shapes.** PUMP holds down before it rises: the kick needs the room, a dip that rises at once only softens it. OFFBEAT takes the whole first eighth and GALLOP only the first sixteenth, with accents that grow toward the beat: the two were the same up to the middle of the dial. SHORTEN dies away like a struck string instead of holding and falling. DROPS never takes sixteenths 0, 6 and 10, so full is still a rhythm (dub techno's off-beat stabs live there), and its order is one bar long, so a one-bar loop has all of it. TREMOLO rests longer on half, quarter, eighth and sixteenth than between them.

**Cost.** A loop without them costs about seven instructions a block (146 for twenty loops, x86, callgrind). The level is worked out about every 16 samples, at places tied to the beat, with straight lines between; budget scenes `loops/shaped` (twenty loops, all eight standing) and `loops/shaping` (all 160 amounts moving).

**Rejected.** The gain worked out on the block's grid: live and loop then differ by up to -22 dB. Following the dial once a block: the whole step falls into the first 16 samples and clicks. A pattern counted from the loop's first sample: a loop that starts off the bar would pump beside the beat.

**Evidence.** `test/volume-effects`: untouched to the last bit at rest; live against the loop's first pass -95 dB or better for each effect, all eight, a take between beats and one over the phrase's end; no step steeper than an edge while dials jump, at the seam, at half and double speed, stop and start. Not yet played on a device.

## ADR-183 — AUTOMATION: volume effects held onto loops, tapped onto the live input (2026-12-24)

**Context.** Pad 7 chose one of four gate shapes, by a layer on the metronome pads, and the shape cut everything at once. The user wants it in the hand: hold it, hold a loop, turn.

**Decision.** AUTOMATION held and then loop or input pads held: the eight dials are volume effects on exactly those. Tapped: on the live input, until the next tap. A turn repeats over the loop's own length, with SHIFT it sets the whole loop.

- **The switch acts on release.** On the press nobody can tell a tap from a hold, and the live input would jump at every hold. A tap is under 0.6 s with nothing used in between.
- **A meant pad stays meant until its own release.** So the order of letting go never mutes a loop.
- **Moves are kept in beats of the loop, 48 places each, and read at the loop's own read position.** Stop, start, from the top, half and double speed need no case of their own.
- **A take under live effects** keeps a list of what the dials did against its own write position. At its end the list is folded over the final length into the loop's own moves. The recorded sound has no effect in it.
- **A dial move of one hand is one undo step** for all loops it reached.
- **An erased loop's amounts go to rest only after the erase is on its way,** so the engine can fade the loop as it stood.
- **The radio gestures (Wi-Fi, pairing) moved to SHIFT and pad 7,** because a loop pad under AUTOMATION is easily held for more than a second.

**Rejected.** Catching only turns longer than a bar: a short turn is also meant. Resampling the effect into the loop: it could not be taken off again.

**Limits.** A saved performance does not carry the effects. An effect held on one input alone is not passed on to a take, because a take holds both inputs.

**Evidence.** `test/automation` through the real grid: both orders of letting go, tap and hold, several pads, input, empty and recording pads, repeat after stop, from the top and at half speed, takes, erase, CLEAR ALL, back to base, their undo, a lost controller. Not yet played on a device.

## ADR-184 — What a hand does to a loop repeats with it, however short (2026-12-24)

**Context.** The user's key feature: a manipulation of a loop repeats over the loop's length, like the fader of the KO, and only the global effects and sends do not. Until now a turn had to last a bar, it repeated over the phrase and not over its loop, the global dials were caught too, and a loop's level never was.

**Decision.** One mechanism, `LoopMoves`, for the volume effects, a loop's own eight values and the synth's sixteen dials. It writes into places of the loop, read at the loop's own read position. The synth follows the newest playing loop. The dials of DUB, BUILD and CLOUD are out of it.

- **Flat instead of moving:** SHIFT, or QUANT held. The synth needs a second button because SHIFT is its second layer. QUANT acts on the press as before and is put back when it turns out to be held for this.
- **Level under the fader for all loops:** a move keeps the place of that fader at which it was made, and is scaled by where it stands now. So fading everything to nothing and back leaves the move as it was.
- **A move without its loop:** when a loop is erased, the synth's moves that ran with it stand still at their last value. They come back with the loop.
- **The held pad erases after 2 s instead of 1,** because it is now held to reach for a dial.
- **Storing:** `loops/moves.json` beside the loops, only when there is something. Performances without the file open as before, a damaged one is refused as a whole.

- **Sends:** a loop's DELAY and REVERB stay where the hand leaves them and do not repeat.
- **The synth in the store:** its moves are saved together with the sound they were made on, by the dials' names, so a new dial or another order of the sounds does not break an old file. Without a move the synth is not saved, as before.
- **After a crash:** the same data lies in shared memory beside the pool. A thread of low priority writes it, at most four times a second and only after a change. It is read only when the loops return.

**Rejected.** Raising the level by hand to a stored copy per loop for every fader: the balance of the loops would exist twice. Moves inside the pool's journal: the audio thread writes that one, and its slot is sized for the chunk map.

**Limits.** What was changed in the last quarter of a second before a crash can be missing. The settings of AUTOMATION for the live input are not stored. Seven of a loop's eight values are dark until the sound side reports them (`loopStrip().audioPlays`).

**Evidence.** `test/moves-repeat`, `test/automation`, `test/performance-save`. Not yet played on a device.

## ADR-185 — A loop's own FILTER, DECAY, START, PITCH, DRIVE, DELAY and REVERB (2026-12-24)

**Decision.** `LoopEngine` reads a loop's values from `loop_strip.h` once a block and plays them before the volume effects.

- **START and PITCH** move only where the engine reads (`loop_reader.h`). The loop's own place stays what it was, so moves, the journal and the grid need no case of their own. START is a whole number of sixteenths, so every place is on the beat.
- **PITCH** lets one read head run faster or slower and brings it back to a spot whose waveform is most alike, found between the samples. Two heads sound only while one hands over to the other, 8 ms at most. The reader looks 29 ms ahead for attacks: a head never stands so far ahead that it would play the next one early, never jumps back over one it has played, and lands on each exactly. So every stroke of a drum loop sounds once and on time. At most two searches a block for all loops together; a loop that has to wait runs on a little further.
- **DECAY** finds each hit by its attack, 16 samples at a time, and lets it fall from there. The top of the loop counts as a hit, so a pad without attacks falls once a round. On the grid it would be SHORTEN again.
- **DRIVE** bends the loop before its level, so a quiet loop is driven like a loud one. Its loudness is measured before and after and held; while the dial is turned up it errs towards quieter.
- **FILTER** has the curve of the whole-mix filter.
- **DELAY and REVERB** feed an echo and a room of the loops' own (`loop_space.h`), set by the same time, feedback, tone, warble and tail dials as the live ones. They sit before the stage for all loops, so the common level and filter hold for their tails too.

**Why a second echo and room.** The live one ends up in the take: other loops' echoes would be recorded into the next loop.

**Cost.** At rest a few instructions a loop. The scenes `loops/own` and `loops/own-moving` count twenty loops with all seven; the echo and room are not in them and cost as much as `space/controls` at most, once for all loops.

**Rejected.** Two overlapping grains all the time for PITCH: twice the reading, and a tone that wavers. Splicing PITCH without looking for attacks: strokes came up to 12 ms early or late and some twice. A pan: from the loops to the output the path is mono.

**Limits.** The first stroke after PITCH jumps can be some milliseconds off, because its attack was not yet looked for. PITCH upwards does not take away what then lies above 24 kHz.

**Evidence.** `test/loop-own-sound`. Not yet played on a device, not yet judged by ear.

## ADR-186 — Sixteen kits on the shelf, played straight from memory (2026-12-24)

**Decision.** Beside the five factory kits the boot medium may hold `factory-kits/kit-07` to `kit-22`, named by the number a kit keeps for good. The performance store reads them after the five, one after the other, and offers each on `sound_shelf.h` once it is whole. The audio thread takes the kit that was asked for and makes it the live bank by sharing its audio, with the short fade of an arrangement change. A saved performance names the kit by number and digest and keeps one copy on the drive, as with the factory kits. A folder that is not there leaves its place dark and says nothing.

**Memory.** A kit takes no second copy when it is played. The five kits hold 11.2 MB of the pool.

**Evidence.** `test/performance-save` with two stand-in kits.

## ADR-187 — REPEAT held: CLIMB, DECAY and CHANCE (2026-12-24)

**Decision.** Each repeat after the first take of the slice may be higher, softer or missing (`repeat_turns.h`, in the pre stage's micro repeat). CLIMB raises by up to two semitones a repeat, two octaves at most; the slice keeps its place on the beat and runs through again when it ends early, as in BUILD. DECAY takes up to 6 dB from each repeat. CHANCE leaves out up to three in four, always whole ones. With all three at rest the repeats are the same as before, sample for sample.

**Open.** `speed/glide` and `speed/stop` for HALF and DOUBLE: the loop engine draws every speed above 0.7 back to the grid, so a glide needs a state of its own there.

**Evidence.** `test/pre-stage-seams`. Not yet played on a device, not yet judged by ear.

## ADR-188 — The SMK-420's drum kits are played from code (2026-12-24, amends ADR-186)

**Decision.** The nine passed kits of SMK-420 are synthesised on the instrument; the recorded layered kits are gone. `tools/drum-code/bring.py <commit>` copies the drum synthesis (MIT) from SMK-420 into `src/dsp/coded_drums/` without comments and at 48000 Hz, and writes the nine `factory-kits/kit-NN/kit.json`, whose slots name a kit and a drum instead of a file. The brought files are C and are built as one C unit behind `coded_drum_machine.h`.

**How a pad sounds.** When a kit is read, on the store's thread, each drum is rendered once, struck at 118, into the pad's clip, so keys, grains, previews, saves and record-over work as on any clip. A strike on such a pad calls the code with its strength instead of playing the clip: each hit differs and no sample steps between strengths. A recording on the pad replaces it. The code renders 32 frames at a time, so a strike on a kit that is already sounding waits under 32 frames, 0.7 ms; on a resting kit it does not wait. The code's own chokes apply between its drums, and a sampled strike on a choke key stops a coded drum.

**Level.** As the judged recordings: each kit is scaled so that the loudest 50 ms of its kick at full strength is at -13.9 dBFS. The kick's drive is the one the judged rig sets (2458); reverb and delay sends stay dry.

**Saves.** A slot keeps its kit and drum beside its audio, and the digest of a coded pad is made of those two numbers, not of the samples, so a saved performance still names the factory kit after the synthesis changes.

**Evidence.** `test/coded-kits` and its planted faults. Not heard by anyone and not run on a board.

## ADR-189 — The base state holds no pre-arranged material (2026-12-24, amends ADR-110; specs/queue/mc-420.md item 66)

**Decision.** At power-on the five factory kits are read as sounds only; no arrangement button is filled, no sampler state is applied and no kit is loaded into the keys. Pressing a drum key on an empty sampler no longer takes the first stored state on the arrangement buttons: stored states are called up only by a press on their own button or a saved performance loaded on purpose. The ten arrangement buttons stay dark until the player stores something or calls one up. The pattern, key mode, synth and bank defaults are unchanged: free play with no pattern, synth off, bank Dub.

**Open.** The five factory kits have no control path of their own while the kit shelf is empty; the shelf and the item 56/57 kit choice are where they become reachable as sounds. The full synth patch beyond the sixteen panel dials is reachable only on the linked keyboard's synth channel; the panel itself has sixteen of the fifty dials.

**Evidence.** `test/base-state`: the arrangement buttons are dark, no kit is playing, no pattern is held or playing and the keys are in free play, beside its existing base-state checks.

## ADR-190 — No clap survives in factory kits, saved performances or the portal (2026-12-24, specs/queue/mc-420.md items 56 and 65)

**Decision.** The D#3 clap of edm, psytrance, boombap and percussive is a made second snare (`d8c76922`); lofi D#3 was already a stick snare, and lofi G#4 finger snap became a made wood tick. The resident kit reader leaves pad 3 empty when a kit's slot 3 still names a legacy clap, so an old boot card cannot play one. A saved performance that names a factory kit by an old digest loads the current resident kit when it is ready, and deletes the stale `.factory-kits` copy; on a device with kit folders configured an old digest is refused while the resident kit is not ready instead of loading the drive's old copy; only a store constructed with no kit folders at all falls back to a digest-matched copy. Stale `.factory-kits` entries are pruned when the kits are read and before a performance load. The portal strips legacy clap slots from `kit.json` and `kit.json.factory`, removes the old clap file, hides such a slot if the card is read-only, refuses a sample name containing clap, and leaves old clap files out of kit downloads.

**Evidence.** `test/performance-save`: an old digest uses the resident kit and removes the stale copy, a store with kit folders but no resident kits refuses the old digest, and a legacy clap pad is left empty. `test/portal` protocol: a legacy clap slot disappears from list, kit and factory copy, factory reset does not bring it back, and a sample named clap is refused.

## ADR-191 — Hold gestures reach the dials, curated shelf places stay explicit (2026-12-25, specs/queue/mc-420.md items 57, 66 and 67)

**Decision.** A held dial page lets the lowest sixteen keybed keys turn its eight dials: eight keys raise one dial each, eight lower one dial each. Controller profiles with keys but no knobs therefore reach the FX, sampler and synth dial pages by the same hold gesture. `Patch::has` includes `ToPan`: the motion destination is no longer hidden, but this Surge build has no scene pan parameter, so turning it changes the destination switch and its screen text without an audible pan until the engine grows one. `offerShelfSound(number, synthSound)` accepts only an explicit index into the 64-place MC-420 bank; `offerCanonicalSound(number)` uses `number - kFirstSoundNumber`, so each canonical slot is its own patch and `Patch::baseOf` never wraps. `src/dsp/shelf_sounds.h` is generated by `tools/shelf-bank/build.py` from SMK's canonical passed list and family patch data: passed numbers hold their own canonical placements, unpassed numbers hold a silent EMPTY patch. The production caller reads the canonical passed numbers from `/opt/aloop/web/shelf.json` and offers exactly those; the remaining LIVE pads stay dark until sounds are promoted. Canonical passed kits take precedence on all sixteen DRUM shelf numbers: `PerformanceStore::shelfKit` uses `residentKitOf` only, so kit 7 DRY and kit 11 SWUNG are never shadowed by the five legacy sampled factory kits. Those legacy kits are off-shelf but stay reachable on the instrument by the linked keyboard's kit step (CC 114), with portal kit editing and saved performances as fallback. The 16 SYNTH and SYNTH 2 dials, all station, sampler, FX and big-moves dials are reachable from the panel's eight knobs and held pages; the remaining patch numbers of `src/dsp/synth_patch.h` are reached by the linked keyboard's synth channel and screen (CC 0 to 66), because the APC has eight knobs and thirteen dial pages and adding a patch-page menu before playing would break the one-press rule.

**Evidence.** `test/play-grid`: keys turn the dials of a held page and turn them back. `test/sound-shelf`: a canonical number with no explicit index leaves LIVE dark, and one explicit index lights its place. `test/shelf-bank`: exactly the canonical passed sound and kit numbers are offered, every offer maps to its own patch or shelf place, and the unpassed slots stay dark. `test/coded-kits`: every shelf number with a kit from code holds the kit of its own number, and every other number stays dark. `test/performance-save`: without the drum code no factory kit stands on a shelf place. `test/base-state`: the linked keyboard's kit step loads a legacy factory kit. `test/synth-patch` and `test/play-grid`: TO PAN is a dial with text.

## ADR-192 — How a sound of the SMK-420 becomes a patch of the shelf bank (2026-12-25, specs/queue/mc-420.md item 57)

**Decision.** `tools/shelf-bank/build.py` reads the dial names of `src/dsp/synth_patch.h` and the family data of the SMK-420 checkout and places only what the sound uses. One wave moves the sound, chosen by its deepest motion, and goes to filter, shape, pitch, level, bite or width: with every motion placed at once no wave was left for the one that carries the sound. A motion written in beats takes the nearest step of MOTION SPEED; a free one takes its rate. Glide in seconds becomes Surge's portamento, a mono sound with glide gets TIED GLIDE, and attack, decay, sustain and release are the sound's own. A sound that is nearly a sine plays the FM engine with a small index. The bank holds no START and no neutral sound: a number that has not passed is silent and dark, and `web/shelf/build.mjs` writes the numbers, names and pictures that have. The synth switches on with the sound the grid shows, by recalling its patch as a pad would.

`tools/shelf-bank/level.py` measures the loudest fifth of a second of each sound over a held chord, or a single note for the basses, and writes one gain per sound to `tools/shelf-bank/levels.json`, until every sound stands near -16 dBFS (how it is measured: ADR-194). LEVEL takes the gain first and DRIVE the rest.

**What does not carry over.** The oscillator mix of a sound that is no sine becomes Surge's own WAVES; bend, squelch, vowel, wander, vary, strum, uneven chords, detune, spread and an upward motion's opposite sign have no dial here. TO PAN is still silent (ADR-191). Nobody has judged the bank by ear on the MC-420: the passes were given on the SMK-420.

**Evidence.** `test/synth-patch` (slow lane): 64 sounds, their loudest fifth between -16.3 and -15.7 dBFS, every dial back at its base to 0.1 dB on one timeline, and the synth as switched on equals the sound it names called up. `test/shelf-bank`: 64 sound and 13 kit offers.

## ADR-193 — A loop that runs at its own speed comes back where it would be (2026-12-25)

**Decision.** A kept take carries how far the first loop had run and its phase. When every loop is away there is no first loop to count turns, so a restore works them out from the time that passed, and the engine takes the returning phase as its own instead of reading a jump in it as a turn. A take of a length that is not a whole number of samples is awaited to the float the engine was given, not to the double it was rounded from: eleven beats of an eleven-beat loop came to one sample more than the loop, and the pad kept blinking until the grid gave up twelve seconds later.

**Evidence.** Three sessions in `test/random-player/cases`, each red before the change; `test/loop-undo` stays bit-exact.

## ADR-194 — A shelf sound may be fitted to the SMK-420's own render by search (2026-12-25)

**Decision.** `tools/patch-fit` turns the dials of the real synth until a shelf sound stands nearest to the SMK-420's render of the same sound: CMA-ES from the plain conversion of ADR-192, scored on spectrum, envelope, colour and movement. The way of working (engines kept alive in parallel workers, evolution search on a score alone) is DawDreamer's; DawDreamer itself cannot host either synth, is GPL-3.0, and is not called. A fit is taken only when notes the search never saw come at least 0.4 dB and 12 percent nearer and the sound can still be levelled; otherwise the plain conversion stays. `fits.json` marks each fit with the SMK-420 patch it was made for, and a changed patch drops it.

A strike right after a sound is called up can be 6 dB away from the same strike a second later, and two oscillators beat against each other from note to note. `level.py` therefore measures each sound four times, each time a second after another sound was left, and levels the mean power.

**What it does not say.** A smaller distance is no pass. Nobody has heard the fitted sounds on the MC-420; the A/B clips of a `patch-fit` run are for that.

**Evidence.** Run 51771460609, twelve minutes a sound: 43 of 64 passed the bar. TICK and BLOB were left out because LEVEL could not bring their fits to -16 dBFS. The other 41 went from a median 8.5 dB to 5.3 dB on unseen notes. All 64 stand within 0.5 dB of -16 dBFS; `test/synth-patch` and `test/shelf-bank` pass.

## Pre-registration: the pitch-lock cap at 1500 Hz, 2026-12-27 (row defect-lock-above-1500hz-clamp)

- Scope: the shipped pitch-lock path only (`src/dsp/pre_stage.h`, the shipped tracker `snacPeriodTracker.h`). The reference tracker `pitchtracker_ac` and its candidates are not touched.
- Evidence before this text (base only, no candidate render): `pre_stage.h` publishes `min(anchor, 1500)` as the detected pitch, a cap that mirrored the range of the reference tracker. The shipped tracker reads up to sampleRate/16 (3000 Hz): on sines, 8-partial tones, 30 c vibrato and noisy sines from 1046 to 2960 Hz its `pitch-tracker-bench` trace is within 5 c, and on the normalised corpus it reads crotale_high_C7 2129 Hz, flute_high_C7 2148 Hz, glockenspiel_high_C7 2117 Hz, piano_high_C7 2113 Hz and violin_high_sulE 2233 Hz, all of which the lock cuts to 1500. No corpus file below that register ever reaches 1500 Hz. With the cap, a 2093 Hz input locked to note 84 plays 1459.7 Hz (+576 c), 2637 Hz plays +976 c and 1760 Hz +276 c.
- Candidate: the published pitch is the guard's anchor, with no 1500 Hz cap. The tracker's own range stays the only bound. No block, buffer or latency changes.
- Judge: `tools/pitch-lock-range/judge.py` sha256 989ce98b1d318a1df8a58770d76f6cdf58f182be9c5c5b27f50367dd581abfe4 with renderer `tools/pitch-lock-range/render.cpp` sha256 1aad861eb892ba57def8224b095df8c23d21bb0d5db61f9d1b5207f6c2752211: both builds of `PreStage` hold one key with the lock engaged. Self-test with the base in both places: REJECTED on S1 and R2, which is the defect.
- Rules, fixed before any candidate render. Error is the median over 8192-sample windows after 1 s of the strongest output partial within 900 c of the held note.
  - S1: for sine, 8-partial, vibrato and noisy tones at 1568, 1760, 2093, 2349, 2637 and 2960 Hz, held 12 and 5 semitones below the input's note: the candidate within 20 c.
  - R1: every corpus file whose published pitch never reaches 1500 Hz in base, and 8-partial tones at 440, 1046.5 and 1318.5 Hz, held at note 60: output bit-identical.
  - R2: on crotale_high_C7, flute_high_C7, glockenspiel_high_C7, piano_high_C7 and violin_high_sulE_C7E7 held at note 84, over the windows base had capped: the candidate within 50 c and no further from the note than base.
  - R3: off-harmonic energy of every S1 output no more than 3 dB above base's, or under -30 dB.
  - Report only: flute_trill_high_C7, xylophone_run_C7B7, xylophone_roll_AM_C6B6.
- Verdict: ADMIT when S1, R1, R2 and R3 pass; otherwise REJECTED with the failing rules, and the cap stays.

## Pre-registration: the guard's octave confirmation, 24 blocks instead of 32, 2026-12-27 (row defect-transient-onset-and-gross-errors)

- Scope: `PitchLockGuard::Params::octaveHardConfirmBlocks` only, the blocks a jump near an exact octave (or a fresh onset an octave from the last anchor) must hold before the lock follows it.
- Evidence before this text, on the standard `pitch-tracker-bench` set only: with 32 the guarded note-change lock reads p90 94.4 ms and 0.047 wrong-octave on the synthetic leaps; 28, 24 and 20 read 89.1/0.043, 83.7/0.039 and 78.4/0.035, all with 0 octave glitches; 16 gives 1 glitch. 24 is the value one step above the last clean one. The other knobs of the guard did not improve without glitches.
- Candidate: 24. The standard set chose it, so the judgement is on material that set does not contain.
- Judge: `tools/pitch-guard/heldout.py` sha256 db7438d2978111cd1989b2ced089fcf0f4fa3adf3b4295990c4bdd1b1922f154 (runs the committed bench with `GUARD_HARD=24` against the default): the corpus at rms 0.02 and 0.3 and at rms 0.1 with white noise at about 30 and 15 dB under it, and 20 new note sequences with octave leaps (four seeds each of plain, weak-fundamental, bright, noisy and tremolo tones). Self-test with 32 in both places: REJECTED on K4 only.
- Rules, fixed before any candidate run:
  - K1: on every corpus set, no more octave glitches (an octave-type excursion returning within 300 ms) than 32.
  - K2: on every corpus set, each reliable-peak file keeps its voicing, its octave-error fraction within 0.005 and its median within 8.6 c.
  - K3: on every sequence, never-locked notes, wrong-octave fraction and p90 lock time no worse.
  - K4: p90 lock time lower and wrong-octave fraction lower on at least half of the sequences.
  - K5: `pitch-tracker-bench` passes its gate with 24 in the header.
- Verdict: ADMIT when K1 to K5 pass; otherwise REJECTED with the failing rules, and 32 stays.

## Verdicts: the 1500 Hz cap and the guard's octave confirmation, 2026-12-27

- Both judged once on 96f4671c with the registered judges, locally.
- Pitch-lock cap, v1: REJECTED on S1 and R3, vibrato rows only. Sine, 8-partial and noisy tones from 1568 to 2960 Hz went from +76 to +872 c to -9 to 0 c, 29 of 29 below-cap renders were bit-identical, and the five judged corpus files went from +576 to +761 c to -44 to -2 c. The 12 vibrato rows read -42 to +32 c by the strongest partial. The same measure reads -24 to +24 c and -12 dB off-harmonic on 30 c vibrato at 1046 and 1318 Hz in the base, where no cap acts, so it measures the side lines of a swinging tone and not its pitch; the mean instantaneous frequency of those base and candidate renders is within 4 c.
- Guard at 24 blocks: REJECTED on K2. On the 15 dB-noise corpus set the octave-error fraction of trumpet_high_C6 rose from 0.0004 to 0.0126 and of piano_mid_C4 from 0.491 to 0.507. K1, K3 and K4 passed: on 20 of 20 new note sequences p90 lock time fell by about 11 ms and the wrong-octave fraction by about 18 %. 32 stays. Nothing about the guard changes.

## Pre-registration v2: the pitch-lock cap, pitch measured as mean instantaneous frequency, 2026-12-27 (row defect-lock-above-1500hz-clamp)

- Candidate unchanged. Correction of the measure only: the pitch of an output is the envelope-weighted mean instantaneous frequency of its analytic signal after 1 s. The off-harmonic rule reads steady tones only.
- New material, not rendered before: sine, 8-partial, 30 c / 5.5 Hz vibrato, 60 c / 7 Hz vibrato and noisy tones at 1661.2, 1864.7, 2217.5, 2489 and 2794 Hz, held 19, 7 and 3 semitones below.
- Judge: `tools/pitch-lock-range/judge_v2.py` sha256 4ca2553cbad591632a45fcd32c3a5a1a6d9d33091ddc50f0eba3b3b801be2fb6 (renderer and builds from `judge.py`).
- Rules: S1 every candidate output within 20 c of the held note; R3 on sine, 8-partial and noisy tones, off-harmonic energy no more than 3 dB above base's or under -30 dB. R1 and R2 of v1 stand as read.
- Verdict: ADMIT when S1 and R3 pass; otherwise REJECTED and the cap stays.

## Verdict v2 and pre-registration v3: the pitch-lock cap, 2026-12-27 (row defect-lock-above-1500hz-clamp)

- v2 (run once on 01909743): REJECTED on S1 as registered. Every sine and vibrato row was within 17 c (base +164 to +1078 c). The 8-partial and noisy rows fail on the measure itself: the unfiltered mean instantaneous frequency averages the harmonics and the broadband noise in, and reads the base at +1100 to +1955 c, where its strongest partial is +176 to +1078 c.
- v3 corrects the measure only: the mean instantaneous frequency of the output band-limited to 900 c either side of the held note. Checked before this text on the shipped build below the cap (622, 932 and 1244 Hz, no candidate): sine, 8-partial, narrow vibrato and noisy read within 5 c, and 60 c / 7 Hz vibrato reads -29, -8 and -2 c at 24, 10 and 2 semitones below, which is the shifter's own behaviour with no cap acting.
- New material, not rendered before: the same five signal kinds at 1720, 1975.5, 2300, 2600 and 2900 Hz, held 24, 10 and 2 semitones below.
- Judge: `tools/pitch-lock-range/judge_v3.py` sha256 d60a4258f2da3f8356c38482e603434c3363cb370cef6dff40c356f771ff14ec. S1: every candidate output within 20 c of the held note; wide vibrato within the worst control at that interval plus 10 c where that is larger (39 c at 24 below). R1 and R2 of v1 stand as read; R3 of v1 passed on every steady tone.
- Verdict: ADMIT when S1 passes; otherwise REJECTED, the cap stays and no further measure is registered.

## Verdict v3: the pitch-lock cap, 2026-12-27 (row defect-lock-above-1500hz-clamp)

- v3 (run once on 31643630): REJECTED on S1, as registered. 69 of 75 outputs were within their bounds (68 of them within 13 c, one vibrato tone at -23.2 c of its 39 c). The six that failed are the bright 8-partial tones at 2600 and 2900 Hz (+111 to +714 c), and in all of them the tracker publishes 1299.5 or 1450.7 Hz, half the pitch, which is under the cap: base and candidate render them identically. The cap stays, and no further measure is registered for that candidate.
- Found by it: the shipped tracker reads harmonically rich high notes an octave low (1.4 to 2.8 kHz), below the cap as well as above it. Cause, traced on a 1740 Hz tone: the tracker's first pick is the true period, 27.6 samples, and the demote test then compares the three-point parabola at that lag, which misses the top of so sharp a peak (0.97 for 0.99), against twice the lag, which falls on a whole sample.

## Pre-registration: the short-lag peak in the demote test, 2026-12-27 (row defect-transient-onset-and-gross-errors)

- Candidate: `docs/witness/pitch-short-lag/demote.patch` sha256 b85d0e721d7a08a44110bbf98bc6972339b29e4955203d9fe2a2a28ff916e04d. In `demoteLag` only, when the picked lag is under 48 samples (above 1 kHz), its peak is read between the samples (12-tap windowed sinc, four halvings) instead of by the parabola. The lag published, every threshold and every lag of 48 or more are unchanged. No latency.
- Evidence before this text: on 80 tones from 150 to 2950 Hz in five timbres the base reads 15 an octave low and the candidate 1; the normalised corpus traces are bit-identical and `pitch-tracker-bench` passes. The judge uses none of those tones.
- Judge: `tools/pitch-guard/shortlag.py` sha256 65707feb357bea2d84822e357090041f39cb5586fbd492f2a1497e8f10a4f931. Self-test with the base in both places: REJECTED on D1 only.
- Rules, fixed before any candidate run:
  - D1: 512 new tones (64 pitches from 161 to 2900 Hz, four timbres, steady and vibrato): the candidate's count of pitches read more than 35 c off is at most a quarter of base's, and no tone base reads right goes wrong.
  - D2: corpus at rms 0.1, 0.02, 0.3 and with noise at about 30 and 15 dB under: no more octave glitches, and no reliable-peak file worse than 0.005 in octave errors or 8.6 c in median.
  - D3: 24 note sequences with leaps (20 of `heldout.py`, 4 bright ones from 200 to 2500 Hz): never-locked, wrong-octave and p90 lock time no worse.
  - D4: `pitch-tracker-bench` passes its gate.
  - D5: instructions of the bench over the corpus up by no more than 1 %.
- Verdict: ADMIT when D1 to D5 pass; otherwise REJECTED and the tracker stays.

## Pre-registration: the pitch-lock cap on a tracker that reads high notes right, 2026-12-27 (row defect-lock-above-1500hz-clamp)

- A new candidate, judged only if the short-lag candidate above is admitted and in the header: that tracker, with no 1500 Hz cap on the published pitch. Base is that tracker with the cap.
- Judge: `tools/pitch-lock-range/judge_cap.py` sha256 360ac8df78ba4e662c2c95919742aefef2e71138d8ce29b5a34768e069d633f7.
- Rules, fixed before any run:
  - S1: sine, 8-partial (two slopes), 25 c / 6 Hz vibrato and noisy tones at 1610, 1840, 2060, 2410, 2540, 2750 and 2940 Hz, held 14, 8 and 1 semitones below (105 renders, none rendered before): mean instantaneous frequency within 900 c of the held note, within 20 c of it.
  - R1: corpus files whose published pitch never reaches 1500 Hz in base, held at notes 48 and 72: bit-identical.
  - R2: crotale_high_C7, flute_high_C7, glockenspiel_high_C7, piano_high_C7 and violin_high_sulE_C7E7 held at note 72, over the windows base had capped: within 50 c and no further from the note than base.
- Verdict: ADMIT when S1, R1 and R2 pass; otherwise REJECTED and the cap stays.

## Verdict and pre-registration v2: the short-lag peak in the demote test, 2026-12-27 (row defect-transient-onset-and-gross-errors)

- v1 (run once on 0ac1734f): REJECTED on D3 as registered, by one row: high99 p90 lock time 93.1 ms to 93.9 ms. D1 passed (13 of 512 tones wrong to 2, none newly), D2 passed (corpus readings identical at three levels, 24 of them differ under noise, no more glitches), D4 passed, D5 +0.09 %. On the four bright high sequences the never-locked notes fell from 27 to 0 and wrong-octave fraction from 0.13-0.23 to 0.06.
- The failing number compares different notes: the p90 is taken over the notes each build locked, and base never locked 4 of high99 that the candidate does.
- v2 corrects that measure only: p90 is taken over the notes both builds lock. New material: 512 tones at 64 pitches from 173 to 2870 Hz with other phases, and 48 sequences with seeds 11 to 88. D2, D4 and D5 of v1 stand as read.
- Judge: `tools/pitch-guard/shortlag_v2.py` sha256 27a1130c8e7da2a0c0bdcd6f7669c97cd79d25f8f4c240f6a2d20aea71e34b61. Rules D1 and D3 as in v1, with that p90. Verdict: ADMIT when both pass; otherwise REJECTED, the tracker stays and no further measure is registered.

## Verdict v2: the short-lag peak in the demote test, 2026-12-27

- v2 (run once on 0f090442): REJECTED on D3 as registered, on two of 48 sequences: paired p90 lock time 80.0 to 88.5 ms (high11) and 96.0 to 98.7 ms (high77). D1 passed (5 of 512 tones wrong to 0). The 40 sequences that stay under 1.4 kHz read the same in both builds. On the 8 high ones the never-locked notes fell from 56 to 0 and the wrong-octave fraction from 0.12-0.23 to 0.05-0.07. The tracker stays, and no further measure is registered.
- So the second registration (the lock cap on that tracker) was not judged.
- Seen after the verdict, which it does not change: in high11 and high77 the slower notes include 739 Hz after 1480 Hz, where base "locks" in 0 ms because it was still publishing half of 1480 from the note before. A change of this candidate's kind needs an owner's decision on how that is judged.

## The loop quantum is published with the phase impose, 2026-12-27 (rows defect-rb3-link-target-fold-origin-drift, first-loop-master-timing)

- Decision: `requestPhaseImpose` publishes its quantum as the loop quantum at once, and the audio thread uses the Link target only from a snapshot whose loop quantum equals the recorded beats. Erasing the last loop one by one releases tempo authority, as clear-all does.
- Why: the impose is applied by the wake fd, but the loop quantum reached the bridge only on the next 200 ms tick, so the first snapshot after an impose still read the 16-beat quantum. Link fixes a phase only modulo the quantum, so a 3-, 5-, 12-, 17- or 24-beat loop read up to 8 beats off and the audio thread resnapped onto it. The erase path left the device claiming a tempo it had no loop for, so it did not follow peers again.
- Witness: `test/link-bridge/loop-quantum.cpp` (real Link: before, up to 8 beats off; after, 0.05 samples at 48 kHz), `tools/loop-quantization-sim/impose-quantum-first-take.js` (`--legacy` fails 4 beats off), `test/long-take` (tempo authority). Hardware witness with a live peer: not run.

## An empty bank takes the grid a peer announces, behind `share_grid`, 2026-12-27 (amends ADR-026 and the 2026-11-09 amendment of ADR-034; row own-take-after-peer-origin)

Decision: the loop timing invariant wins over the 2026-11-09 amendment where a peer says it holds loops. A device with an empty bank that hears such a peer takes the peer's beats and the session tempo at the press that starts its first take. That take is measured as a later take against the peer's phrase, and the device imposes neither tempo nor beat origin. A peer that says nothing is treated as before, so a first loop on a clean bank still sets the tempo next to peers without loops and next to older builds.

The carrier that ADR-026 left open is a UDP datagram on port 20814, sent by subnet broadcast on every interface that has one: `ALGR`, version 1, a holding flag, a random sender id, bpm and beats in thousandths (24 bytes, little-endian). A holder sends it every 500 ms and at once on a change; a device that lets its last loop go says so three times; a grid not heard for 2.5 s is forgotten. Of several holders the lowest sender id is taken. The control thread sends and receives; the press path reads one seqlock cell; the audio thread gains no system call and no latency.

It is off unless `share_grid = 1` is in the config under `[link]`, on every device that is to share.

The grid is taken only when the session is synced, its tempo is within 1 bpm of the announced one, and the published loop phase already uses the announced beats. Otherwise the take is a first take as before. A borrowed grid is marked by `cmd/master_looper = -1`: it is kept while a take records, and undoing a thrown take or a clear all brings it back without claiming the tempo.

Why off by default: the delivery of station broadcasts between two stations of the SoftAP on the ESP32 has not been seen on hardware, and neither has the phase between two real devices.

Evidence: `test/long-take` (red on the code before: an empty bank solved its own tempo), `test/grid-share`, `tools/loop-quantization-sim/empty-slave-adopt.js` and its `--no-announce` control. One run of the built aloop against a Link peer in two network namespaces: with the announcement it took 4 beats at 100.000 bpm, the session tempo stayed 100.000 and the loop phase matched the peer's within 0.02 ms; without it the same press set the session to 93.985 bpm.

esp-idf-link: no change is known to be needed. It records no loops and so announces nothing. If its SoftAP does not pass station broadcasts, its relay has to carry port 20814 as it does 20808.

Revisit if: a hardware run shows the datagram does not arrive, or the owner wants it on by default.

## ADR-195 — Approving a browser is a hold that playing does not make, and it takes nothing away from the playing (2026-12-27, amends ADR-151 and ADR-177; decided by the coordinating session under the owner's delegation)

**Context.** A review of the network-facing side found that anyone on the open Wi-Fi could keep a request for approval open. While one was open, a press of the AUTOMATION pad approved it and was swallowed, and the three notes of the request approved it whenever the playing happened to make them (one in 1728 per note). A player's ordinary playing could pair a stranger.

**Decision.** Approval is the AUTOMATION pad held alone for three seconds and let go, or, on a keyboard without pads, the three keys of the request (three neighbouring semitones) held together and alone for three seconds and let go.

- It counts only when the hold began after the request, nothing else was held at its start, and no note, control change or pitch bend came during it. SHIFT and the pad stays the radio gesture.
- No message is swallowed, changed or delayed: the gesture is only watched. Holding AUTOMATION alone does nothing to the sound (ADR-183), so the pad is free for this.
- It counts at the release, so a button that sends no release cannot approve with one press. The pad turns solid green when the three seconds are over.
- A browser's address whose requests end unapproved (timed out, cancelled, abandoned or asked again over its own) waits before the next one: none after the first, then 10 s, doubling to 10 minutes, forgotten after an hour. An approval clears it.

**Limits.** The wait is per address: a stranger who keeps changing address can keep the pad blinking, which costs nothing but the light, and can make a second browser wait while their own request is open. Holding the pad for a blinking request that your own page did not make still approves whoever made it. Not tried on a device.

**Rejected.** Keeping a press and filtering by timing (any press is playing); a longer sequence of notes (chance stays); one wait for all addresses (it would let a stranger lock the owner out).

**Evidence.** `test/portal/hostile.mjs` against the simulator with the instrument's own gesture code: on the code before, a tap, the three notes played in turn and every other way of playing tried there approved the stranger, and requests were never slowed. `test/portal/instrument.mjs` does the tap and the hold against the built aloop.


## Owner, 2026-12-27: latency is never traded

- The owner, on a pitch change that read high notes right but locked some of them later: "Latency is not an option ever". Applied to the pitch lock: a change may not make any note lock later than today's build, and may not change the audio delay. A better average or a better reading elsewhere buys nothing back.
- So `docs/witness/pitch-short-lag/demote.patch` stays out for good.

## Pre-registration: restore the octave after the guard, 2026-12-27 (row defect-transient-onset-and-gross-errors)

- Candidate: `docs/witness/pitch-octave-restore/candidate.patch` sha256 3309940ba52109f814512f45d81546f61619f07ee227ff5221d9ed267b941ce8. The tracker and the guard run exactly as today. After each analysis the tracker also says how many octaves shorter a period the same window holds (a half lag under 48 samples whose correlation, read between the samples, is at least 0.92, within 0.01 of the published lag's, and stands 0.2 above what lies before it; up to two octaves). `OctaveRestore` multiplies the guard's published pitch by that, at the same block the guard publishes it. No buffering, no change to what the guard hears or when.
- Why it cannot wait: the number published at a block is today's number, or two or four times it.
- One case cannot be kept, by construction: a note that today's build "locks" in 0 ms only because it was still publishing half of the note before it (739 Hz after 1480 Hz read as 739). Any build that reads the note before correctly has to hear the new one first. Such notes are named "carried" by a rule on base alone, and must lock within 22 ms (two analysis hops).
- Developed on: seeds 7, 99, 2024, 31337, 11 to 88 and tone seeds 100+, 500+, 900+. The judge uses none of them.
- Judge: `tools/pitch-guard/neverlater.py` sha256 acc77a698c1864c8e282d0c383564c9e1699e29a7a78bc7776b4179e1de19099, base e3962141. Self-test with base in both places: REJECTED on N3 only.
- Rules, fixed before any candidate run:
  - N1: over 2304 notes of 48 new sequences, no note locks later than in base (never counts as latest); carried notes within 22 ms.
  - N2: no 64-sample block where base is within 35 c of the note and the candidate is not, outside the start of carried notes.
  - N3: of 640 new tones, at most a quarter of base's wrong readings, and none newly wrong.
  - N4: no more octave glitches than base, per sequence, over the tones, and over the corpus at rms 0.05, 0.2 and with noise at about 20 and 10 dB under.
  - N5: no reliable-peak corpus file worse in octave errors or median cents.
  - N6: the pre stage renders every corpus file under two held notes bit-identically.
  - N7: `pitch-tracker-bench` passes its gate.
  - N8: instructions of the pre stage up by no more than 1 %.
- Verdict: land when N1 to N8 pass; otherwise it does not land.

## Verdict: restoring the octave after the guard, first candidate — REJECTED, 2026-12-27

- `tools/pitch-guard/neverlater.py`, candidate.patch as registered. N1: none of 2304 notes later; one carried note never locked (weak303 note 14). N2: 0 blocks lost, 28295 gained. N3: wrong tones 25 to 0. N4: FAIL, 1 to 7 octave glitches in 14 sequences against 0. N5 and N6 passed, N8 1.00034.
- N4's count was not a measure of a wrong output: the melodies leap by octaves and come back within 300 ms, and the leaps written in the notes themselves count 61 of these "glitches". A reading held an octave low shows none of them.

## Pre-registration: the same, second candidate, 2026-12-27

- Candidate: `docs/witness/pitch-octave-restore/candidate-v2.patch` sha256 fd8238bda3514c1fc0dfe1ab849953ecf9c4276e42080c0152c8af5f2a11ae69. Changes against the first: the longer period must hold under 0.2 % (0.4 % to keep) of the energy on its odd harmonics, over the whole window and over its newer half, which is what tells a period of half the length from a mere good correlation; a lifted pitch keeps the lift at 0.90 correlation through unsure analyses; a waiting octave jump re-checks the lift and can only take it away. Developed on the first judge's material, on which the first judge now fails only N4 and N6.
- Judge: `tools/pitch-guard/neverlater_v2.py` sha256 5f0d30c29b7c02afa650f181320abfd95dec34ba03bcf32550cdb6fbc6de1144, base f8f1f9e2, all material new (seeds 1111 to 8888, tone seeds 7000+, corpus at rms 0.07 and 0.15 and two noise levels, held notes 52 and 64). Self-test with base in both places: REJECTED on N3 only.
- Rules are the first judge's with two changes, fixed before any run on this material:
  - N4 on the note sequences counts octave steps within one note out of a reading that was right, candidate no more than base. The tones and corpus files keep the glitch count.
  - N6: wherever the published pitch is the same, the render is bit-identical. (The first wording also forbade changing a corpus note that was read wrong.)
- N1, the owner's rule, is unchanged: no note later than in base, carried notes within 22 ms.
- Verdict: land when N1 to N8 pass; otherwise it does not land.

## Verdict: restoring the octave after the guard, second candidate — REJECTED, 2026-12-27

- `tools/pitch-guard/neverlater_v2.py`, candidate-v2.patch as registered. N1: none of 2304 notes later, the 20 carried ones within 22 ms. N2: 0 blocks lost, 33043 gained. N3: wrong tones 23 to 2. N4, N5, N6 and N7 passed. N8: FAIL, 3.7 % more instructions, the sum over the odd harmonics written one sample at a time.

## Pre-registration: the same, third candidate, 2026-12-27

- Candidate: `docs/witness/pitch-octave-restore/candidate-v3.patch` sha256 eb284aac13ac79c174580442c387919063441fbaf883418de701cf3262c88f5f. Changes against the second: that sum runs four samples wide, both windows in one pass, and a pitch that already holds its lift is checked over the newer half only. On the second judge's material it now admits (N8 1.007) with every trace count as before.
- Judge: `tools/pitch-guard/neverlater_v3.py` sha256 12f0e776dd2e2af149c38fcf260e8edc9f19a4b14134c7e6fc6ec6e66547e9d4, which is the second judge's code and rules unchanged on new material (seeds 12001 to 19001, tones from 169 to 2750 Hz, corpus at rms 0.25 and 0.04, noise 0.006 on rms 0.1 and 0.03 on rms 0.15). Self-test with base in both places: REJECTED on N3 only.
- Verdict: land when N1 to N8 pass; otherwise it does not land.

## Verdict: restoring the octave after the guard, third candidate — REJECTED, 2026-12-27

- `tools/pitch-guard/neverlater_v3.py`, candidate-v3.patch as registered. N1: none of 2304 notes later, the 18 carried ones within 22 ms. N2: 0 blocks lost, 28780 gained. N3: wrong tones 14 to 2. N5, N6, N7 passed, N8 0.994. N4: FAIL on the corpus with noise 0.006, 3 octave glitches against 1: the crotale and the xylophone roll gained their octave and lost it again while the note went on, because a held lift still asked for 0.90 correlation, which noise under a dying note takes away.

## Pre-registration: the same, fourth candidate, 2026-12-27

- Candidate: `docs/witness/pitch-octave-restore/candidate-v4.patch` sha256 97b797e7b50fe2521ccd9a88b8d5764848ef50959972fe989889c4ff08c9051f. One change against the third: a pitch that holds its lift loses it only when the odd harmonics come back, not when the correlation sags.
- Judge: `tools/pitch-guard/neverlater_v4.py` sha256 f1f171991f724ddb0a7794cd3518767c356cd41331b6bca6605daa3b97a99658, the second judge's code and rules unchanged on new material (seeds 23003 to 30011, tones from 175 to 2700 Hz, corpus at rms 0.3 and 0.03, noise 0.005 on rms 0.08 and 0.045 on rms 0.2). Self-test with base in both places: REJECTED on N3 only.
- Verdict: land when N1 to N8 pass; otherwise it does not land.

## Verdict: restoring the octave after the guard, fourth candidate — ADMITTED, 2026-12-27

- `tools/pitch-guard/neverlater_v4.py`, candidate-v4.patch as registered. N1: none of 2304 notes later, the 15 carried ones within 22 ms. N2: 0 blocks right before and wrong now, 29382 newly right. N3: 640 new tones, 15 wrong to 2, none newly. N4: no octave step out of a right reading; glitch counts on tones and corpus unchanged. N5: no corpus file worse. N6: 68 renders, 64 with the same published pitch and bit-identical, 4 moved (crotale C7 and the xylophone roll, which read an octave low before). N7 passed. N8: 0.994 of base instructions.
- The audio path has no new buffer or look-ahead, and the guard hears what it heard before, at the same block.
- Landed code differs from the patch in one constructor, written as an initialiser list because aarch64 GCC at -O3 warned on element writes; the judge's traces are byte-identical with either.
- Not heard on an instrument. Above 1500 Hz the lock still caps (row `defect-lock-above-1500hz-clamp`).

## ADR-196 — The block that creates a loop grid is heard on the press, not one block ahead (2026-12-27; decided by the coordinating session under the owner's delegation)

- Defect: `audio_thread.cpp` set the phase of a new grid's first frame and then advanced it by one block in the same block, so the first loop played one block (64 samples, 1.33 ms) ahead of its press and of every later loop, and its Link origin was imposed one block early to match. A loaded performance and a grid brought back by undo were one block ahead in the same way.
- Decision: `aloop::gridBirth` (`src/dsp/grid_birth.h`) takes the phase at the block's first frame and hands the block the phase before it, as the returning-loops path already did. The Link origin is imposed from the same first-frame phase, so it sits on the press.
- Measured on the virtual-time KO jam (seed 1): the first loop went from +63 to -1 samples against its press, the value every other loop already reads; `tools/ko-sync/jam-report.py` now fails a first loop more than 0.5 ms off its press (1.5 ms before, which let 1.33 ms pass).
- Witness: `test/grid-birth` is 64 samples off with the former rule.
- Latency: none added or removed; only the place in the loop that is heard moves.

## ADR-197 — The dark dials of LIVE, DRUM, HALF and DOUBLE (2026-12-27)

**Context.** ADR-187 left `live/drive`, the six `drums/` dials and `speed/glide`/`speed/stop` without a sound side.

**Decision.** All nine are moment dials: bound as held, read with `heardBySlot`, and nothing to the last bit at rest (`test/hold-dials`).

- `live/drive` is a loop's DRIVE curve and loudness hold on the live sound, ahead of the DUB chain, so a take records it.
- The drum bus is its own strip (`drum_strip.h`) between the drum voices and the mix: drive, then the whole-mix filter curve resting in the middle, the drum level, then sends into a second delay and room of the loop kind, so the live throws and the loop sends stay apart. Echo and room return into the live sound and are recorded.
- `drums/pitch` is a read speed of the clip in semitones and `drums/decay` an exponential fall with the loop DECAY's time constants, 250 ms down to 20 ms. Coded kits take the same two through their own TUNE and DECAY controls.
- GLIDE and STOP are a second read speed of the loop engine, apart from the punch: GLIDE slides the held half or double back towards the take's speed, STOP brakes to a standstill and fades below a sixth of the speed. While either is turned the read head runs free. Both act only while a punch is held: the block the punch is let go the loop is on its grid, as without the dials, so no release is later because a dial was turned. A take that holds a speed of its own keeps it under GLIDE. The master phase, the take length and the baked speed do not see them.
- `dsp/loop.dsp` is left as it is: these act on playback only, and new controls there risk the Faust codegen cliff.

**Rejected.** GLIDE as a ramp time for the punch itself: turning the dial while held would change nothing until the next press.

## ADR-198 — 256 synth sounds on four shelves of pads (2027-01-01)

**Context.** Of 195 sounds only the 64 of the shelf could be chosen on the pads; 131 were reached one step at a time by a keyboard's CC. The sound design guide's fields (rises, falls, drums, voices, struck and blown things) had few sounds or none.

**Decision.**
- 61 sounds are added at the end of `tools/lesson-sounds/sounds.txt`, so no number moves. 64 + 27 + 165 = 256 = four shelves of four families of sixteen.
- `tools/sweet-spots/places.txt` says where each stands and `places.py` writes `src/dsp/sound_places.h`; a sound without a place, or with two, does not compile. The first shelf is the SMK-420's 64 by the same numbers, sounds and knobs unchanged.
- LIVE held: the lowest loop row, dark before, is the shelf. Every sound is at most three presses away and a shelf opens where it was left. Stepping by CC 112 and 113 follows the places.
- The knobs of the 192 others are laid out by job: cutoff fifth, then resonance or envelope, drive, space; above them two for the tone, one for how a note begins, one for how it falls. About 110 knobs whose turn by a quarter moved the sound less than 1 to 2 dB gave way to dials of that sound that move it by 3 dB or more (`banks.py`, from what `felt.py` measured).
- The kits keep their four families.

**Rejected.** Pages of sounds turned by a double press: nothing on the pads would say which page is open. Favourites: something to keep up before it helps.

## ADR-199 — Four shapes of every sound (2027-01-01)

**Context.** A wide choice helps only while it stays clear. More places would need more shelves and names.

**Decision.** The lit pad pressed again gives the same sound in another shape: PLAIN, BRIGHT, SOFT, WILD, the same four words for every sound. A shape is a set of places for the sound's own eight knobs, so nothing is hidden and every knob goes on from it. `tools/sweet-spots/shapes.py` tries forty sets per sound inside its good ranges (and three more rounds of them where the first finds too few), keeps those 3 to 15 dB away in tone, in tune and not too loud, takes the brightest, the darkest and the one that moves most, at least 3 dB apart, and levels them to the plain sound. Every set is also heard on three keys two octaves apart, the basses an octave lower, and only one that stays within 3 dB of the plain sound there is taken, 7 where nothing else fits: a first version judged in the middle of the range only had basses whose SOFT vanished on the upper keys. `State` has the shape, so the sound as it came, undo and a saved performance know it; a performance from before reads as plain.

**Rejected.** Random shapes on the press: the best one could not be found again.

## ADR-200 — A knob spends its way where the sound is good (2027-01-01)

**Context.** The arrangement guide asks to limit each knob to the usable part of its travel. Many dials do nothing over a third of their way, or break off into silence or a peak at one end.

**Decision.** `measure.py` renders every knob of every sound at eleven places. The good range (`sweet.py`) runs from the sound as it came outwards while it stays within 12 dB below and 6 dB above it and does not clip, less the ends where a step changes the tone under 0.9 dB and the level under 0.4 dB, and is never narrower than three tenths. It takes the middle 70 % of the knob, each end that was cut 15 %; the whole dial stays in reach. Dials in steps keep an even way. The knob's place, not the dial's, is what the page shows, what moves record and what a keyboard steps, so a knob stands where the hand left it. Moves saved before are converted as they are read.

**Cost.** Two divisions per knob message, on the control thread. No latency.

## ADR-201 — A build that drops by itself, and loops that change on the next bar (2027-01-01)

**Context.** The arrangement guide's strongest moves are a build of 4, 8 or 16 bars with a gap before the drop, and several parts changing on one downbeat. Both asked for two hands on dials for the whole build and a press in time.

**Decision.**
- BUILD held and 23, 31 or 39: `BuildRide` shapes the finished mix from the beats that are left: high-pass 24 to 420 Hz, room, noise with its peak a bar before the end, a roll of 1, 1/2, 1/4 and 1/8 beat, a rise, a little less level, and a gap of two beats, one or a half. It counts samples from Link's beat and opens 3 ms before the downbeat, so the drop's attack is whole. The stations' own dials add to it and are not touched.
- It ends on a bar line, the asked number of bars after the one nearest to the press. Ending on a group of four bars instead was tried and dropped: where a group begins is not known, and a build of 4 could last 2 or 6.
- A tap on BUILD drops at once; a length pressed during a build begins again, which is a false drop.
- QUANT held gathers loops and an arrangement; letting go arms one change for the next bar, or for the drop. QUANT's own switch happens only when nothing was gathered.
- The beat is Link's. When Link gives none, `LoopBeat` counts on the playing loops themselves, so both work in a build without Link or with Link off. With no loop playing there is no beat, and the change is made at once.
- Lights, the page and every screen say what is coming.

**Loop timing.** Nothing moves a loop's phase or length; the change is the loops' ordinary play state. No audio latency is added.

**Rejected.** Landing everything on the bar by default: a mute must answer the hand.


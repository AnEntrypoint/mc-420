# aloop - current-state constraints

Current device: a Pi 3B+ booting from its own SD card, `block_size = 64` (ADR-060). The Pi 4 rig is root/aloop at `192.168.137.132` (`.100`, the cmdline-pinned netboot address, fails ARP). BEHAVIOR clone of `../looper` only: never vendor its source / `LOOPER_DIR` / `loopMachine.cpp` / effects-bridge shim. RULES only: numbers -> `docs/measurements-archive.md` (below: `archive#anchor`), decisions -> `docs/DECISIONS.md`, rows -> `docs/plans.md`.

- FINAL RIG STATE (user decision): shift-sus gates only the audience/master output; cue always plays all inputs; pads 14/22 set each channel to effected/loopable or passthrough; record taps are independent of shift-sus. Boot defaults: latch on, both inputs processed-looped (ADR-039), FX bank Dub. AIR192 USB/Direct knob is already fully USB; Focusrite ch2 latch-off clipping is the timing test's mic gain, mitigated by `focusrite-input2-guard.service` (Pad on, Air off, Level Line, re-applied by udev). (archive#final-rig-timing)

# Loop timing invariant (user decision; governs every recording path)

- The first loop recorded, standalone or on a ticker network, is the master for tempo, phrase and grid origin. Its tempo and phrase come from the recorded length and beat count; its origin is the sample at which the record button was pressed, never a grid node and never the block that processed the press. The phrase turnaround of a first loop of L beats sits one loop before that press: the Link beat origin is imposed at press minus L beats, so the Link beat at the press is L (ADR-034).
- Every later sound plays exactly on the master grid, referenced to that press sample: no audible shift forward or back, seamless wrap, identical under every effect chain and whether standalone or on a ticker network. Only resampled material (SHIFT resample, `recordTap`) is backdated, by a per-strategy offset that tracks measured additional latency, so resampled samples stay on the reference grid.
- Quant list (default, ADR-037): every finished loop lands on the beat value nearest its take in 0.25/0.5/1/2/4/8/16/32/64 beats; an exact tie takes the shorter. A take nearer a longer value keeps recording to it, nearer a shorter one is cut back. The first loop is never cut: its length stays the press-to-press sample length and only its beat count comes from the list's whole-beat powers of two (1-64), so tempo = 60*beats/seconds. Playback continues without any shift at the stop point. Pad 6 (bottom row, under input pads 14/22) toggles accept-all-beats, the pre-ADR-037 rule (first loop any 1-128 beats, later loops fold to halves and quarters of the phrase); green = list, yellow = accept-all; persists in `/run/aloop/quant_mode`; telemetry `quant_all_beats`.
- A slave clock that starts empty, or on a hi-hat, adopts the tempo and phrase of the first recording of any peer as soon as that recording is published, and locks its phase to the press origin. Each device publishes the master tempo and origin; no device substitutes its own press time.
- The esp-idf-link bridge that drives synths behaves identically: it adopts the master tempo and origin and plays the intended phrasing as soon as it is published.
- Verification: `tools/loop-quantization-sim` must model every rule above and pass (`exponent-quantize.js` for the list and toggle); it is a model, so a rule is live only after a hardware witness.

# Working rules

- No comments in code ever (C++/.dsp/JS/shell/YAML, `.gitignore`); 1 sighting: sweep file. Exempt: `#!`, `# syntax=docker/dockerfile:1`, `# shellcheck disable=`, commented-out keys in `config/aloop.conf`, `vendor/` + regenerated Faust.
- Loopers run in C++ (`src/dsp/loop_engine.cpp`, ADR-040), `dsp/loop.dsp` is the parity reference: a loop-timing change edits both and the `tools/loop-quantization-sim/` mirror in one commit; `tools/loop-engine-parity/run.sh` must pass.
- No fixed per-surface audio buffers: every recording/sampling surface borrows 4096-sample chunks from `samplePool()` (`pool_mb`) and returns them on arm/erase/clear/trim/export; never acquire outside the audio thread's per-chunk path or `mmap` on it.
- Never add audio-path latency: ~7 ms (idle bias governs, ADR-036) must never grow, even temporarily; stop + ask first. Exempt: an engaged wet effect's own algorithmic latency.
- Effect parity (#3): every effect must do for resample (`recordTap`) what it does for live input (`inputFxOut`) + cue (`filtOut`); `dubGateLfoStage` on `recordTap`+`filtOut`, NOT `inputFxOut`. The CI parity gate catches the un-fix. (archive#effect-parity)
- No WSL/Docker; missing compute = GitHub CI/CD (`gh`). WebSearch before irreversible hw steps. On a Windows netboot host rule out its firewall (silently black-holes the Pi) first.
- Host builds (no root): `tools/host-build/build-device.sh <out>` (glibc, not bit-identical to the musl CI binary); a clean install stays a CI job. (archive#host-build-limits)
- Profiling without hardware: `apt-get download faust faust-common` + `dpkg -x` = CI Faust; run the host build with `instrument_device = null` (loop runs flat out) under `valgrind --tool=callgrind` and compare instructions per block, not wall time. With `null` the SCHED_FIFO audio thread never blocks and starves same-core threads, so boot marks after the first block are invalid. (archive#pitch-ffi-and-idle-engine-2026-12-03)
- Test on real hw, never ask the user to reproduce: MIDI injection (`tcp/9401`, `midi-inject.js`, serviced with no controller attached) or SSH (JS `ssh2`, or `SSH_ASKPASS=<script echoing the password> SSH_ASKPASS_REQUIRE=force setsid ssh|scp -o StrictHostKeyChecking=no root@<ip> '<cmd>' </dev/null`; never `ssh.exe`/`sshpass`). Link needs a real peer (`link-peer.cpp`).
- Live witness, no human needed: `tools/loopback-witness/loopback-witness.js --wav <corpus file> --semis N --seconds N` (archive#live-witness-channels). Sustain latch is a TOGGLE: send SHIFT+sustain only when `sustain_cmd` reads 0. A capture counts only at segment RMS >=10 dB over a same-run silent control; `--selftest` must read 7/7. (archive#witness-validity)
- Judge pitch-lock runs by the HOP-LEVEL MEDIAN; the whole-segment estimate picks one loud window and drifts. `tools/witness-summary` keeps `NOT_DETECTED` as its own verdict.
- Clean ingress is the Focusrite loopback (ADR-029); bare AIR 192 reads silent; ANY click/tear witness through `snd-aloop` is INVALID (`snd-pcm-oss` and `period_size=64` beds rejected). (archive#clean-ingress-focusrite-loopback)
- `dsp_cli` (offline, `tools/dsp-cli/`): NEVER render over `test-audio-corpus/`; `--solad freq=` is REPORT-ONLY; `--pitch` is octave-ambiguous on PSOLA output: pass `minhz`/`maxhz`. (archive#dsp-cli-usage)
- aarch64 vs host is characterization-identical, NOT bit-identical; CI compiles the pinned `dsp_generated.cpp`. Compiling clean proves nothing: regenerate C++ and diff byte-for-byte. Heap-allocate large DSP instances. A crash fix can UNMASK a 2nd bug: re-measure the SAME metrics. (archive#aarch64-vs-host)
- W hygiene: target == detected note reads "no shift" -> distinct targets; restart aloop between MIDI scenarios. Telemetry lag JITTERS tens of ms -> rate only by least-squares slope over >=20 s, skip ~6 s after FINISH. SLIP = `readpos` vs `master_phase_beats*beatLen` from the SAME reply; replies are one block's seqlocked snapshot (ADR-051; older logs TEAR -> `despikedSpread()`).
- Faust codegen cliff: a NEW UI primitive in `pitchtracker_ac.dsp`/`multitranspose.dsp`/`dsp/loop.dsp` risks unbounded compile; new controls go in `effects_runtime.dsp`. Read lag taps from a 4096-deep `rwtable` with a modulo-bounded counter, never variable-lag `@`. Compiles run ONE at a time; a `.dsp` edit is NOT shippable from this host (host faust and its 120 s SIGALRM differ from CI). (archive#faust-codegen-cliff, archive#compile-memory-and-ci)
- NEVER per-block `fprintf` on the audio path: rate tracks live audio, so silence hides it and the log fills the disk. (archive#per-block-fprintf)
- Telemetry QUERY-ONLY: UDP `status` -> `<device-ip>:4445` -> JSON; no `/run/aloop/telemetry.json`; field list in `src/control/telemetry.cpp`, never cache it. `core_busy` UNDERCOUNTS (only `compute()`): cross-check `/proc/<tid>/stat` vs `/proc/uptime`. Zone pins are invisible: `g_telem.recordedBeats` reads ParamStore, pins write Faust ZONE POINTERS. The Pi clock is UNSET: cross-device log correlation needs an offset.
- Shared tree, one writer: take `.gm/locks/<repo>.writer` with `set -o noclobber` before editing, release when the commit lands; a dead or 10-15 min idle holder is quarantined, never waited on; finding it held, verify read-only. Commit by explicit path, push by full sha; a non-`main` branch at a git step is a residual. Never `git reset --hard` without echoing the target path in the same command (cwd resets between calls).
- Branches consolidate onto `main`, then delete (local + remote) once `git log main..<branch>` is empty; never delete `origin/gh-pages`.

# Device, image and boot

- An SD-booted Pi never takes its binary from `.netboot-serve`/`.netboot-update-sha`: hot-deploy = sftp CI artifact to `/opt/aloop/aloop` + `rc-service aloop restart`. `nproc`=2 EXPECTED (cmdline isolates 1,3 for RT audio), and musl `sysconf(_SC_NPROCESSORS_CONF)` returns that same affinity count: count cores only through `configuredCpuCount()` (`src/dsp/cpu_class.h`). `lo` exists only through the `loopback` boot service (ADR-061). Hot-deploys live on tmpfs (a power cycle drops them; PRD `decision-reboot-persistence`). (archive#device-binaries)
- Image traps: `boot_tree_apkovl` MUST stamp `.default_boot_services` or `/lib/modules`, `/proc/asound`, `usb_gadget/` never appear; `aloop` OpenRC needs `rc_ulimit="-l unlimited -r 95"` in its service file (not `local.d`) + `depend()` `after local; before autoap sshd` (audio never waits for Wi-Fi, ADR-041); vendor alsa-lib + lilv as real `.so`s under `vendor/lib-aarch64/`; split `faust2lv2` (only the final `-shared .so` targets the device); `objdump -p foo.so | grep NEEDED` > `libc.musl-aarch64.so.1`.
- Pi 3 USB host is mainline `dwc2` (`dtoverlay=dwc2,dr_mode=host`, ADR-060): the FIQ `dwc_otg` driver freezes the whole box under `threadirqs` and on 6.6 kernels. RT throttling stays at 950000/1000000, never -1: an overloaded FIFO thread must drop audio, not freeze the box (archive#pi3-freeze-2026-12-03).
- `disable_core3_lv2 = 1` in `/etc/aloop.conf` makes the worker skip `homeFx.process()`/`userFx.process()`: fully silent, survives restart; match it before debugging silence as a code bug. The Faust engine is TWO halves (`aloop_pre.dsp`/`aloop_post.dsp`) around `delayverb.lv2`, fed `loopSum` by the C++ `LoopEngine`: both must update `audio_thread.cpp` includes in the SAME commit or CI ships an engine-less binary.
- No `SCHED_FIFO` thread that shares the control cores may outrank the USB interrupt threads (`irq/*dwc2*`, FIFO 50): MIDI input 40, MIDI clock 41 (ADR-062; archive#pi3-midi-priority-2026-12-04).
- No `/dev/snd/seq`: MIDI uses `snd_rawmidi` on `hw:CARD,DEV,SUB`, enumerated PERIODICALLY or a late controller never opens; `midi.cpp`'s 100 ms poll is too coarse for 24 PPQN -> `midi_clock.cpp` runs its own thread off `LinkBridge::beatNow()`.

# Deploy, netboot, CI

- `REBOOT:<token>` (`udp/4446`) is served INSIDE aloop: after a crash, SSH `reboot` is the fallback.
- Netboot: `serve-netboot-win.js` polls green `main` builds every 30 s. TFTP ok + ZERO HTTP = hung till a power cycle (the only reliable recovery from a stalled TFTP). A wrong /16 mask gives endless re-DISCOVER and zero TFTP reads. Served payload can be STALE: check apkovl mtime/md5 against the latest CI build. `/var/lib/misc/dnsmasq.leases` is the address authority; never restart dnsmasq mid-TFTP.

# Mesh networking

- aloop + `../esp-idf-link` form ONE ad-hoc single-AP mesh for Link multicast discovery (`224.76.78.75:20808`); change BOTH sides or the mesh splits. Invariants (aloop / esp): SSID `ticker`, open auth (`key_mgmt=NONE`), AP/DHCP `192.168.4.1/24` (dnsmasq `.2-.20`), ch 6, quantum 16.0.
- brcmfmac: `iw dev wlan0 scan` while hostapd beacons knocks wlan0 off AP mode; hostapd survives with NO BSS -> no peer associates. `iw dev wlan0 info` `type AP` is the ONLY truth; `autoap.sh` gates `scan_mesh_bssid` behind `AP_SCAN_IDLE=90` s.
- Link multicast needs the ROUTE, not just the join: without `224.0.0.0/4 dev wlan0`, `ip route get 224.76.78.75` = unreachable while `/proc/net/igmp` shows membership; install in `start_ap()`/`join_sta()` + re-add every tick.
- TWO-DEVICE LINK SYNC UP: `verify-two-device-sync.js <pi-ip> 600000`; FAIL on peer <95% post-acquisition, bpm spread >0.05, |phase_err_beats| >0.03, eff_speed spread >0.005, gaps >10%. Post-acquisition = t > +60 s from cold boot (opening the ESP's USB serial reboots it); ~1% ICMP loss on the mesh is NOT a fault. (archive#two-device-sync-acceptance)
- `peers` 1->0 WHILE associated is esp-side IP loss, never Wi-Fi. Route flap drops the Link peer: restart it within 45 s or it self-heals only in ~1 h. (archive#soaks-and-route-flap)
- aloop binds 20808 + 4445/4446 ONLY (never 20810/20812/20813; the esp-idf-link status responder is 20813). `/var/log/messages` is the association authority.

## Ableton Link checklist

- MIDI clock Song Position (`midi_clock.cpp`, 4 units/beat from Link beat 0): a receiver that resets on Start instead of honouring SPP will not follow relocations; verify each receiver.
- `commitAppSessionState()` is our only commit and runs off the audio thread, which only calls `LinkBridge::audioRead()`, a lock-free double-buffered `LinkSnapshot` stamped `CLOCK_MONOTONIC`, extrapolated at session tempo.
- `setTempo` rewrites EVERY peer; `imposeTempo(bpm)` is the only writer of `weOwnTempo`; never gate `linkSpeedRatio` on it; `imposeTempo()` republishes in the same call or the finish edge doubles the take. (archive#link-tempo-authority)
- CLOCK-ONLY FOREVER (user decision: a localized stop must not stop the others): `enableStartStopSync(false)`, never `setIsPlaying`; tempo + phase shared, transport NEVER. `setIsPlaying*` exists ONLY in `tools/loop-quantization-sim/` -> peer `isPlaying()` ALWAYS false.
- Phase trim applies to `masterPhaseSamples` ONLY, ZEROED unless `linkVarispeedEngaged && !manualPunchActive`; `masterPhaseBuf` ramps per-sample (never `std::fill()`); `effSpeed` carries TEMPO alone; `masterPhaseSamples` advances at `linkSpeedRatio` ALONE. (archive#link-phase-trim)
- Our material never moves for Link; the session moves to us. A device join takes an idle grid snap (`!anyAudible`) or a `resnapAfterRebasePending` snap, else a phase trim; join does NOT impose phase; `requestPhaseImpose(0.0, ...)` fires on master creation only. The circular-error join snap (`kJoinSnapErrBeats=0.25` -> `forceBeatAtTime`) is SIM-ONLY (`world.js`). `wasLinkDriving`/`wasLinkSynced` clear when Link stops driving -> a reconnect reads as a join. `!masterJustCreated` in `linkJoined` is a NO-OP. After creation the audio thread skips the Link target while `awaitingImposeRebase` (until `linkSnap.rebaseSeq` changes, one 200 ms controlTick), so nothing runs from a pre-impose target (mirrored in `world.js`). (archive#creation-impose-window)
- Two quantums: 16 transport (PAIRED) and 128 phase CAPTURE. Phase is ABSOLUTE-beat: folding a 128-beat capture at `rb` is WRONG unless `rb|128`; capture at loop quantum, falling back to 128 only when absent or != recorded beats. (archive#two-quantums)
- Resnap witness: `tools/timing/resnap-rb3.js 900000` with `recorded_beats=3`; judge the NEXT 1.5 s after the impose. Anchors taken before a timeline re-base are off by `(-dBeat) mod rb`. (archive#anchors-before-timeline-re-base, archive#resnap-witness-rb3)

# Audio thread and ALSA

- `worker()` opens 2 PCMs: the instrument (blocking capture+playback, opened FIRST, ADR-043/044; the control thread reads `activeSampleRate()`, never 48000) and the OTG gadget (`f_uac2`), a PLAYBACK-ONLY best-effort NONBLOCK MIRROR of MASTER, never cue. `Sampler::captureBlock` reads `prevFiltOut`, never `fin`.
- `Sampler`, `Lv2Host homeFx`, `UsbRecorder`, `ClipExporter` as `worker()` stack locals are used after unwind (SIGSEGV `outside-plugin`); keep them process-lifetime `std::unique_ptr` (`g_*Owner`). Control-written/RT-read buffers (`Sampler::setGrainPatch` 129-float LUT) must be double-buffered release/acquire, never rebuilt in place.
- ENGAGED latch: the `else` branch must write `engagedZone` 0.0, or one mod-wheel touch engages the pitch stage for process life. (archive#engaged-latch)
- SHIFT (`fx/monitorfold`) fold crossfades `fin` toward `prevLoopSum`, ramped over `kFoldRampSeconds`; its three consumers differ: Faust zones ramped, `freeXposeBuf` RAW `monitorFoldVal > 0.5`, `loopDirectGateNow` one-pole 0.9355 per 64-sample reference block.
- Latency bias is MEASURED (`snd_pcm_delay` after `readi`, before `writei`, averaged over 4 s, never a fast EMA) and the resample (SHIFT) bias is DERIVED from `combinedFold`: never guessed. (archive#latency-bias)
- Status screens (ADR-053, `docs/DISPLAYS.md`) read ONLY `snapshotTelemetry()` on nice-10 control-core threads; never add a display call, lock or wait to the audio thread; new screen data goes into `AudioThread::Telemetry` first.

# LV2 bundles and the granulator

- Hot-deploy the WHOLE `.lv2` bundle (`.so` AND `.ttl`): a stale `.ttl` mismatches port indices; the plugin faults on first process and silently disables itself.
- Granulator changes ship with a CI render harness: measure, never guess.
- The granulator is `Sampler`, NOT `effects/home/faust/grainFormant.h` (only the SOLA shifter's formant layer). Freeze = the scan dial's bottom eighth; `scanRate=0` is NOT a freeze. (archive#granulator-live-ring-witness)
- Synth (ADR-046): Surge XT `surge-common` (no `surge-headless` target exists), pinned by `tools/surge/fetch-surge.sh`, linked via `ALOOP_SURGE_SOURCE`; renders one block ahead on the user core into `fin` AFTER the SHIFT fold. Note-on allocates: render only inside `rtarena::Scope`; never switch osc/FX types live. `surge_bench` gates CI on both arches; Surge's block stays 32 (archive#surge-efficiency-2026-12-03). The audio thread NEVER blocks on the Surge worker (ADR-059): a late block is synth-only, counted in telemetry `synth.late`, and concealed by a one-block fade of the mirrored last block with a one-block fade-in on return, never a hard silent block. Attribute any pop with the tap (`debug_tap_seconds`, SIGUSR2, `tools/pi-window/attribute.js`) before naming a cause: a spike absent from the tap whose capture matches aloop's output shifted by a multiple of 6 samples is a lost USB playback microframe, which ALSA never counts (archive#pi3-pop-attribution-2026-12-04).

# Faust DSP

## Compiler flags

- `-vec -fun -dfs -vs 32 -nvi -ct 0` at every real `faust` invocation; NO device-specific builds (ADR-043): one generic binary per arch and generic LV2 bundles, no `-mcpu` (`ALOOP_MCPU` empty in CI); `-O3 -fno-math-errno -fno-trapping-math` (x86_64 `-march=x86-64-v2`), no `-Ofast`/`-march=native`/`-mapp`/fast-math/`-mem`/`-vs 16`/`-omp`/`-sch` (fights `pthread_setaffinity_np`); hot loops use `simdUtil.h` vectors (ADR-045). DSP gotchas: `&` binds tighter than `>`/`<`; `par()`-replicated UI controls RE-ELABORATE per call site; no runtime branching (`select2`/`ba.if` pick among ALREADY-COMPUTED signals); recursion `namedStep ~ _` (no lambda left of `~`).

## Free-transpose engine (`soladSnacOctaver.h`)

- Poly pitch-LOCK: `NVOICES=6`, one `snacPeriodTracker.h` sweep (`BLOCK=64`); step MUST stay block-aligned (`m_sinceBlock==0`). `engaged` held by release counter `engageReleaseHoldS`: never gate on `gate>0.5`/`voiceEnv>0`. `DL=32768` (131072 corrupted a 32-bit Pi build), `MIN_PERIOD=16`, `SHORT_LAG_STRICT_PERIOD=48`; `m_xfadeLen` DIVIDED by pitch ratio; splice cooldown divides by rate: read `m_scale`, never `m_targetScale`. Overtake fix: clamp `m_rdA`/`m_rdB` to `m_wr - (SINC_HALF+2)` after advance.
- Upward-shift clicks are NOT fold-back aliasing (count tracks `peakStep`). REJECTED: stride-adaptive kernel; write-side anti-alias (FORBIDDEN). (archive#upward-shift-fold-back-refuted)
- Above 1000 Hz: the stricter CMNDF accept below lag 48 is REQUIRED with `MIN_PERIOD` 16; prefer `--pitch` there. (archive#8df2e2c-above-1000-hz)
- SNAC cap: `MAX_PERIOD` 900; lags >= `LONG_LAG_STRICT_PERIOD` 800 need `refMin > kDiffAccept` and a CMNDF min below `kDiffStrict`, never a raw correlation peak. (archive#snac-cap-900-below-60-hz)
- Tremolo/AM subharmonic lock lands on the FIRST completed detection: fix CMNDF thresholds and parabolic refinement, never an anti-jitter clamp. (archive#tremoloam-subharmonic-lock)
- Pitch-lock live witness: `tools/loopback-witness/loopback-witness.js --lock <hz|wav> <midiNote> [secs]`; `shiftTarget = targetNote - heldDetNote` makes a detection octave error an output octave error one-for-one. ALWAYS `rc-service aloop restart` between lock cases. (archive#pitch-lock-witness-and-void-figures, archive#pitch-lock-lead-in)
- The lock shift is applied ONCE: output error EQUALS detector bias, so fix mid-high error in the tracker. An octave JUMP in audible output comes only from the pitch-LOCK path; free-transpose pitch does NOT depend on the tracked period. (archive#lock-shift-applied-once, archive#free-transpose-pitch-independent-of-tracker)
- `PitchLockGuard` (`src/dsp/pitch_lock_guard.h`): a jump beyond 1.68x needs corroboration (16 blocks, 32 near an exact octave); never latched at the 60 Hz floor; a fresh onset more than half an octave from the remembered anchor needs the octave count unless in the 8-slot known-pitch ring. REJECTED: holding through no-pitch. (archive#extfreqguardanchor-corroboration)
- ONE tracker (ADR-042): `SnacPeriodTracker` is the mono shifter, the poly shared tracker and the audio-thread pitch-lock instance on `fin` -> `PitchLockGuard` -> `fx/extfreqdet`; `multitranspose.dsp` holds the last tracked pitch (no ZCR). Gate: `pitch-tracker-bench.yml`. `pitchtracker_ac.dsp` and its bundle are a CI reference build only, in no image or netboot payload (ADR-051). (archive#pitch-tracker-consolidation)
- Measurement gates the claim: measure on the full corpus (`test-audio-corpus/`; a small one lies). Note LABELS are NOT ground truth: score against the measured peak in `docs/witness/corpus-pitch-reference.md`. Verify a new file's licence first (`instruments/manifest.json`), drop it if unverifiable. (archive#measurement-gates-the-claim)
- `m_confidence` is never zeroed on rejected/silent frames. `confidenceGate = 0.85` (`multitranspose.dsp`) gates RE-TRACKING only; `kContGate = 0.50` (`snacPeriodTracker.h`) gates whether `confidence()` reports it. `confOk` must NOT gate acquisition (`trackingAllowed` = `trustedTracker > 0.5` ALONE). (archive#confidence-gates)
- Pitch-lock runaway: `heldDetNote` reseeds to `targetNote` on an `attackEdge` only while `everTrusted` is still false. `extFreqDet` analyzes `fin` only: trust only when `free<0.5`.
- OPEN: the ~0.3 s unpitched lead-in; missed notes and onset octave errors (PRD `defect-transient-onset-and-gross-errors`); MIDI 96 device shift unread (archive#midi-96-witness). Rejected tracker candidates are in `docs/DECISIONS.md`.

# LV2 hosting

- `Lv2Host::instantiate()` needs NULL-terminated `LV2_Feature* const*` (`kNoFeatures[] = {nullptr}`), never bare `nullptr`: Faust `lv2.cpp` loops `features[i]` unchecked. Wrap `instantiate()`/`activate()` in the sigsetjmp watchdog `runOne()` uses. `setControl` matches the Faust MANGLED port symbol (`fx2/FLANGEAMT` > `fx2_FLANGEAMT_3`).
- delayverb: 2 halves, `.process()` only when `delayVerbActive`, 2 instances (`delayVerbFxCue` + `delayVerbFxMaster`); sharing one corrupts feedback. Microrepeat recordability uses `loop.dsp`'s record-only `glitchIn`, never a one-block feedback loop.

# Control surface (`src/control/apc_grid.cpp`)

- APC Key25: pads/buttons ch 0, keybed + sustain CC64 ch 1, SHIFT note `0x62`; sustain CC64 latches, and live capture is unrepresentative until SHIFT + latch-sustain are both sent (>=0.3 s apart).
- Every momentary Faust gate needs explicit release or it sticks at 1. Every abandon path must pulse `finishreq=1` + `finishtarget` = real telemetry `widx` BEFORE `rec=0`, or `pend` stays latched. ARM on PRESS, FINISH on 2nd PRESS; a press during far-extend wait is a NO-OP. Hold-erase self-heal (`kHoldEraseMs`, `apc_grid.h:19`) zeroes tempo pins once no content remains; `wraplen>1` is not proof of content (`m_looperWrapLenStaleAfterWipe`). (archive#hold-erase-self-heal)
- Controller profiles (`controller_registry.h`, data in `controller_tables.h`) rewrite to APC messages; `docs/CONTROLLERS.md` is generated by `controller-profile-harness --layouts` and CI diffs it. Every non-APC number is UNWITNESSED until captured from a real unit; correct the table, not the code.
- Input routing: pads 14/22 (col 6 rows 1-2) toggle capture ch1/ch2 between recordable and mixer-only passthrough; split = complementary ramped gains in `worker()`, NEVER Faust (codegen cliff). Both recordable => `fin` bit-identical to the old mono sum, `mixOnlyBuf` exactly 0.
- SUSTAINGATE is at the END of the master chain, so master and record are the SAME process; `snapGate` is REQUIRED on `si.smoo`. Mixer/passthrough channels are UNGATED and never reach `recordTap`. (archive#sustaingate-and-snapgate)
- Groove: `fx/shuffle/mode` (0..4) picks `kGrooveSwings[5]`, pad N is `kGrooveSwings[N]`, not `[N-1]`; ODD cells delayed, capped 40 ms. `grooveBeatLen` is TEMPO-derived (`recordedBpm*effSpeed`, else Link bpm, else 120), never `masterLen/recordedBeats`. Varispeed has NO deadzone (`manualSpeed!=1.0|vBaked` exact) and never reads `effSpeed`, whose Link tempo ratio made the head glide back after a release (ADR-040).

## Content phase-anchor

- ARM anchors a take at the master phase it was armed at, NOT a grid node: `rsmNext = ba.if(armEdge, masterPhase, rsmPrev)`; read-head drift off grid IFF per-loop scale `s != 1`. (archive#arm-anchor)
- FINISH length is near-cut/far-extend, capped at 1 phrase; `cmd/master_len` fallback must run whenever Link is not the length driver (NULL Link case). (archive#finish-length)
- First (master-establishing) take OWNS tempo: integer beat counts via `deriveTempoQuant`; the master branch passes `120.0` LITERALLY, NEVER inherited Link session tempo; Link-driven length must not pin `recorded_beats` over an existing take. (archive#first-take-owns-tempo)
- Only `MLB` of the 3 recorded-beats pins is live; `looperN/len` and `RECORDEDBEATS` are INERT. (archive#live-recorded-beats-pin)

## Varispeed punch: BAKED into the dry take, REPLAYED out of the SHIFT resample

- `cmd/halfspeed`/`cmd/doublespeed` are APC notes 70/71 (never cc); beat lengths use `ratioClamped`, NEVER `speedClamped`, or the take doubles; release returns to the UN-PUNCHED playhead. (archive#varispeed-ratio)
- Dry take bakes the punch (`vBaked = v != 1.0`); the SHIFT-resample take has the punch IN the captured audio and is NEVER divided back out. (archive#dry-vs-shift-resample-take-punch)
- Passthrough hiss (#4) is UPSTREAM of `fin`; the only inharmonic residue is ENGAGED=1 + FORMANT>0. (archive#passthrough-hiss-4)

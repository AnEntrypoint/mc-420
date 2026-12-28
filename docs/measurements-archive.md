# Measurement archive

Numeric evidence relocated verbatim from AGENTS.md. Each section is one bullet; the one-line rule for it stays in AGENTS.md with a pointer back here.

## Anchor convention (archive#anchor)

- An `archive#name` pointer in AGENTS.md or docs/DECISIONS.md resolves to exactly one heading here: the heading's lowercase slug, or an explicit `(archive#name)` marker in the heading when the prose title slugs differently. tools/check-archive-anchors.js parses both pointer files and this archive and fails on an unresolved or duplicated name; .github/workflows/test-archive-anchors.yml runs it.
- Headings with an explicit marker are historical measurement sections whose names predate the slug rule; the marker keeps their pointers stable without rewording the recorded evidence.

## Clean ingress (Focusrite loopback)

- A clean ingress now exists via the Focusrite loopback (ADR-029); the bare AIR 192 reads silent (`in` 0.0001). #4 hiss WITNESSED absent (silent input -> `out` 0.0001). `snd-pcm-oss` 8000 Hz U8 no resampling (~150 xruns/s at 48k; 8k stalls aloop); `snd-aloop` jiffies-paced + TEARS -> ANY click/tear witness through it INVALID (17 glitches vs host 0; drift ±15 > effect); `period_size=64`+HZ=250 -> xruns 125/s, tears 0.25-7/s, only timer `G0` (4000 µs), unfixable.

## aarch64 vs host

- aarch64 vs host: characterization-identical, NOT bit-identical. 9 cells EXACT: vocal_female_vibrato 0/11/46, piano_mid_C4 1/4/5, marimba_mid_C5B5 2/5/4 at +0/+12/+24; sums -24/-12/0/+12/+19/+24 -> Pi 3/9/19/209/142/199 vs host 4/9/19/212/144/200 (±2). Codegen PINNED: CI compiles committed `dsp_generated.cpp`; `--solad` returns at `dsp_cli.cpp:1097`, before `AloopEffectDsp` at 1100 -> codegen link-only.

## Faust codegen cliff

- Measured (the rule is in AGENTS.md): `pitchtracker_ac.dsp` arm 10.2-10.8 s, demote 12.6, promote 16.1, both >120 s rc=142; `ubuntu-24.04-arm` 53.3 s base: fixed-lag +8/+32/+148, +1 var-lag `@` 70.2 s, +4 120.1 s rc=142. Cost tracks what FEEDS an index, not tap count (13 rwtable taps 0.0 s). Read lag taps from a 4096-deep `rwtable` with a modulo-bounded counter, never variable-lag `@` or a float accumulator (not integer-exact past 2^24).

## Per-block fprintf

- NEVER per-block `fprintf` on the audio path: `[diag-pitchguard]` ~500 lines/s -> 475 MB `/var/log/aloop.log`; `[diag-gap]` 503 MB at 18.75 KB/s, loadavg 6.18, root tmpfs 547 MB/1.9 G. Rate tracks live audio -> silence reads +0 lines, hiding it.

## Two-device sync acceptance

- TWO-DEVICE LINK SYNC UP: `verify-two-device-sync.js <pi-ip> 600000` PASS at 118.500 bpm (peer retained 100%, 0 rejoins, 0 gaps, bpm spread 0.000, max |phase_err_beats| 0.0010, xruns 0). FAIL thresholds: peer <95% post-acquisition, bpm spread >0.05, |phase_err_beats| >0.03, eff_speed spread >0.005, gaps >10%.
- Joint runs with the esp-idf-link session (ESP32 D1 R32 as STA on `ticker`, 192.168.4.10, gw 192.168.4.1). Post-acquisition means t > +60 s from a cold boot, because opening the ESP's USB console resets the board, so ~43 s of boot-and-acquire is not a link failure. Window 07:20:52Z-07:30:52Z: 600 samples, retention 100%, bpm spread 0.0000, max |phase_err_beats| 0.0000, eff_speed spread 0.00000, zero drops; my independent 488-sample capture of the same window agreed on every term. Window 07:35:28Z-08:06:08Z: 1798 samples, retention 99.7%, one drop at 08:01:29Z recovering in 5387 ms - operator-induced, my tracker lane running `rc-service aloop restart` to install commit `dfd4871a80`. The ESP's `peerloss:` line at that transition read flag=1 ap=0 ap_sta=0 ip=192.168.4.10 rssi=-33 chan=6 igmp(ok=53 fail=0), so Wi-Fi and IP were healthy and only the Link session died.
- ~1% ICMP loss on the mesh is NOT a fault. Pi (192.168.4.1) to ESP (192.168.4.10) at 1 Hz: 17 losses of 1765 in one window, 5 of 563 in another, while Link retention stayed 100% and peers stayed 1. The Link session rides through brief loss, so the bar for "IP path down" is far worse than a few missed pings.
- Discriminator for any future peer drop: run ICMP and a poll from the Pi together (historical dated record: the ESP status responder was on 20812 then; its successor port is 20813, see AGENTS.md). A datagram of 1-64 bytes to 192.168.4.10:20812 (historical, now :20813) gets a JSON reply (link, peers, bpm, beat, phase, quantum, metro) and cannot perturb Link; its only side effect is holding the ESP's LCLK at 50 Hz and TTMP at 10 Hz for 15 s. ICMP alive with peers:0 means session state died on a healthy IP path; both dead means the IP path. In a frozen window the ESP beat counter was monotonic (0 decreases over 388 samples), which is how an unexplained ESP reboot would appear.
- **Failover is CERTIFIED** on ESP image compile 2026-10-23T13:28:17 (commit `4806b18729`) with aloop `0967bb7c`. One 100 s removal of `ticker`: my side showed hostapd 1 -> 0 -> 1, ssid ticker -> empty -> ticker, type AP -> managed -> AP, stations 1 -> 0 -> 1 at 13:38:11Z and still 1 at 13:38:52Z, telemetry peers=1 synced=true bpm=120 from 13:38:54Z. ESP log: peerloss flag=1 with IP and IGMP clean, `STA down past 30 tries -- re-hosting` at 13:37:17Z with AP and DHCP on 192.168.4.1, `Lost dual-host tie-break (lower BSSID seen)` at 13:37:59Z, `Link peer back after 113678 ms` at 13:38:07Z. Counts: `relay did not stop` = 0, `deferring the yield` = 0, `Guru Meditation` = 0, `SW_CPU_RESET` = 0. About 114 s end-to-end from peer loss through re-host, yield and rejoin.
- Do NOT read the earlier failover attempts as three failures: two failures were on the pre-fix images (12:37:12 and 12:56:37, the second with the panic), one run at 13:29:00Z is DISCARDED because the board was still on 12:56:37 and it tested nothing new, and the single run on the fixed image passed. Also: `LWIP_NETIF_LOOPBACK` is off by default in ESP-IDF, so a wake-up datagram to 127.0.0.1 cannot work - that invalidated the first wake attempt. Attribution rule for any future outage: name the fire second only after confirming the compile stamp on the board.
- LRST, the session-only bounce, is certified: three firings, each a peer absence of about 2-3 s, bpm 120 throughout, `beat_mark.beat` and `resample_chain.samples` strictly increasing so `counter_step_backs = 0` (a session bounce, not a restart). ESP-side `Link peer back after 4018 ms` on 54e3d17 against about 2540 ms on the older image.
- The Pi's clock is unset, about 926 days behind the host. Pi-side logs carry Pi epoch: align with that offset, and set the clock only in a gap between windows with an aloop restart after, since a ~926-day step on a running PREEMPT_RT audio process would itself perturb a run.

## Soaks and route flap

- Soaks (25 min `df18c36`, 30 min post-`df18c36`): peers=1 every poll, `synced=true`, bpm 118.600, phase_err_beats 0, eff_speed 1.00000. Route flap: 1->0 in ~4 s, unrestored within 45 s or a restart, self-heals ~1 h. ENOMEM at t=218.9 s UNREPRODUCED (pre-fix `0a8760c`: fail=1501 giveup=396 errno=12).

## Link phase trim

- Phase trim applies to `masterPhaseSamples` ONLY (`kLinkPhaseTrimPerSample=0.00005`, clamp `kLinkPhaseTrimMax=0.03`, ZEROED unless `linkVarispeedEngaged && !manualPunchActive`). `masterPhaseBuf` ramps per-sample (never `std::fill()`) at `masterPhaseSlope=linkSpeedRatio+linkPhaseTrim`; `effSpeed = g_manualSpeedMul*linkSpeedRatio` carries TEMPO alone; `masterPhaseSamples` advances at `linkSpeedRatio` ALONE; `resyncCoeff` closes ~42 ms. Tempo must hold `kTempoStableBlocksThreshold = sr/N` blocks.

## Link tempo authority

- `setTempo` rewrites EVERY peer; `imposeTempo(bpm)` unconditioned, only writer of `weOwnTempo`; never gate `linkSpeedRatio` on it. Match tempo by read RATE (`linkSpeedRatio=linkBpm/recordedBpm` > `effSpeed`); Latches `g_ownedBpm`, re-imposed by `controlTick()` after `kPeerSettleTicks=2` (~400 ms) on join/leave; else a joiner merges its own 120.000 session and `eff_speed` settles 1.0067. `resetTempoAuthority()` clears it.

## Two quantums

- Two quantums: 16 transport (PAIRED: transport anchor, `beatNow()`, 24-PPQN clock), 128 phase CAPTURE (`controlTick()` at `kLinkPhaseQuantumBeats=128.0`; consumers fold `(quantumMicroBeats/1e6)`, never `16.0`). Phase is ABSOLUTE-beat (`phaseAtTime(t,q) == beatAtTime(t) mod q`): folding a 128-beat capture at `rb` is WRONG unless `rb|128`. Capture at loop quantum (`setLoopPhaseQuantumBeats(cmd/recorded_beats)` > `loopPhaseMicroBeats`); fall back to 128 only when absent or != recorded beats.

## Anchors before timeline re-base

- Any anchor taken BEFORE a timeline re-base (`forceBeatAtTime`; creation `audio_thread.cpp:866`, join `:915`) is off by `(-dBeat) mod rb`: invisible for `rb in {1,2,4,8,16}` at `dBeat=-16`, a whole beat off otherwise, ±0.03 trim over ~16 s to recover. FIXED+DEPLOYED `d316e22`: `rebaseSeq` (`link_bridge.cpp`, bumped per applied `forceBeatAtTime`) + `resnapAfterRebasePending` force ONE resnap past the idle-only gate.

## Resnap witness rb=3

- `tools/timing/resnap-rb3.js 900000`, `recorded_beats=3` (`128 mod 3 = 2` -> a mis-fold reads ~2 beats): shipped `d316e22` max 0.0010 mean 0.0002 (n=483) vs pre-resnap `aloop.fixed` max 0.9880 mean 0.1473 (n=569). Judge the NEXT 1.5 s after the impose (both <=0.011 at first); needs 0->1 WHILE audible (2 of 4 windows caught none). Restore only from CI md5 `e624728ac1aa50ecfad4db4a1b0d3087`.

## Sim mirrors device Link

- Sim mirrors device Link (fixed `75d8b4a`, 17/17 PASS: `requestPhaseImpose` off-thread + `rebaseSeq` bump; pre-500 ms ~1.4 beats by design). Fold coverage `loop-quantum-fold.js` (rb 3/6/30): ~0.48 16-quantum residual is rb-INDEPENDENT trim-chase, not fold error.

## diag-gap limiter

- `[diag-gap]`: 1 s `diagGapAllow()` limiter (was 503 MB at 18.75 KB/s); FIXED + WITNESSED gap_lines=1, fatals=0. `kExpectedPeriodMs` = 1.333 ms, threshold 1.5x = 2.0 ms. Device 113/569 hits at 2.0-3.0 ms, xruns=0, worst 4.4 ms vs 5.33 ms -> no underrun; USB iso jitter (`xhci_hcd` IRQ 29 pinned CPU0).

## Netbooted address and dsp shippability

- The netbooted client's address drifts: the firmware-stage lease was 192.168.137.132 while `cmdline.txt` pins .100, and .100 answered nothing. SSH is root (password outside git: tools/pi-window/pi-password.js); no `ssh2` in this checkout, so use `SSH_ASKPASS` + `setsid ssh`. A `.dsp` edit is NOT shippable from this host: `build-binary.yml` regenerates only `aloop_pre`/`aloop_post`, `dsp_generated.cpp` is committed and compiled as-is, the pinned faust is 2.85.9 and this host has 2.81.10, which also hits faust's own 120 s SIGALRM (exit 142) on `pitchtracker_ac.dsp`. So the multitranspose-side lead (`lastConvergedNote` carrying the previous note's decision across a note-on, seeded from `targetNote` only at `ba.time == 0`) is UNTESTED, not disproven.

## Upward-shift fold-back refuted

- Upward-shift clicks are NOT fold-back aliasing. `tools/upshift-fold-map/fold_map.py` measured it: over 16 sources x 5 shifts, Pearson r(glitches, out-of-band energy above fs/(2s)) is -0.04 pooled, and every per-column r is negative. It fails both ways: `marimba_low_C2B2` has the least out-of-band energy in the corpus and glitches at every setting; `violin_high_sulE_C7E7` has the most and sits mid-pack. Two facts settle it regardless of r: 7 of 16 sources glitch at +0 where s=1 so folding is impossible by construction, and the count is not monotone in stride (clarinet 35/13/7/2, trumpet_high 30/4/3/2). What the count does track is `peakStep` (r up to +0.45): splice step size, i.e. source transient content and splice placement. Treat "fold-back" as a retired explanation. Both old fixes stay REJECTED: stride-adaptive kernel (+24 32>27); write-side anti-alias (~3 smp at `s=4`, FORBIDDEN).

## Tremolo/AM subharmonic lock

- Tremolo/AM subharmonic lock is NOT an anti-jitter clamp: a bad lock lands on the FIRST completed detection. YIN-style cumulative-mean normalized difference (`kDiffAccept` 0.15/`kDiffStrict` 0.05/`kDiffFallback` 0.50) + parabolic refinement `(c-a)/(2(2b-a-c))`; AM grid (`--am-probe grid=1`, 108 cases): worst 3371.9>425.7 c, mean-of-means 227.44>6.18.

## 8df2e2c above 1000 Hz

- `SnacPeriodTracker` above 1000 Hz: FIXED `8df2e2c`. `MIN_PERIOD` 48 -> 16 (was the only way to see a 45.9-sample period) plus a stricter CMNDF accept below lag 48 (`kDiffAccept` 0.15 instead of `kDiffFallback` 0.50) so the shorter floor cannot read an octave UP. Measured `--trk` mean cents: trumpet_high_C6 1192.3 -> 3.8, flute_high_C7 1900.2 -> 390.4, clarinet 1634.4 -> 745.3, and 1046.5/1318.5/1568/2093 all land within a few cents. Frames within +-60 c of the true note: trumpet_high_C6 and violin_high 0.0 -> 100%, clarinet 0.0 -> 78.3%, piano_high_C7 0.0 -> 20.6%. The 9 EXACT glitch cells are unchanged (0/21/52, 1/3/2, 4/5/5 on the post-`d271dd0` tree; 0/18/47, 1/3/1, 4/6/5 while `fd0e3f04` was present). Low/mid MEDIAN periods are identical; two files move on the frames-within-+-60 c count: oboe_mid_C5B5 96.7 -> 91.9 and marimba_mid_C5B5 98.8 -> 96.0, and oboe's octave-flip rate is the one that moves, 3.3% -> 8.1%. Oboe octave-UP stays 0.0%, which is the point of the gate: bare 16 put 13.7% of its frames an octave UP. Cost, measured over the 34-file corpus: +56 glitches total (1089 -> 1145), concentrated entirely in the 18 high-register/AM/inharmonic files added in `50cdfef5` where the tracker now attempts detection it used to clamp. Do NOT lower `MIN_PERIOD` without the short-lag gate: bare 16/24/12 measured 455/464/464 against 418 on the old corpus. Above 1000 Hz prefer `--pitch` for a quick read, never `--trk`, only because `--trk` needs a known `hz=`.

## Pitch-lock witness and void figures

- Pitch-lock live witness: `tools/loopback-witness/loopback-witness.js --lock <hz|wav> <midiNote> [secs]` plays out of host ch6, injects the keybed note on ch1 at +500 ms (`0x91`, `apc_grid.cpp:786-793` sets `fx/xposeN/note`), captures host ch1 and reports measured f0, cents vs the MIDI note and the 100 ms f0 trajectory for the first 2 s. `shiftTarget = targetNote - heldDetNote` (`effects/home/faust/multitranspose.dsp:88`) means a detection octave error becomes an output octave error one-for-one. ALWAYS `rc-service aloop restart` between lock cases: run back-to-back they contaminate each other (440/45 read -1204.5 cents unrestarted, -6.5 restarted). The figures recorded here earlier (220/45 +1201.4 -> -2.5, 440/45 +2401.4 -> -6.5, 440/57 -> -1202.5, piano C4/45 +1495.0 -> -6.5, piano C4/60 6 -> 10 jumps and 3/21 -> 7/21) were measured with an `estimateF0At` that returned the smallest-NSD lag: on a periodic tone the NSD at 2T/3T/4T is also ~0, so a correct sustained output read at 1/2, 1/3 or 1/4 of the target at random and was scored as an octave error. It now returns the smallest lag that is a LOCAL MINIMUM within 0.02 NSD of the best (verified exact on synthetic 55/110/262 Hz tones with and without harmonics), so those figures are void. Re-measured A/B, `a9509f8f` (bf09be8b) vs `fe3583bd`, restart between every case: 220/45 -2.5 -> -2.5, 440/45 -6.5 -> -2.5, both 0 jumps and 0/21; piano C4/57 three reps hops-octave-off 3,2,3 -> 1,1,3 with real octave excursions 3 -> 0; piano C4/45 two reps 8,7 -> 6,1; piano C4/60 two reps 2,3 -> 2,4. Real octave excursions summed over the 7 paired piano runs: 7 -> 2.

## Pitch-lock lead-in

- Pitch-lock residual is the LEAD-IN, not an octave error: `piano_mid_C4.wav` has a silent ~500 ms pre-roll (rms 6e-4) and its note attack lands exactly where the witness injects the note at +500 ms, and the AC tracker's `energyReady` floor (`env > 1e-6`) keeps it unready through the pre-roll, so no pitch is published until ~35 ms after the attack and the harmony is unpitched for the first 100-300 ms. Most remaining "an octave off" hops are that unpitched lead-in read as the 2000 Hz `minLag` floor.

## extFreqGuardAnchor corroboration

- The `extFreqGuardAnchor` corroboration, at `audio_thread.cpp:1239`: a move past `kJumpMaxRatio` needs 60 blocks (80 ms) of the tracker holding ONE candidate, 120 blocks (160 ms) when it sits within 5 percent of an exact octave, and a reading at the tracker's 60 Hz floor is never latched. The old rule accepted any non-octave jump after 9 blocks (12 ms) and then chased it at 15 percent per block, so a 2x or 3x reading carried the anchor the whole way within ~30 ms. Two variants were REJECTED by measurement: holding the anchor while the tracker reports no pitch makes a wrong value STICKY (piano C4/57 gained 1-2 octave-down excursions per run, because the drop-out that used to clear it no longer does), and `kFreshOnsetConfirmBlocks` 3 -> 30 only bought a longer unpitched lead-in at every note. The tracker already gates its own onset (35 ms hold + a 512-sample stability run), so 4 ms of agreement is not the onset problem.

- The fresh-onset latch (`audio_thread.cpp:1281-1299` in `31173d61`) was the hole: the guard compares a candidate only against `extFreqGuardAnchor`, which the silence reset has just zeroed, so a candidate was adopted after 3 blocks (4 ms) with no octave test at all. On `marimba_mid_C5B5` the tracker's onset reading is the AC subharmonic (device trace, pre-fix: `raw=586.55 anchor=294.18`), the anchor took it in 4 ms, and the true value was then held off for 120 blocks by the octave rule - which never completed because the tracker reports no pitch for most of the take (13 non-zero trace samples in a whole run; the archived trace records `zero_raw=30` of 32 s). Fixed by remembering the pre-silence value (`extFreqGuardPrevAnchor`) and requiring the 120-block count for a fresh-onset candidate more than half an octave from it. Post-fix trace: `raw=560.09 anchor=558.63`, `raw=528.46 anchor=528.46`, `raw=529.65 anchor=528.35` - anchor == raw on every non-zero sample.
- That count is destroyed on every no-pitch block (`audio_thread.cpp:1261-1262`), so it re-arms per onset: a 20-note octave-jumping figure paid 3017 ms of adoption delay (26% of an 11.6 s passage), growing linearly with the note count (10 notes 1431 ms, 40 notes 6191 ms, 80 notes 12537 ms). An already-corroborated pitch is now held in an 8-slot known-pitch ring (`kKnownPitchSlots`, filled by `rememberPitch` on every adoption) and is exempt, so the cost is once per distinct pitch: the same passage pays 209 ms, and 80 notes pay 369 ms. Worst single delay is 158.7 ms either way. A passage cycling more than 8 distinct octave-separated pitches evicts from the ring and re-pays one acquisition each time an evicted pitch returns - the stated ring limit, not a defect. (numbers: `.gm/witness/anchor-guard-stacking.txt`)
- Device witness, three consecutive 6 s lock runs of `marimba_mid_C5B5 -> 72` over the Focusrite loop: 548.43 / 548.21 / 545.96 Hz, octaves off 0 (before: 1095.44 Hz, +1279.1 c, octaves off 1). That is -32.9 / -33.6 / -40.7 c against the file's measured 558.94 Hz peak and +81.4 / +80.7 / +73.6 c against the 523.25 filename label, which sits 116 c below the measured peak. Six-file A/B (BASE `9917831613` = `dfd4871a80` vs FIX `0967bb7c`): sax C6 +2.4 -> +2.3 c, clarinet C6B6 +2.5 -> +2.5 c, trumpet C6 +3.8 -> +0.6 c, cello A2 +0.1 -> +0.2 c, trumpet A3 -6.6 -> -6.8 c, marimba C2B2 -41.8 -> -41.0 / +3.2 c; octaves off 0 on all twelve. (numbers: `.gm/witness/anchor-marimba-c5-20261023T1114Z.txt`)

## Free-transpose pitch independent of tracker

- Free-transpose pitch does NOT depend on the tracked period: `semis` sets the ratio outright, so a tracker octave error corrupts splice alignment, not the output pitch. Proven by a synthetic sweep 55 Hz to 2637 Hz at +12: `achievedSemis` +12.00 +/- 0.03, worst 8 c. An octave JUMP in the audible output can therefore only come from the pitch-LOCK path (`shiftTarget = targetNote - heldDetNote`), never from the free-transpose knob - chase octave complaints there.

## extfreqdet written, four estimates

- `fx/extfreqdet` is now written (`bf09be8b`, `audio_thread.cpp` publishes `extFreqGuardAnchor`, clamped to 1500); the corroboration rule it applies is in the pitch-lock bullet above. Before that it was resolved and never written, so `multitranspose.dsp:141-143` always took its internal branch and the harmony lock ran off the ZERO-CROSSING-RATE estimator `trackPitchHzAndHp` (`multitranspose.dsp:33-44`) while the real AC tracker (`pitchtracker.lv2`, loaded on core 1) was computed, octave-guarded and discarded. Four independent pitch estimates exist (mono SNAC, poly SNAC, LV2 AC, ZCR); the mux at `multitranspose.dsp:141` is the place they can disagree.

## Measurement gates the claim

- Measurement gates the claim, and a small corpus lies. A period-hysteresis gate in `soladSnacOctaver.h` measured 436 -> 418 glitches on the old 16-file corpus and was shipped as `fd0e3f04`; on the 34-file corpus it is 1089 -> 1094 with 25 cells worse against 15 better, and no retune beat it. Reverted as `d271dd0`. Measure on the full corpus before believing a delta.

## AC-tracker timbre shift

- AC-tracker timbre shift (2nd harmonic overtaking f0) is OCTAVE FLICKER, not a lasting swap: coarse pick flip-flops f0/2f0 ~300 ms while `demoteNow` ramps, `confident` stays 1 -> `holdLastGood` never masks it. Fix = `takeNew` also requires `stableRun >= confirmSamples` (512), counting samples where `coarseFreq` moved <6%; worst window 278 c > 4.4 c. Counter MUST read `coarseFreq`, never `refinedNow` (drags the refine tree into `~` recursion).

## SUSTAINGATE and snapGate

- SUSTAINGATE is at the END of the master chain, so master and record are the SAME process: `effects_runtime_pre.dsp:39` is `masterIn = preFilterOut` (no SUSTAINGATE; the hslider moved to `effects_runtime_post.dsp`), which has `audienceGate = SUSTAINGATE : si.smoo : snapGate` and `inputFxOut = (masterWet : dubGateLfoStage)*audienceGate + loopHarmonyWet`. `snapGate` is REQUIRED: float32 `si.smoo` never settles (error amplified 1/(1-0.999)=1000, bounded 9e-5), so bare `si.smoo` left master 2.8e-5 off -> `inputfx_vs_cue`/`record_vs_inputfx` residuals -91 dB, failing the le -120 dB parity rows. Snap thresholds have ~11x margin. Record = `preFilterOut -> delayVerbFxCue -> dubGateLfoStage + loopHarmonyWet`; master = the same through `delayVerbFxMaster * audienceGate`: identical but for the gate. `loopHarmonyWet` is harmonized LOOP audio (`multitranspose.dsp` 2nd out), not harmonized input, so reaching master while the dry record path is muted is NOT a leak. `si.smoo` is a ~21 ms fade, not a hard cut, so chopping a reverb tail does not click. Mixer/passthrough channels are UNGATED: `mixOnlyBuf` (`:1118`) sums into `masterSample`/`cueSample` (`:1343`/`:1344`) OUTSIDE every gate and never enters `fin` -> never reaches `recordTap`. Cue (`filtOut`) carries the record path unconditionally, so shift+sustain is the master/audience gate only. `audio_peak.out` IS cue; `audio_peak.master` IS the gated audience bus.

## ARM anchor

- ARM anchors a take at the master phase it was armed at, NOT a grid node: `rsmNext = ba.if(armEdge, masterPhase, rsmPrev)` (`dsp/loop.dsp:31`); `kFineGridBeats`/`rsmNearestNode` gone (nearest-node anchoring displaced takes ~31 ms). `verify-arm-lineup.js 192.168.137.132 2000 20000 6` (`readpos` vs `master_phase_beats*beatLen`, one reply, despiked, tol 16): off MATERIAL before max 1242.7 mean 783.3 -> after max 3.4 mean 2.7 (stalled floor max 29.1 mean 18.3); off GRID now max 1395.4 mean 1049.8 = INTENDED. Per-loop beat scale `s`: `1/ratioClamped` at `finishEdge`, `1.0` at `armEdge`; read-head rate `s*masterPhaseSlope` -> drift off grid IFF `s != 1`.

## FINISH length

- FINISH length (`src/control/apc_grid.cpp` ~300-330; sim mirror `tools/loop-quantization-sim/world.js` `applyRecPlayCycle`): `ladderAnchorBeats(phrase, take)` halves the phrase while the half stays >= 1 beat and above the take (phrase/2^k ladder, floor 1 beat). Overshoot within ONE beat (`kNearCutBeats = 1.0`) cuts to the past node, else the future node; a take within 0.4 beat of 1 beat (`kWholeBeatSnapBeats`) is exactly 1 beat. Far-extend is CAPPED at one phrase only while the take is under two phrases (`takeLen < 2*phrase && final > phrase` -> phrase). `quantized = final*beatLen`, clamped 64 .. `kMaxLoopSamples` (48000*60). The retired rule (`pickAnchorGridBeats` 16/8/4/2/1/0.5/0.25/0.125 with a `sqrt(2)-1` cut tolerance) is historical. At phrase 8 beats: 5.9290->8, 5.7804->8, 1.4233->1, 2.9710->2, 3.9841->4, 1.9921->2. The hardware verifier's candidate (`test/hardware/verify-quantization.js`) matches the sim mirror to 0.00% over holds 0.3-9 s. `finishtarget = quantized` then reaches `dsp/loop.dsp`, which rounds wlen to its own pick grid: `snappedWrapLen = ceil(finishTakeLen/anchorGridLenNow)*anchorGridLenNow`, `anchorGridLenNow = max(1.0, min(anchorGridBeats*beatLenNow, masterLen))`. That rounding is identity for power-of-two phrases; odd phrases (e.g. recorded_beats=3) are UNVERIFIED against it. `cmd/master_len` fallback must run whenever Link is not the length driver: nested in `if (g_link)` it never ran with NULL Link.

## First take owns tempo

- First (master-establishing) take OWNS tempo: `master_len` stays the raw write index; `deriveTempoQuant(seconds, anchor)` picks the INTEGER beat count 1..128 log-closest to `anchor` in `anchor/2..anchor*2`; the master-establishing branch passes `120.0` LITERALLY, never inherited Link session tempo (session-tempo anchoring: 0.817 s at mesh 73.80 -> 1/73.41 vs 2/146.8). Power-of-2-only errs 1.414x; integer counts land ON ~120 (<=1.09x at >=5 beats): 3.015s->6/119.42, 6.016s->12/119.68. Link-driven length must not pin `looperLen`/`MLB`/`recorded_beats` over an existing take: an 8-beat take folds against a 4-beat grid. Measure grid against `master_len_samples / recorded_beats`, never rounded `link.bpm`.

## Live recorded-beats pin

- Only `MLB` of the 3 recorded-beats pins is live (`dsp/effects_runtime_pre.dsp:20`): `block_size=64` gives `sliceLen` 12544 vs 24960 -> micro-repeat an octave too fast; `looperN/len` + `RECORDEDBEATS` INERT (nothing declares `looperN/len`, `audio_thread.cpp:785`; `beatsSafe` stays 16).

## Varispeed ratio

- `cmd/halfspeed`/`cmd/doublespeed` are APC NOTES 70/71 ch0 (never cc70/cc71) > `g_manualSpeedMul` (0.5/1/2) > `effSpeed`; `loop.dsp` in9 `manualSpeed`, in10 `foldNow` (raw SHIFT `freeXpose`): `manualSafe = max(0.1, abs(manualSpeed))`, `ratioClamped = clamp(effSpeed/manualSafe, 0.1, 8.0)`. Beat lengths use `ratioClamped`, never `speedClamped`: else `finishtarget` stops matching `snappedWrapLen` and the take doubles. `eff_speed` holds 0.5000/2.0000 punched, returns to 1.0000; release returns to the UN-PUNCHED playhead (fixed `2995660`).

## Dry vs SHIFT-resample take punch

- Dry take (`foldNext == 0`) latches `v = manualSafe` at `finishEdge` (1.0 at `armEdge`): `vBaked = v != 1.0`, `speedForTake = v / manualSafe`. SHIFT-resample take (`foldNext == 1`, sticky from `armEdge`) has the punch IN the captured audio (fold tap post-varispeed), read at LIVE punch alone (`vNext` forced 1.0 at `finishEdge`, `vBaked` false); never divide it back out (neutral 440 Hz; `kRateDecim=64` removal flickered `resyncCoeff`).

## Passthrough hiss #4

- Passthrough hiss (#4) is UPSTREAM of `fin`: offline null test (`tools/chain-render/`, `chain-null-test.yml`; float32 floor ≈ -152 dB) nulls piano/marimba/vocal/cello at -151.9 dB, ZERO added delay, master + cue identical; `pitchStage` removal bit-exact; microrepeat/filters/guitar-lofi true bypass; bitcrush.dsp NO true bypass (-113 dB, inaudible). ONLY inharmonic residue: ENGAGED=1 + FORMANT>0. WITNESSED offline (CI `38119023175`, 29 cases / 0 fail; `parity.sh` `engage_*`, `step=ENGAGED:0.0:96000` + `start=192000`): engaged tail -9.75 dB vs never-engaged at lag -129; released tail EXACT on record/inputfx/cue.

## SNAC cap 900 below 60 Hz

commit 8ed5946 body, verbatim

pitch: SNAC tracker sees below 60 Hz, gated

MAX_PERIOD 800 caps f0 at 60 Hz at 48 kHz. piano_low_A1 is A1 at
55.69 Hz, true period 861.9, outside the range, so the tracker
never sees it: dsp_cli --trk reports mean 1116.1 cents, worst
1667.3, and the trace wanders 450-780 with peakTau often 16.

Ceiling raised to 900 (f0 53.3 Hz). A period of 862 leaves 162 of
the 1024-sample window, 1.19 periods; that is enough, the file
locks at 59.7 cents mean, 824.6 worst.

LAGS_PER_STEP goes 48 -> 53 in the same commit. The sweep advances
one step per 64-sample block and must still finish in 17 of them:
1+17*48 = 817 > 800 and 1+17*53 = 902 > 900, so detection lands on
the same sample as before. Without it the sweep takes 19 blocks,
every detection window shifts 128 samples, and 11 of 19 files move
for timing reasons alone, which hides what the range change does.
With it, 14 of 19 are identical.

The new lags are gated, mirroring SHORT_LAG_STRICT_PERIOD:
LONG_LAG_STRICT_PERIOD = 800 is the characterized ceiling, and
everything that sets a threshold from the curve (rPeak, the global
CMNDF minimum, the raw-correlation peak) is computed over that
range only. A lag at or above 800 is reachable only when that range
shows no periodicity at all (refMin > kDiffAccept) and only through
a CMNDF minimum below kDiffStrict, never through a raw correlation
peak. cello_low_sulC_A2 (112.01 Hz, 2x period 857, the one file
whose octave-down lands inside the new range) is byte-identical:
no octave-down adoption.

Bare 900 without the gates is a large regression: oboe_mid_C5B5
376.5 -> 1760.8, vibraphone_mid_C5B5 165.3 -> 1441.0,
soprano_sax_high_C6 2.8 -> 1233.7, violin_high_sulE_C7E7
126.3 -> 1799.7.

piano_low_A1 renders at normrms=0.21, cents vs measured input f0:
  ncc     0.3832 -> 0.5655 (+12), 0.2831 -> 0.5109 (+19),
          0.2766 -> 0.5136 (+24)
  splices 294 -> 192, 575 -> 374, 859 -> 564
  cents   -0.9 / -2.7 / -1.7, was +1.1 / -1.7 / -1.2

Honest counter-number: glitch count on this one file moves the
other way, 24 -> 27 at +12 and 27 -> 28 at +19, 31 -> 29 at +24.
Every hit on it is a 0.25-0.31 first difference after normrms=0.21
scales a peak-0.0757 source about 30x, clustered at t=0.48-0.70 s
in the base render too, so the count sits on the threshold and a
large coherence win moves it either way. violin_high_sulE_C7E7
reads 7 -> 10 and 10 -> 14 glitches the same way, deltas 0.25-0.32.

9 EXACT cells unchanged: vocal_female_vibrato 0/21/52,
piano_mid_C4 1/3/2, marimba_mid_C5B5 4/5/5.

Zero added latency: still 17 sweep blocks, no buffer, and the gate
is a comparison over the already-computed CMNDF curve. Cost is 900
lags per detection instead of 800, +12.5% SNAC work spread over
the same 17 blocks.

## Energy gate falling edge

- Device trace (`docs/witness/transient-sweep/hf/device_extfreq_marimba72.txt`, binary `9917831613b209c3fc26a5ada919b40c`, `diag_extfreq_trace=1` for this run only): marimba_mid_C5B5 held note 72, `seconds=32 zero_raw=30`, so published pitch was zero in 30 of 32 s. Sample lines: `t=6479.700 raw=526.87 anchor=527.17 zone=527.17`, `t=6481.701 raw=562.39 anchor=279.52 zone=279.52` (anchor at half the raw reading). Commit `9465b917`.
- Model (`docs/witness/transient-sweep/hf/energy_gate_model.txt`, 3 ms one-pole of x squared, 35 ms hold above env > 1e-6, Python reproduction). Ready fraction per second, 0 to 9 s: full level `0.70 0.58 0.53 0.80 0.16 0.19 0.67 0.18 0.42 0.54`; device return level `0.05 0.00 0.00 0.10 0.00 0.00 0.00 0.00 0.03 0.00`.
- Floor sweep at device return level (ready 0.5 to 6 s): floor 1e-6 2%, 1e-7 8%, 1e-8 14%; silence (rms 3e-5) 0% at every floor. A lower floor is not sufficient alone: the marimba tail falls below any floor quickly.
- Mechanism: `holdLastGood` `fallingEdge > 0.5 -> 0.0` (`fd1e0f2e`). A1 excerpt, `docs/witness/a1-dropout/hv_base_marimba_m43.txt` vs `hv_hv_marimba_m43.txt` (time, published Hz): BASE `0.5000 526.4991`, `0.6000 0.0000`, `1.2000 0.0000`; HV `0.5000 526.4991`, `0.6000 526.1238`, `1.2000 526.1238`.

## Hold variant HV

- Candidate: `heldStep(prev) = ba.if(accept, freqHz, prev);` with `accept = ready & confident` unchanged. Not in the shipped tree.
- Device-return marimba, published pitch per block (`61cf7155` BASE, `cb2c02c3` HV): 56/56 blocks periodic for HV vs 2/56 for BASE.
- Corpus outputs, one DawDreamer HV process (one compile, then 34 corpus files, then 5 sines): 39 BASE and 39 HV outputs, all non-empty, `hv.done` rc=0. Manifest `docs/witness/hv-corpus/sha256.txt` (91 lines): full sha256 of the 5 sine wavs, `base.dsp` (`3f0184ab...`), `hv.dsp` (`b48d7282...`), the fr5 harness source and binary, `run_gated.sh`, and all 78 outputs. Marimba sanity: `base__marimba_mid_C5B5.txt` = `c68512d4...`, same as the earlier run.
- Gate run and NOT valid for HV: see #hold-variant-gate-run. The 168b38c rule (absolute 55.69 Hz accuracy) is the wrong test.

## 168b38c revert

- Gate (`docs/witness/pitch-lowhz-168b38c2/gate.txt`, first 30 lines): G1 sine 440/1000 lock d 0.249%/0.076% PASS; G2 sine 55.69 trk base 60.000 cand 55.691 (err 0.002%) PASS; G3 crotale 0.65 c (4212.67 to 4214.26), marimba_mid -7.03 c (530.75 to 528.60) FAIL.
- Cells that moved (trk base to cand, lock d cents): flute_high_C7 691.70 to 698.91, -16.32; marimba_mid_C5B5 578.31 to 590.83, -7.03; cymbal_inharmonic 61.22 to 1000.00, -0.63; piano_low_A1 0.00 to 55.28, 0.00; tamtam_inharmonic 82.62 to 83.53, 0.00.
- Split (`docs/witness/pitch-lowhz-split/gate_va.txt`, `gate_vs.txt`): both halves FAIL (`87d84970`). Reverted in `87ea7898`.

## 2093 root stage

- Tracker publishes 719 Hz for a 2093 Hz input (`docs/witness/stage-hunt-719/`). Offline, the lock output follows `dry*f(target)/ext` (`fb38a93d`).
- Candidate 934258b passes the sine and fails the crotale/marimba 5-cent gate: NOT admitted (`1f70fb25`, `b8c03682`; sources `docs/witness/pitch-2093-raw/lock-sub30/`).
- Its flute trill regression came from the wrong held note (nearest MIDI to the tracker, not the true 96): an octave-error fix. Corrected A/B in `docs/witness/pitch-934258b-flute-trill/` (`f30be9b5`).

## A1 window

- SNAC via `dsp_cli --trk` reads 59.7 cents mean on piano_low_A1 (55 Hz) after the MAX_PERIOD 900 change. The 59.7 figure is SNAC, not AC.
- AC tracker silent on A1 at baseline (`docs/witness/a1-dropout/old_a1.txt`, `af81b224`).
- Low-grid half (VA, `docs/witness/a1-dropout/va_a1.txt`, `3ffcf5ec`): energy gate open from 0.6 s, confidence stays closed until 6.2 s.

## Lock periodicity

- Offline (`docs/witness/transient-sweep/hf/offline_lock_periodicity.txt`, `9658a504`): 98-100% of blocks periodic with a constant ext pitch.
- Device sweep captures (`7a9ee998`, per-block spread `b53d14f8`): 18-27% periodic.

## Transient sweep

- 52 cases, 12 controls, octave-error rule (`docs/witness/transient-sweep/results.txt`, `3b4b0a0c`, `ff18b70d`).
- HF band check (`hf_check.py`, `result-corrected.txt`, `445f4bf3`, `69af8d7b`). The first pass used an attack-including baseline; its 25 dB below baseline claim is RETRACTED. Corrected: pre-attack silence 0-0.3 s, note window 0.5-5.5 s. Example, `t_marimba_mid_C5B5_n72_r1.wav`: 3500-8000 Hz pre -96.5 note -97.8 dB; 1000-3500 Hz pre -99.0 note -79.4 dB.
- Capture timing: source onset 0.00-0.02 s in the source appears at 0.38-0.44 s in the capture.

## MIDI 96 witness

- `docs/witness/midi96/` (`6e052c1b`): the shifter saturates above +16 st; 149.55 Hz not reproduced at +18.5 st.
- Device shift still unread: needs `shiftamountdiag` and `helddetnotediag` reads.

## Witness validity

- A capture counts only when its segment RMS is >=10 dB over a same-run silent control (`tools/loopback-witness/loopback-witness.js`). Unmeasurable captures are INVALID (`4e5a2e1e`). Search ceiling 8 kHz (`b1bebcdc`). Floor relative to silence (`09381015`). `--selftest` 7/7 (`docs/witness/loopback-witness-selftest.txt`).

## Live witness channels

- Host card 0 (Scarlett 18i8): 8ch playback, 20ch capture, 48k S32_LE. Play channel index 6 (`Line Out 07` = Headphones 2 L, the only one reaching the client AIR 192 ch-2 in). Capture index 1 (`PCM 02` = `Analogue 2`). `--scan` re-locates both.
- Return level ~-43 dB against the played level. f0 locks: piano C4 reads 263.7 Hz, +12 semis reads 527.5 Hz.
- DawDreamer offline gain for the same return level: 10^(-43/20) = 0.00707945784384138.

## Compile memory and CI

- VP10/VP15/VP20 (per-call tau variants) compiles ran 4.4 GB and restarted the host; killed by pid. VQ3 (`docs/witness/pitch-lowhz-period/vq3.dsp`) proposed, not compiled.
- `pitchtracker_ac.dsp` CI faust compile: ~7-16 min per run. Local faust 2.81.10 vs CI pinned 2.85.9. `tools/faust-pinned/` (`e1e51513`) holds `noalarm.c`, a local-only shim for the 120 s SIGALRM.
- x64 `home-fx-lv2-x64` target added in `bad5ecb`. Open CI plans: faust compile cache keyed by .dsp hash (`plan-ci-faust-cache`), docs-only build skip (`plan-ci-docs-only-skip`).

## Device binaries

- Stock binary md5 `2af0406bf6acd3a0f93edc94df7c3e40`. Last pitch witnesses: CI `9917831613b209c3fc26a5ada919b40c` hot-deployed to `/opt/aloop/aloop`.
- Netboot root is tmpfs: a power cycle restores the stock binary and drops every deploy, including the rollback copy (`d2b58671`). Persistence deferred until the HV gate picks a build (PRD `decision-reboot-persistence`).

## Hold-erase self-heal

- `kHoldEraseMs = 1000` (`apc_grid.h:19`): hold-erase clears `m_looperHasContent`. `!anyHasContent && m_masterLenSamples != 0` self-heal zeroes `cmd/master_len`, `cmd/recorded_bpm`, `cmd/recorded_beats` and runs `resetTempoAuthority()`.
- `loop.dsp` writes `wlenNext` only at FINISH, so `wraplen>1` is NOT proof of content (`m_looperWrapLenStaleAfterWipe`).

## dsp-cli usage

- Clean-tree before/after: `git archive HEAD effects/home/faust | tar -x -C /tmp/basesrc --strip-components=3`, then build with `-I /tmp/basesrc`.
- `--solad freq=` is REPORT-ONLY: output is byte-identical across values; it sets only `expect`. Pass the true source f0 or `cents`/`achievedSemis` mean nothing.
- `--pitch` latched onto 3844 Hz for a 132 Hz PSOLA render: pass `minhz`/`maxhz` around the expected value.

## Diag extfreq trace

- `diag_extfreq_trace=1` (`0ca2d8e`) prints `[diag-extfreq] t raw anchor zone` at 1 line/s. Off by default: set it for one run, then restore the config.
## Hold variant gate run

- Scratch run (`lowhz/lk`, the 168b38c `run.mjs` and `gate.mjs` on a BASE vs HV table, medians of nonzero blocks after 1 s, from `docs/witness/hv-corpus/`). The 168b38c table and results are kept as `table_168b38c.tsv`, `lock_results_168b38c.tsv`, `gate_168b38c.txt`.
- Sines 440 and 1000: identical BASE vs HV (0.000%). sine_55.69: BASE and HV both read 60.000 Hz (the sub-60 Hz floor), so G2 fails for both and measures the 168b38c gap, not HV.
- G3: crotale_high_C7 has no nonzero block after 1 s in BASE (NaN); marimba_mid_C5B5 moves 0.36 c. G4: 2 files moved (clarinet_high_C6B6, vocal_male_baritone_scale), none worse than 5 c. DECISION FAIL is not a verdict on HV.
- Files with no nonzero block after 1 s: BASE 23 of 34, HV 21 of 34. HV newly publishes vocal_melody_twinkle_CC0 (median 203.01 Hz) and vocal_tenor_operatic_PD (median 115.38 Hz).
- The median of nonzero blocks ignores zero blocks, so it cannot show dropouts. A valid HV gate needs per-file zero fraction and periodic fraction, plus full-level HV renders (none exist yet; the BASE full-level table is in `lowhz/out`).
- Admission rule for HV: no sine, crotale or marimba change above 5 cents; no moved file worse than 5 cents; zero fraction not higher than BASE on any file; device-return marimba stays periodic. The 168b38c rule (absolute 55.69 Hz accuracy) does not apply.
## Energy floor root cause

- Offline energy gate at device-return level (`docs/witness/hv-corpus/energy_ready_device_return.txt`; corpus wav times 0.00707945784384138, env = 3 ms one-pole of x squared, ready after 35 ms above the floor, window 1-6 s). Ready fraction at floor 1e-6 is 0.000 for 22 files: balloon_pop_transient, bassoon_low_C2B2, bells_glock_run_C6B6, crotale_high_C7, cymbal_inharmonic, glockenspiel_high_C7, guitar_pluck_C4B4, marimba_low_C2B2, oboe_mid_C5B5, piano_high_C7, piano_low_A1, piano_mid_C4, tamtam_inharmonic, trumpet_high_C6, trumpet_low_A3, tuba_run_C2B2, vibraphone_mid_C5B5, violin_high_sulE_C7E7, violin_low_sulG_G3B3, vocal_melody_twinkle_CC0, xylophone_roll_AM_C6B6, xylophone_run_C7B7.
- Their envelope p99 is below the floor: piano_low_A1 2.66e-8, balloon_pop_transient 2.52e-9, trumpet_low_A3 1.48e-7, vibraphone_mid_C5B5 2.49e-7, violin_high 2.01e-7, xylophone_run 3.43e-7, marimba_low 2.92e-7. Peak at return level -49 to -65 dBFS (piano_low_A1 -65.4).
- Idle AIR 192 input: telemetry `audio_peak.in` 0.0001 (about -80 dBFS). Floor 1e-8 leaves about 10 dB margin above idle, 1e-7 about 20 dB. Of the 21 files still silent under HV, floor 1e-8 gives 16 some ready time; balloon_pop_transient, crotale_high_C7, piano_high_C7, piano_low_A1 and violin_low_sulG_G3B3 stay at zero even at 1e-8. Idle noise has not been measured at the device by envelope, so the floor choice is unvalidated.
- Model caveat: vocal_melody_twinkle_CC0 is the one file the offline model gets wrong: ready 0.000 at floor 1e-6, yet its hold-variant render publishes (zero fraction 0.000). The render is the witness.
- Clarinet hold-variant stable fraction is 0.987 vs BASE 1.000 (`docs/witness/hv-corpus/zero_fraction.txt`): the one stability regression in the corpus.
- Variants for the floor sweep: `docs/witness/hv-floor/` (hv.dsp, hv_floor1e-7.dsp, hv_floor1e-8.dsp). Renders requested from the DawDreamer session; results not yet in.
- Device SSH: the netboot root is tmpfs, so the host key changes on every boot; ssh needs `-o UserKnownHostsFile=/dev/null` for the aloop device, not an edit of known_hosts.
## Energy floor sweep

- Renders (`docs/witness/hv-floor/`, DawDreamer fr6, one compile per variant, device-return gain 0.00707945784384138; sines and noise unscaled). Variants: hv (hold only), hv_floor1e-7 and hv_floor1e-8 (the aboveFloor line changed only). Sha256 manifest `sha256.txt`.
- Block-weighted, t >= 1.0 s, 1828 corpus blocks: zero fraction hv 67.29%, floor 1e-7 28.28%, floor 1e-8 10.78%. Stable fraction (nonzero, within 5 c of previous block): 28.28%, 59.90%, 74.18%.
- Noise controls (rms 3e-5 and 1e-4, 91 blocks each): published-pitch fraction 0.00% for all three variants. The lower floor does not trigger on idle-level noise.
- Sines: zero fraction 0.00% everywhere. Medians 55.69 Hz gives 60.0000 Hz in all variants (the 60 Hz tracker floor); 110, 220, 440, 1000 Hz read 108.83, 218.78, 438.85, 999.24 Hz unchanged.
- Per file against hv, frames both publish, within 5 c (`analysis_frames.txt`): marimba_mid 68% (f7 and f8), vocal_male 5%, vocal_melody 0%, vocal_female 37%, cello 24%, clarinet 59% (f7) and 49% (f8), vocal_tenor_operatic 68%, flute_high 100%, soprano_sax 96%, tenor_range 100%.
- Median pitch moves over 5 c with stability loss (`analysis_f8_vs_hv.txt`, `analysis_f7_vs_hv.txt`): vocal_male -920 c at f8 (-631 c at f7), vocal_melody -286 c (-272 c), vocal_tenor_operatic +303 c, vocal_female -6.8 c, flute_trill +37 c (+30 c), cello stability 0.973 to 0.703 at f8.
- Mechanism, marimba_mid_C5B5: all variants hold one value per note. At 3.4 s HV holds 560.21 Hz to the end of the file. Floor 1e-7 re-acquires 589.81 Hz at 6.0 s where HV keeps 560.21 Hz. The lower floor changes which pitch is acquired at each onset; which value is right is not established without ground truth, so the 5 c frame check cannot decide it.
- Defect class from this: a hold that never releases on a note change (HV at 6.0 s on marimba_mid). Needs a note-change witness with ground-truth note sequences, not medians.
- Not admitted. Next: per-note scoring against ground truth for the marimba and voice files, then a note-change release rule as a separate variant.
## Note-change synthetic test

- Input `docs/witness/note-change/note_change.wav`: 12 s, plucked sines at 440, 523.25, 659.26, 392 and 440 Hz, 1 s decay, source amplitude 0.5, device-return gain 0.00707945784384138. Ground truth in `note_change.truth.json`; scorer `score.mjs <variant>`.
- HV and floor 1e-8, both: 120 frames (0.1 s each), zero fraction 0.000, within 10 c on every note, release 0.1 s after each change, no stale frames.
- Clean tones do not reproduce the marimba stale hold (560.21 Hz kept at 6.0 s, `docs/witness/hv-floor/`). The stale hold needs the real marimba timbre or decay, so this test is a floor for correctness, not a discriminator between variants.
## Harmonic note-change test

- Input `docs/witness/note-change/note_change_harm.wav`: 12 s, four harmonic partials (1, 0.35, 0.15, 0.08; decay tau 1.2, 0.8, 0.5, 0.3 s), C5, D5 entering during the C5 decay, F5, then C5 after 0.3 s silence. Truth in `note_change_harm.truth.json`.
- HV and floor 1e-8, identical on this input: within 10 c C5 0.909, D5 1.000, F5 1.000, C5b 0.952; zero fraction 0.000; release 0.1 s; no stale frames.
- Neither the clean nor the harmonic synthetic reproduces the stale hold seen on real marimba_mid. The next discriminating input needs the real marimba partial ratios (inharmonic bars) and its amplitude envelope, not more harmonic tones.
## Inharmonic note-change test

- Inputs `docs/witness/note-change/note_change_inharm_freeFreeBeam.wav` (partial ratios 1, 2.756, 5.404, 8.933: uniform free-free beam modes, derived, not measured on a marimba) and `note_change_inharm_quoted1x4x10.wav` (1, 4, 10: commonly quoted marimba set, unverified). Same C5, D5, F5, C5 sequence as the harmonic test. Scores and medians in `inharm_scores.txt`.
- Free-free set, HV: C5 median 519.69 Hz (-11.8 c), D5 +5.1 c, F5 686.50 Hz (-29.9 c), F5 never within 25 c, so no release. Frames within 10 c: C5 4.5%, F5 0%.
- Free-free set, floor 1e-8: C5 -8.1 c, D5 +3.7 c, F5 +6.5 c, release 0.7 s, frames within 10 c: C5 77.3%, F5 59.1%.
- 1-4-10 set, HV: C5 516.22 Hz (-23.4 c), frames within 10 c 0%. Floor 1e-8: C5 -10.4 c, frames within 10 c 45.5%.
- The D5 and F5 medians stay within 7 c on the 1-4-10 set in both variants, so the bias is partial-dependent, not floor-dependent. The C5 bias is systematic and negative across both sets.
- Defect, measured: the pitch tracker biases inharmonic spectra by 8 to 30 cents. The floor 1e-8 variant reduces the F5 error and fixes its release on the free-free set but does not remove the C5 bias. Next: find which estimator stage (AC lag pick or refinement) produces the bias, offline, before any DSP change.
## Refinement start sensitivity

- Offline models of the tracker stages on the synthetic inputs (`docs/witness/note-change/refine_sim.mjs`, `refine_from_grid.mjs`, `refine_two_pass.mjs`, `cmndf_check.mjs`). Models use the DSP's one-pole correlation (10 ms) and three-point refinement; the coarse stage is replaced by a fixed start.
- Plain CMNDF, clean input, per segment: 0.1 c on the harmonic and 1-4-10 inputs, -16 c on the free-free input. The -16 c is the period-method limit for non-integer partial ratios; the 1-4-10 input has an exact period, so the DSP's -23 c there (HV) is not that limit.
- Refinement with an ideal start (true lag): K=1 gives -0.2 c, K=16 gives -2.4 c on 1-4-10. The refinement spread alone is not the cause.
- Start sensitivity, 1-4-10 input, C5: from 508.21 Hz (-50 c, the grid point below C5) K=16 gives -10.5 c; from 587.0 Hz (+199 c) K=16 gives -40.7 c and K=4 gives +132 c. The grid near C5 has no point at 523.25 Hz and steps of 1.5 to 2.5 semitones, so the coarse start is off by up to 200 c.
- Two-pass (K=16, then K=1): helps some starts (C5 from 508.21: -10.8 to -2.8 c) and not others (C5 from 587.0: -42.4 to -23.7 c). From 440.0 Hz the wide pass locks a sub-multiple on D5: -735.7 c one-pass and -721.8 c two-pass. A second pass is not a fix.
- Conclusion: the refinement's accuracy depends on the coarse start, and the wide window can lock a wrong peak. The fix is in the coarse-to-refine path (grid density, octave check, or a refinement that cannot lock a sub-multiple), not a second refinement pass. Any change needs DSP renders against all four inputs before admission.
## Per-block hill-climb refinement

- Model `docs/witness/note-change/hill_climb_sim.mjs`: streaming, one lag step per 64-sample block toward the 3-point correlation vertex, using the same three taps (L-1, L, L+1) and 10 ms smoothing as the DSP. No wide window.
- Starts within about 1 semitone of the true pitch (523, 508, 587 Hz for C5): harmonic and 1-4-10 within 0.3 c, free-free -20.6 c (the period limit, as in the CMNDF check).
- Starts 3 or more semitones away fail: 440 Hz (-300 c) gives -702 c (a sub-multiple lock), 641 Hz (+351 c) gives +1202 c on the harmonic input. The climb follows a correlation ridge into the wrong peak.
- Consequence: the coarse grid near C5 (steps of 1.5 to 2.5 semitones, no point at 523.25 Hz) is the binding limit. A climb fixes the bias only if the grid is denser. A denser grid adds coarse taps, which is the codegen-cliff risk in the Faust notes; compile time must be measured in CI before any change.
## Combined refinement decision

- Decision (delegated, 2026-10-18): no pitch-tracker change is pushed. A candidate must pass the offline model before any DSP edit, and none does.
- Model `docs/witness/note-change/combined_sim.mjs`: wide K=16 pass for the start, then per-block one-sample hill-climb on the three taps. Harmonic and 1-4-10 inputs sit at -5 to -7 cents from starts within 1.5 semitones and from most farther starts. Some starts still lock a sub-multiple: -700 to -717 cents on F5 and D5, from 440, 508 and 587 Hz starts.
- The sub-multiple lock is the failure that matters. The plain CMNDF avoids it because it takes the first minimum below threshold, not the largest correlation. A YIN-style first-minimum search would need about a dozen variable-lag taps, which is the Faust codegen-cliff risk recorded in AGENTS.md.
- Next step, not started: a dedicated tracker design with a first-minimum search, costed in taps and CI compile time, rendered on all four synthetic inputs and the corpus before any push.
## Live ground truth on the Focusrite loop

- Path: play a corpus wav out of host ch6 into the device's AIR 192 ch-2 input, shift+sustain latched, capture the device output on ch1. Raw outputs in `docs/witness/live-ground-truth/`. Witness `--lock <wav> <target> 6 --gain 1`.
- Gain matters. At the default 0.5, piano_mid_C4 captured at 2.4 dB over silence (INVALID). At 1.0 the same file gives 5.9 dB and stable hops.
- Trumpet A3 (source 220 Hz, target 59 = 246.94 Hz): measured 246.03 Hz, -6.4 c, 0 octave errors, valid at 15.1 dB.
- Soprano sax C6 (target 86 = 1174.66 Hz): measured 1198.74 Hz, +35.1 c, 0 octave errors, valid at 29.7 dB. Offline the tracker reads about 1029 Hz on this file, 30 c below its C6, and the lock shift follows that reading. The live error is the tracker bias carried to the output.
- Piano C4 (target 62 = 293.66 Hz): 19 valid hops at 294 to 298 Hz, about +6 c median. Whole-segment validity INVALID (5.9 dB), but the trajectory is consistent.
- Flute C7 (source 2093 Hz, target 98 = 2349.32 Hz): measured 718 Hz, -2051 c, OCTAVE ERROR. This is the 2093 Hz root defect on real sound: the tracker lands near a third of the true pitch.
- Piano C7 (2093 Hz): no stable detection, 3 valid hops, INVALID. Same region as the flute.
- Piano A1 (55 Hz): 1 valid hop, INVALID. Matches the A1 dropout.
- Use: the lock path is the product metric. Output error = tracker bias + lock residual, so a live run checks a tracker change end to end, without renders.
- Shipped-build validation over this loop (commit `9edb2e06`, pitchtracker `.so` md5 `5b97057`, aloop `9917831`): self-test 8/8 first. Round trip 259-266 samples (5.40-5.55 ms), inside the ~7 ms ceiling. Shifted targets prove the device is in the path, not a host self-loop: marimba C2 -> target 48 (130.81 Hz) read 130.76 Hz (-0.7 c) and trumpet A3 -> target 59 (246.94 Hz) read 246.07 Hz (-6.1 c, matching the -6.4 c archived above). Piano C4 level-matched to the marimba file's RMS (gain 1.59) -> target 60 read 262.25 Hz (+4.1 c) valid at 11.7 dB; at the file's own level it is INVALID at 8 dB, under the 10 dB rule.
- Run-to-run spread is the honest residual: marimba C2 -> target 36 (unshifted) read +18.4, +12.4, -20.8, -33.9, -18.8 c over five 4 s runs, and -52.1 c on one 6 s run, so the whole-segment verdict crosses the 50 c gate intermittently. Hop-level analysis of three kept captures says the sustained pitch is much better than that single number: median +5.0, +2.4, -0.3 c with 86-89% of voiced hops within 50 c. The whole-segment estimate picks one loud window and drifts; the witness now prints the hop-level median alongside it and the verdict semantics are unchanged.
- Corpus sweep on the same loop and build (13 single-note files, 6 s, gain 1, logs in `.gm/witness/sweep-shipped/`): cello A2 -> 45 read 110.00 Hz (+0.0 c), marimba C2 -> 36 read 65.70 Hz (+7.8 c), trumpet A3 -> 57 read 219.17 Hz (-6.6 c) - the low and low-mid single notes are the accurate region. Bassoon C2 -> 36 read +71.7 c on the whole-segment estimate but +1.3 c on hop median, the drift above in one number. Mid-high carries a real bias: soprano sax C6 -> 84 read 1067.91 Hz (+35.1 c), clarinet C6 +37.5 c, trumpet C6 +73.7 c; marimba C5 -> 72 read 1093.07 Hz (+1275 c, an octave error) and tuba C2 +101.9 c. INVALID (below the 10 dB rule at this level): oboe C5, piano C4 at its own level, violin G3, vibraphone C5.
- Reproducibility check: soprano sax C6 -> 84 read +35.1 c here against the +35.1 c recorded above, and trumpet A3 -> 59 read -6.1 c against the archived -6.4 c. Two archived ground-truth figures reproduced on the shipped build, so the loop and the metric are stable even where the absolute error is not.
- Attribution of the mid-high error, corrected - the measurements stand but the reading does not (see the REFUTED bullet below): offline tracker median against the target note: sax C6 -26.3 c, clarinet C6B6 -32.6 c, trumpet C6 -69.0 c, cello A2 +25.5 c, trumpet A3 +0.1 c. Live raw detector on the sax (`diag-extfreq`) read 1028.3-1031.5 Hz against a 1046.50 Hz target, so -30.1 c, and the live output on that same run read 1067.59 Hz (+34.5 c, hop median +31.2 c). Applying the correcting shift once would land on the target; instead the live error tracks the MAGNITUDE of the tracker error - sax +34.5 vs 30.1, clarinet +37.5 vs 32.6, trumpet C6 +73.7 vs 69.0 - a steady extra of about +4.5 to +4.9 c. Output error tracking the MAGNITUDE of the tracker error is exactly what ONE application looks like when the detector is biased - the lock trusts the biased reading and shifts by that bias, so output error = tracker error, one for one. The extra ~5 c is source detuning, not a second shift: the witness pre-note-on f0 puts sax C6 at 1056.56 Hz (+16.6 c) and trumpet C6 at 1053.50 Hz (+11.5 c) against the 1046.50 Hz label. So the fix belongs in the tracker, and rows `tracker-mid-high-bias-shipped` and `tracker-marimba-c5-octave-error` carry it.
- REFUTED (row `lock-shift-applied-twice`, closed stale, witness `.gm/witness/lock-shift-twice.txt`, sha256 `11333775efb9ff8eab1df9f28d0a5c8cbb6eda5d78e209823efc11c7f259f1d7`): the shift is applied ONCE. Two sine controls kill the doubling - 440.00 Hz locked to note 84 (1046.50 Hz, +15 semitones) reads 1046.55 Hz, +0.1 c, and 440.00 Hz to note 82 reads 932.55 Hz, +0.4 c; a doubled shift would read +1500 c and +1200 c. Offline, the committed multitranspose codegen with extFreqDet pinned to 1028.30 Hz on a 1046.50 Hz source outputs 1065.05 Hz, +30.41 c, exactly (target - detected). The "+4.5 to +4.9 c extra" is source detuning the attribution assumed away: the witness's own pre-note-on f0 gives soprano_sax_high_C6 1056.56 Hz (+16.6 c) and trumpet_high_C6 1053.50 Hz (+11.5 c) against a 1046.50 Hz target, and a pure 1046.50 Hz sine locked to 84 reads +33.2 c, so the live detector reads -33.2 c at C6 and the lock carries that single tracker bias to the output. The mid-high error is tracker bias, one for one; the fix belongs to `tracker-mid-high-bias-shipped`, not to the shift path.
- Cross-check by an independent renderer (DawDreamer libfaust 2.85.9 JIT, gain 0.00707945784384138, 4800-sample blocks, median of nonzero block-end Hz from t >= 1.0 s) against the offline figures above (gain 1.0, per-100 ms tracker output): soprano sax C6 agrees, -26.7 c against my -26.3 c, and it also agrees with the live detector at 1028.3-1031.5 Hz, so the sax line is confirmed by three routes. Clarinet C6B6 does NOT agree (+101.2 c against my -32.6 c) and trumpet C6 gave no nonzero block at their gain, matching the archived hv-corpus zero fraction of 1.000 for that file. Both differences are protocol, not tracker: gain, which frames count as voiced, and the fact that C6B6 is a run rather than a held note. Only the sax line is cross-confirmed, and it is the one the doubled-shift reading rests on.
- Reference check on the corpus labels (rows `tracker-marimba-c5-octave-error` and `tracker-mid-high-bias-shipped`): the labels are not equally trustworthy. Power-averaged FFT with a harmonic test puts soprano sax C6 at 1051.51 Hz (+8.3 c vs C6), clarinet C6B6 at 1047.71 (+2.0 c) and trumpet C6 at 1048.33 (+3.0 c), so the C6 references are sound and the mid-high bias is real tracker error, not reference error. By contrast marimba C5 peaks at 558.92 Hz, +114.2 c above its C5 label of 523.25 (my independent per-window median gave 567.31, +140 c), so C5 numbers must cite their reference - against the file's own peak the shipped tracker is within about 6 c and never jumps an octave, which is why the live 1093 Hz is downstream of the detector rather than a detector octave error. My per-window median over the same files: sax 1052.13 (+9.3 c), trumpet C6 1048.63 (+3.5 c), clarinet C6B6 1049.63 (+5.2 c), cello A2 111.50 (+23.4 c), vibraphone C5 590.81 (+210 c), oboe C5 1114.81 (a partial, unusable) - the two methods agree on the C6 files to within a few cents. Cello matters: its apparent +25.5 c offline tracker error is almost entirely label error, since against its true 111.50 Hz the tracker is within about 2 c. So judge every no-regression file against its measured pitch, not its label.
- Arithmetic of the lock, worth keeping: output error against the target equals source/detected. Sax: source 1051.51, detected 1030.46 -> 1067.9 Hz, +35.1 c against the 1046.50 target, matching the +34.5 c measured live. So the shifter is exact given the detector and every cent of the live error is detector bias - the fix is to make the detector read the true pitch, not to touch the shift path.
## 2093 Hz root: the tracker ceiling

- Cause: the coarse grid in `pickFundamental` tops out at 1581.12 Hz (lag 30), and `kExtFreqDetMaxHz` clamps at 1500 Hz. Any input above that can only be read at a sub-multiple.
- Offline (`docs/witness/live-ground-truth/ceiling_sim.mjs`, normalized correlation, first local maximum above 0.85, same frames): with the DSP's lag floor (30), flute C7 reads 1072.9 Hz (-1157 c) and piano C7 reads 1057.9 Hz (-1181 c), both within 25 c on 0 frames. Trumpet A3, soprano sax C6 and piano C4 are unchanged.
- Lifting the floor to lag 11 (about 4364 Hz): flute C7 reads 2146.1 Hz (+43 c) and piano C7 reads 2112.8 Hz (+16 c, 35% of frames within 25 c). Others unchanged.
- Live (lock witness, flute C7 target 98): 718 Hz, a third of the true pitch, the same ceiling effect through the coarse grid.
- Threshold is not the cause: thresholds 0.5 to 0.85 give the same picks (`threshold_sim.mjs`). First-minimum (CMNDF, all lags) gives 2147.6 Hz on the flute, so the true pitch of this corpus file may be about 2147 Hz, sharp of the C7 label.
- Fix needs more than a constant. Raising the grid also needs the refinement window (`refineFreq`, K=16) scaled to the lag: at lag 11 to 30 a fixed K=16 clamps to L0 = 18 and refines the wrong peak. The clamp in `kExtFreqDetMaxHz` (1500 Hz) would also need lifting, and that clamp was deliberate (`defect-lock-above-1500hz-clamp`).
- Next: a candidate with the grid extended and a lag-scaled refinement window, rendered on the high-register corpus files (flute_high_C7, piano_high_C7, crotale_high_C7, glockenspiel_high_C7, xylophone_run_C7B7) before any push.
## Ceiling candidate (staged, not admitted)

- `docs/witness/pitch-ceiling/pitchtracker_ac_ceiling.dsp`: grid extended from 1581 Hz to about 4.3 kHz with 19 new candidates (ratio 1.0545, the grid's existing spacing), each high candidate read through `corrAtLagVarTau` (rwtable taps, tau 0.02), the rawFreq clamp raised to `maxRawHz` = 4200 Hz. Promotion (`reachable2/3`) still uses `maxTrackHz` = 1500 Hz. Parentheses balance; not compiled here.
- Renders requested from DawDreamer: candidate on the 34 corpus files, the 5 sines and the four synthetic inputs; base on the four synthetic inputs (corpus base is `hv-corpus/base__*.txt`). Admission rule: no moved file worse than 5 cents, no zero-fraction increase, high-register files gain pitch.
## Ceiling candidate result (not admitted)

- Renders (`docs/witness/pitch-ceiling/`, comparison `compare_vs_base.txt`): candidate against base on the 34 corpus files, device-return gain.
- Flute C7: median 691.7 Hz to 2236.1 Hz. The first-minimum estimate gave 2148 Hz, so this is a large improvement but about +70 cents off it. Flute trill: 1074.8 Hz to 1995.5 Hz.
- Runaway: cello_low_sulC_A2 (111.8 Hz to 4200.0 Hz, +6277 c) and vocal_male_baritone_scale (172.8 Hz to 4200.0 Hz, +5524 c). The new raw clamp lets low-confidence high candidates settle at the clamp.
- No gain on piano C7, crotale, glockenspiel or xylophone run: zero pitch at device return, as in base.
- Not admitted. The candidate needs a confidence gate for candidates above 1500 Hz, so that a high candidate cannot win on voice and cello material. That gate is the next design step.
## Runaway probe: normalization is not the cause (offline)

- `docs/witness/live-ground-truth/runaway_probe.mjs` and `norm_probe.mjs`: first local maximum above 0.85 over lags 11 to 900, plain 1024-sample window. High-pick fraction (lag under 30): cello 0.5%, vocal_male 4.6%, flute 88.7%, piano C7 77.3%, sax 0%, trumpet 0%, piano C4 1.3%.
- Geometric normalization (divide by sqrt of both energies): cello 0.9%, vocal_male 5.3%, flute 88.7%, piano C7 80.2%. No change in the runaway picks, so the DSP's one-sided normalization is not the cause.
- The offline model does not reproduce the DSP runaway. The DSP smooths the correlation with a 0.02 s one-pole (candidates at or above 700 Hz) and checks only the coarse grid, not every lag. Next, model that smoother and grid exactly before any candidate change.
- The candidate (`pitch-ceiling`) stays unadmitted: cello and vocal_male still run away to the 4200 Hz clamp in the DSP renders.
## Latency ledger (partial, means-transpose-latency-floor)

- Lock path: `lockDelayMs = 80.0` (`effects/home/faust/multitranspose.dsp:70`), `lockDelaySamples = 3840` (`:71`), consumed by `inLockWarmup = sinceAttack < lockDelaySamples` (`:80`). This gates the lock voice during its first 80 ms after an attack. It is the largest fixed term on the lock path, and it is the lead-in that the lock witnesses measure (about 0.3 s of unpitched output on piano C4).
- Release hold: `engageReleaseHoldS = 0.06` (`multitranspose.dsp:68`, used at `:106`). A counter for the engaged state, not a signal delay.
- Block: `block_size = 64` (`config/aloop.conf`); ALSA period 64, buffer 256, start threshold 64 (AGENTS, Audio thread and ALSA).
- Telemetry (live UDP 4445, 2026-11-05): `latency_bias_samples` 419.4, `alsa_roundtrip_samples` 355.4, `latency_trim_samples` 0.0, xruns 0. The 323.3 / 259.3 readings (2026-10-18) are stale and superseded. The current device binary is the held netboot build, so this is not a period*2 measurement.
- On that held build: idle bias 419.4 samples = 8.74 ms, engaged +127 samples, base end-to-end 546.4 samples = 11.38 ms (~2.00 ms worse than the stale 9.381 ms). The idle bias alone exceeds the AGENTS.md "~7 ms must never grow" non-exempt budget; engaged wet-effect latency is exempt. This is a measurement of the held build, not a new latency addition. Hot-deploy the period*2 binary and re-read `alsa_roundtrip_samples` before claiming a gain (PRD `latency-idle-bias-exceeds-7ms-on-held-build`).
- LP filter criterion B (heclgang/mc420-lp-B-fixed-frequency-witness v1, dispatch 1793921287645-1197-b87b4379ce02c73b): stopband octaves whose upper tone <= 3200 Hz (<= 0.067*SR) pass the unchanged LP12 -12+-1 and LP24 -24+-1 dB/oct bars at LPCUT 0.2/0.3/0.5. Above ~3.2 kHz the slope deviates regardless of cutoff (0.2 LP12 3200-6400 -12.8435, 6400-12800 -15.8812; 0.2 LP24 3200-6400 -30.2892; 0.7 LP24 6400-12800 -31.7657) from the bilinear-transform zero near Nyquist. The fc-relative 2fc..8fc domain still fails at 0.5 LP24 (1.08 dB) and 0.7 both slopes, so B is stated in absolute-frequency terms with bars unchanged; no threshold was lowered.
- Pre-registered pass/fail line for the period*2 hot-deploy (DawDreamer dispatch 1793921444806-1204-dd4ba92ae35675f4, a prediction from the 419.4/355.4 live reading and the "playDelay tracks buffer - period" model, NOT a measurement): period*4 (256) -> period*2 (128) at N=64 should drop playDelay 128 samples -> idle bias 291.4 smp = 6.071 ms, end-to-end 418.4 smp = 8.717 ms, gain 2.667 ms. The minimum drop to get idle under 7 ms (336 smp) is 83.4 samples; 96 -> 6.737 ms and 84 -> 6.987 ms pass, 64 -> 7.404 ms fails. If the re-read shows less than ~84 samples of reduction, PRD `latency-idle-bias-exceeds-7ms-on-held-build` cannot close on its own acceptance text.
- Compute-profile caveat (kernel 2 v2, BLOB a6f4747c2b9fc324b36b7750d7fdbc1445a0a7d25a110f12793af48cbe6fd0f1): AloopEffectDsp exposed 17 audio-rate inputs and 0 UI zones, so the 43.2163 us/block Faust figure is a DEFAULT-STATE measurement, not a proven worst case (control state lives in input signals, not sliders). Doubling it gives 188.74 us of 1333 us = 14.2% of the per-block budget, so DSP compute is still not the bottleneck. The 102.31 us total is likewise default-state.
- Hot-deploy witness 2026-11-05T23:35Z: CI run 42127715534 (b210ed41) sftp'd to /opt/aloop/aloop, md5 3dcb7e4e45b88a1879a2611dc0b82068 matched local, one rc-service aloop restart. Pre-deploy 419.4/355.4/xruns 0 -> post-deploy settled 190.9/126.9/xruns 1, peers 1, bpm 120. Idle bias now 3.977 ms, engaged end-to-end 6.623 ms. Observed drop 228.5 samples, above the pre-registered >=84-sample pass line and larger than the predicted 128. One startup xrun remains, so the PRD stays open on its xruns 0 acceptance.
- Model correction (DawDreamer dispatch 1793921985987-1223-90a7bd3ffe73bed4): the decomposition `bias = N + roundTripEst + trim` is confirmed EXACTLY on both sides (419.4 = 64 + 355.4 + 0; 190.9 = 64 + 126.9 + 0), so N and trim never changed. The pre-registered 128-sample point estimate from "playDelay tracks buffer - period" is FALSIFIED: observed 228.5 samples is 1.79x it, and the predicted 128 was only 56% of the actual gain. Future predictions must not assume 128.
- >=20 min read-only xrun/phrase soak (esp, END 2026-11-06T00:03:06.099Z, 1322 s): xruns 1/1/1/1 growth 0, rate 0.0 per 5 min; 4445 1320 samples 0 no-reply gap 0.0%; bpm/phase_err/eff_speed spreads 0.0; peers=0 samples 0; Pi beat_mark.beat 665.78357 -> 3303.67026 with 0 backwards and resample_chain.samples monotonic; ESP beat 16073.969 -> 18709.807 with 0 backwards, SPP 16383.75 crossing 23:43:20.559Z -> 23:43:42.841Z monotonic across; ESP metro late_mean_us ~230.3. See .gm/witness-out/xrun-phrase-soak-20261105.txt. Standing owner decision 301f3aa4 (xrun rate <1 per 5 min) is met; the literal xruns 0 acceptance of latency-idle-bias-exceeds-7ms-on-held-build was superseded by the owner's answer in this session: apply standing decision 301f3aa4 (xrun rate <1 per 5 min, measured 0.0). Row closed resolved; no further restart requested.

- Engaged free-transpose stage: 128 samples = 64 from `DUBFX_BS` block buffering (`effects/home/faust/pitch_ffi.h:24`; `dubfx_pitch_tick` emits `outBuf` one 64-sample block late, `pitch_ffi.h:35-43`) plus 64 of SOLA read lag (`INITIAL_READ_OFFSET_DEFAULT`, `effects/home/faust/soladSnacOctaver.h:251`; the read head sits at `m_wr - offset`, `:145-146` and `:487`). Derived form: engaged latency = 63 + gap, so 127 at gap 64. Raw data: `docs/witness/solad-read-lag/`.
- Offline proxy for gap is `--solad gapMean` (`tools/dsp-cli/dsp_cli.cpp:894`), 34 corpus files x semis {0, +7, -5}, `normrms=0.21`: semis=0 gapMean 64.00 with 0 splices, 0 emergency, 0 clamped; semis=+7 gapMean 301.82 with clamped 9317254; semis=-5 gapMean 3351.66. 667 glitches total at `threshold=0.25 minGapMs=5`.
- Three latency candidates measured and REJECTED (offline, device unavailable). `INITIAL_READ_OFFSET_DEFAULT` 64->48: gapMean 48.00, but 5 files gain a glitch once the `m_warmup = SNAC_WIN = 1024` boundary step is excluded (`flute_trill_high_C7|+7 6->7`, `glockenspiel_high_C7|-5 1->2`, `marimba_low_C2B2|-5 0->1`, `marimba_mid_C5B5|-5 0->1`, `violin_high_sulE_C7E7|+7 12->13`) and clamped rises on 33 files. 64->32: 4 files regress (`flute_trill_high_C7|+7`, `bells_glock_run_C6B6|+7`, `tuba_run_C2B2|-5`, `xylophone_roll_AM_C6B6|-5 16->19`). `kUpshiftLagPeriods` 1.5->1.0 (`soladSnacOctaver.h:256`) cuts semis=+7 gapMean 301.82->22.81 but doubles clamped to 17564843 and collapses achieved pitch on 27 files (`bassoon_low_C2B2` 729.57->487.44 Hz, the unshifted value), so the cut is bought by destroying the shift.
- `DUBFX_BS` is not a knob: the SNAC sweep steps on `BLOCK=64` (`snacPeriodTracker.h:14`, `:68-69`) and `soladSnacOctaver.h:116` calls `stepSchedule(n)` once per `processBlock`, so a 32-sample chunk double-steps the sweep.
- ALSA `buffer_size` `period*4` -> `period*2` shipped in 0ec885bd (2026-10-26, `src/dsp/audio_thread.cpp:558`). The live 2026-11-05 reading above is from the held netboot build, not the period*2 binary, so the lever's device effect is still unwitnessed. Hot-deploy the period*2 build and re-read `alsa_roundtrip_samples` before claiming a gain.
## Runaway root cause: duplicate integer lags at the top of the grid

- Model `docs/witness/pitch-ceiling/dsp_grid_model.mjs`: streams the DSP's grid taps sample by sample (one-pole 0.01 s or 0.02 s smoothing per candidate, lag = int(SR / f), first local maximum above 0.85 in descending-frequency order, 20 Hz highpass). Reproduces the runaway on the shipped candidate: top candidate 4109.64 Hz picked in 67% of cello blocks and 72% of vocal_male blocks.
- Cause: at 48 kHz the top grid points collapse onto the same integer lag. 4333.61 and 4109.64 Hz both give lag 11, 3897.24 and 3695.81 Hz both give lag 12, and 2834.51 Hz duplicates its neighbour. The local-maximum test uses >=, so two candidates on one lag tie and pass.
- Dedup model (`dsp_grid_model_dedup.mjs`, drops the three duplicate-lag candidates): cello high picks 0.000, vocal_male 0.037, flute 0.947 unchanged, piano C7 0.079 unchanged, trumpet and sax 0.000.
- Candidate `docs/witness/pitch-ceiling/pitchtracker_ac_ceiling_dedup.dsp`, generated by `gen_ceiling_dedup.mjs` from the shipped tracker: 54 candidates, parentheses balanced, not compiled here. Renders are the next step before any admission.
## Live transient sweep, three more sources (2026-10-19)

- Raw outputs: docs/witness/live-ground-truth/sweep/. Full gain, target two semitones above source.
- Guitar pluck C4 (target 62, 293.66 Hz): settled at 292.37 Hz, -7.6 cents, 0 octave errors, valid at 23.4 dB. The first second publishes 4 to 7 kHz junk after the attack (4404 to 7049 Hz), so the onset octave error is present on guitar too.
- Vibraphone C5 (target 74, 587.33 Hz): INVALID at 9.9 dB over silence. It publishes 530 Hz, then 6.1 to 7.1 kHz junk after the attack.
- Violin C7 (target 98, 2349.32 Hz): INVALID at 6.1 dB. It settles near 2080 Hz for most of the note, and the same 6 to 7 kHz attack junk appears.
- Reading: the attack-junk defect is not piano-specific. It appears on guitar, vibraphone and violin. The validity rule rejects vibraphone and violin at this level, so their pitch numbers are not measurements.

## Shipped builds

- `ffaa83d`: 1274080 B, md5 `170f0ee76b1ff9390a0a6f56354c5f43`, CI `38130094189` (audience gate snapped). `d316e22` (1273936 B) is the `/opt/aloop/aloop.prev-inputroute`-era baseline. Input-routing build `0947f3a`+`9cdcae0`: 1274544 B, md5 `27d9a864a69bc204425b2226e0c97b47`, CI `38123683795`; control WITNESSED, audio still blocked on clean ingress.

## Effect parity

- Effect parity (#3), fixed `a9ae078`, deployed; CI `38117216623`: 24 cases, 21 gated, 0 fail. `record_vs_cue` is exact, and the regress rows catch the un-fix.

## Host build limits

- Host device build, 2026-11-22 (rule in AGENTS.md): cmake 3, ninja and faust 2.81 present; ALSA and pkgconf extracted without root. Faust pre-generation 55-100 s, the cold first configure 579 s = 9.6 min (Ableton Link fetched with submodules, cached after), compile and link 197-245 s at `-j2`; the S6 full `build-device.sh` window (faust, configure on the cached fetch, compile, link) took 441 s. glibc 2.34+ made `SIGSTKSZ` a runtime value, fixed in `src/host/lv2_host.cpp` with `kWatchdogAltStackBytes`.

## ENGAGED latch

- `engagedZone` written 1.0 and never cleared left the pitch stage engaged for process life after one mod-wheel touch: a permanent 128-sample (2.667 ms) latency plus an open FORMANT hiss path. Fixed `76350bd`; the else-branch costs one 128-sample discontinuity at disengage.

## Latency bias

- `latency_bias_samples = N + roundTripEst + trim`, from `capDelay + playDelay + N` averaged over 4 s (never a fast EMA). Resample (SHIFT) bias is derived: `round(D_dry*(1-f) + (2*blockSize + L_chain)*f)`, `f` = mean `combinedFold` over the take, `L_chain = 128*engagedFraction + 128*shiftFraction`.

## Lock shift applied once

- REFUTED `5e36cfa1` (row `lock-shift-applied-twice`, status stale, witness `.gm/witness/lock-shift-twice.txt`): the lock shift is applied exactly once. A 440.00 Hz sine locked to note 84 reads +0.1 c and to note 82 reads +0.4 c, where a doubled shift would read +1500 c and +1200 c. The claimed extra +4.5 to +4.9 c is source detuning: the pre-note-on f0 gives soprano_sax_high_C6 +16.6 c and trumpet_high_C6 +11.5 c against the 1046.50 Hz target, and a pure 1046.50 Hz sine locked to note 84 reads +33.2 c, so the live detector is -33.2 c at C6 and the lock carries that single tracker bias to the output one for one. The earlier attribution of mid-high error to a doubled shift (`246c9d9f`, `fac8896f`) is dead; the fix belongs in the tracker.

## Corpus pitch reference (labels are not ground truth)

- `docs/witness/corpus-pitch-reference.md` (sweep `4acd1333`) records a measured spectral peak per swept file with harmonic margins; score against it, not the filename note. Files whose peak is nowhere near their label include `bassoon_low_C2B2` (label 65.41, peak 486.70, +3474.5 c), `tuba_run_C2B2` (65.41 / 496.50, +3509.1 c), `trumpet_low_A3` (220.00 / 1091.84, +2773.4 c) and `violin_low_sulG_G3B3` (196.00 / 394.71, +1211.9 c). Per-window medians (`11ab5e91`): sax 1052.13, trumpet 1048.63, clarinet 1049.63, cello 111.50 (+23.4 c against its label, mostly label error), vibraphone 590.81; oboe reads a partial. C6 labels are sound (+2 to +8 c); C5 reads 114 c low, so C5 numbers need their reference named. Output error against the target equals source/detected, so all live error is detector bias.

## Confidence gates

- `confidenceGate = 0.85` (`multitranspose.dsp`) gates re-tracking only; `updateContinuity` uses window `min(2p+128, SNAC_WIN)` and the best r over ±6%: `confidence()` >=0.50 on 96.3% of real-audio blocks with a good lock.

## Refine spread is lag-proportional (archive#refine-spread-lag-proportional)

- `dfd4871a`: a 3-point parabola fitted at +-K around a lag sitting d samples off the true period returns a vertex biased by about d*(1 - x*cot(x)) with x = pi*K/period, so the bias grows as (K/period)^2. The old fixed +-16-sample window spanned about 70% of a period at C6, where the period is 46 samples. Measured offline (pinned flags, 64-sample blocks, 34-file corpus, gain 1.0, median of voiced frames from t>=1s, scored against each file's own measured spectral peak): soprano_sax_high_C6 -34.2 -> -3.2 c, clarinet_high_C6B6 -36.2 -> -0.5 c, trumpet_high_C6 -73.4 -> -6.8 c, cello_low_sulC_A2 -0.4 -> -0.4 c.

## Granulator live-ring witness

- Fresh-boot granulator test (`.gm/witness` via /tmp/gran3.js): A_dry in=0.3615 out=0.3042; B_gran_latched_nokey in=0.1054 out=0.0938; C_FIRST_note48_granular in=0.2627 out=0.2253; D_FIRST_note48_granular_2 in=0.3405 out=0.1650; E_released in=0.2157 out=0.1829. Loop health: Pi audio_peak.in 0.0001 -> 0.2542, peakOut -> 0.2643; Scarlett input capture ch04 = 0.8883, ch05 = 0.2961 against a ~0.00003 noise floor before the fix. Netboot reachability check on the same run: lease e4:5f:01:53:f0:ef at 192.168.137.132; ping, tcp/22 and tcp/9401 all answer; udp/4445 telemetry returns live JSON with xruns=0.

## Witness metrics: hop-level median

- `1da2e1a3`: the whole-segment estimate picks one loud window and drifts - marimba C2 against target 36 (unshifted) read +18.4, +12.4, -20.8, -33.9, -18.8 c over five 4 s runs and -52.1 c on one 6 s run - so judge a run by the hop-level median instead: +5.0, +2.4, -0.3 c with 86-89% of voiced hops within 50 c on three kept captures. `tools/witness-summary` parses the loopback logs; it records `NOT_DETECTED` as its own verdict (`c4fe3b08`), parses the octave-jump list (`fbbb6bc5`), and CI checks it on every push (`187fb6ab`).


## Vocoder and formant layer

- Surface: `GrainFormant` (`effects/home/faust/grainFormant.h`) is the ONLY vocoder/formant layer;
  `soladSnacOctaver.h:88` maps `FORMANT` (octaves, -3..3) to `setFormantFactor(powf(2,d))`, clamped
  0.5..2, and mixes dry/grain at `kFormantMixCap=0.6`. No second pitch estimate exists for it: it
  reads `m_lastGoodPeriodF` from the same SNAC tracker as the transpose.
- Measured with `tools/formant-lab/` (`measure-formant.py` drives `dsp_cli --solad`,
  `formant_meter.cpp` reads wavs): 34 corpus files x semis {-12, 0, +12} x dial {-1, 0, +1}, steady
  middle 60%, ENV = log2(centroid/dry centroid), ECS(d) = ENV(d)-ENV(0).
- Before -> after (median over 204 cases): |ECS(-1)| 0.079 -> 0.504 oct; |ECS(+1)| 0.717 -> 0.713;
  SEE |ECS(d)-d| 0.896 -> 0.437 oct; |L| = |20log10(rms(d)/rms(0))| 2.72 -> 0.37 dB median and
  9.45 -> 4.12 dB worst; dAM +0.06 -> +0.00 dB; dRIPPLE -1.89 -> -0.26 dB.
- Fixes: (1) mix now tracks the OCTAVE deviation `log2(fm)`, not the linear `|fm-1|`, so the dial is
  symmetric (before, -1 got 0.29 mix against +1's 0.60); (2) equal-power dry/grain normalisation
  `1/sqrt((1-mix)^2+mix^2)` (the two paths are phase-incoherent whenever fm != 1, so a linear
  crossfade dipped ~2.8 dB); (3) mix is additionally bounded by `|log2(fm)-log2(scale)|`, so the
  layer is not blended in where its envelope already matches the dry path (dial -1 at -12 semis,
  dial +1 at +12 semis: now exactly 0.000 oct and 0.00 dB). Zero added latency; identical at fm=1.
- PRE-REGISTERED GATE M1 monotonicity is DEGENERATE and unmeetable as written: the ideal
  displacement is `d - semis/12`, which is 0 for 68 of 204 cases (semis=-12/dial=-1 and
  semis=+12/dial=+1), where the correct answer has no sign. Over the 136 non-degenerate cases
  monotonicity is 0.971 (was 0.784 before, over the same 136).
- OPEN: worst-case |L| 4.12 dB (gate 3.0) on soprano_sax_high_C6 and clarinet_high_C6B6 at dial -1.
  The grain layer's own gain there is ~0.34, i.e. grains emitted at a tracked period that is not one
  source period cancel at the hop -- a TRACKER defect leaking into the layer, not a mix-math defect.
  Not masked with a wet-path AGC: that would restore the RMS while leaving the cancellation.
- **v3 tracker gate: FAILED, not admissible** (Kaggle, one process, 34 corpus files plus 3 sines,
  EXIT 0, peak RSS 20,224,912 kB = 20.2 GB on a 31 GB notebook, so the 16 GB memory wall is gone).
  Against the pre-registered T1..T5: T1 PASS (median |cents| 4.5, gate 20.0); T2 FAIL (1 octave
  error, gate 0 -- sine_2093 settles at 719.3986 Hz, -1848.9 cents, the 2093 register collapsing on
  a pure sine); T3 FAIL (crotale_high_C7 publishes no settled value; marimba publishes 560.7418 Hz,
  +3.4 cents); T4 partly unmet (cello +0.8 passes; piano_mid_C4 publishes nothing so its 25-cent
  budget cannot be confirmed; trumpet_low_A3 is unscoreable because its measured peak is a 5x
  partial); T5 not evaluated (no shipped-tracker baseline in that run). No threshold was adjusted
  after the render. Two things T1 hides: only 7 of 37 inputs were scoreable and 23 of 37 produced no
  voiced settled block at all; the scored mid-high readings that do exist are bad (soprano_sax_high_C6
  -31.1 cents, clarinet_high_C6B6 +96.8 cents). Do not resurrect v3 without fixing the 2093
  register; see archive#8df2e2c-above-1000-hz. 23 of 37 silent is itself an open question on the
  gate's gain convention.

## Trumpet A3 extended sub-multiple test (archive#trumpet-a3-extended-submultiple)

Same method as the corpus pitch reference (16384-sample non-overlapping Goertzel windows, power
summed, log grid 40-4000 Hz at 0.5 percent steps), sub-multiple test extended from /2../4 to /2../8.
On trumpet_low_A3 (sha256 1868998cad05cdbbf5f13608e188632d57c8d553b216382ef62e8a4e52dd668a,
4.19 s, the whole file) it reproduces the reference peak of 1091.84 Hz exactly. Only peak/5
(218.368 Hz) lands in 200-240 Hz; its local maximum is 218.40 Hz at -60.1 dB, which is 19.1 dB
below the peak and +23.0 dB above the 200-240 Hz band floor. 19.1 dB is outside the documented
12 dB margin, so no sub-multiple clears and the file stays excluded. The harmonic ladder at
218.40 Hz is complete: H1 -60.1, H2 -47.9, H3 -47.5, H4 -42.3, H5 -41.2, H6 -40.0, H7 -42.9,
H8 -45.7 dB, H6 strongest, no partial below band floor + 12 dB. The device reading of 218.97 Hz
is +4.5 c against that fundamental, so the tracker hears it and the reference cannot certify it.
This excludes 1 file but names a method gap that also covers bassoon_low_C2B2,
violin_low_sulG_G3B3 and oboe_mid_C5B5: 8 of 34 corpus files are scoreable today.
Witness .gm/witness/trumpet-a3-extended-submultiple.txt.

## Low-frequency correlation tau A/B (archive#lowfreq-corr-tau-ab)

Kaggle heclgang/lowfreq-corr-tau, A = e5572527 (corrAtLagVar tau 0.01 s) versus B = 98ed9068
(0.02 s), same inputs at corpus gain. sine 65.55: A +2.9 c, B +1.4 c. sine 69.75: A +1.0, B +0.4.
sine 110: A -18.5, B -9.3. sine 440: A -4.8, B -2.4. cello_low_sulC_A2: A +0.8, B -3.1.
soprano_sax_high_C6: A -0.6, B -1.5. Lock at 110 Hz: 1.0 s both. The pre-registered rule required
B to beat A by at least 2.0 c on each low note; B gained 1.5 c and 0.6 c on the two lowest, so the
verdict is NO-IMPROVEMENT and the constant stays at 0.01. cello got 3.9 c worse while sine 110 got
9.2 c better, which the rule treats as observations, not a reason to move.

## Corpus comb certification (archive#corpus-comb-certification)

tools/pitch-reference/comb.mjs scores each candidate f0 on a 60-1500 Hz log grid by the power
summed at k*f0 for k = 1..8, penalised 12 dB per partial below the spectrum median plus 12 dB, and
takes the lowest candidate within 3 dB of the best. A candidate with no energy at its own f0 is
rejected, which is what kills sub-octave candidates. Witness
.gm/witness/corpus-comb-certification.txt.

It reproduces 7 of 7 non-phrase Reliable entries within 6.2 c (piano 262.61 vs 262.22, marimba_low
65.31 vs 65.21, cello 111.36 vs 111.76, trumpet_high 1045.45 vs 1049.13, soprano_sax 1050.68 vs
1049.13, clarinet 1045.45 vs 1049.13, marimba_mid 557.67 vs 559.64). Newly certified: bassoon
69.68 (H1 58.1 .. H7 73.8 dB against a 3.4 dB floor), violin_low_sulG 196.64 (+5.6 c vs G3),
trumpet_low_A3 218.35 (-0.4 c against the 218.40 Goertzel value), guitar_pluck 294.53.

Passing the rule but not adopted: oboe_mid_C5B5 has two complete ladders a semitone apart (527.35
comb sum 42.7 dB, 557.67 comb sum 51.6 dB); piano_low_A1's 96.37 is dissonant with its own 275.02
peak; vocal_female_vibrato and vocal_tenor_operatic_PD move through several pitches by segmentation
(vocal_female 835 -> 764 -> 729 Hz, vocal_tenor 518 -> 474 -> 553 Hz), so one f0 is meaningless.

vibraphone_mid_C5B5 is a four-note run: 527.3 / 559.6 / 591.8 / 627.0 Hz at 0.34 / 3.07 / 5.80 /
8.87 s, rms 0.034 against 0.0005 between notes, about +100 c per note. Its reference entry of
527.13 was the first note of that run, not the file's pitch.

Scoreable set goes from 6 real single-note targets (the reference claimed 8; two were phrase
artifacts) to 10. The pre-registered C3 threshold was 12 of 34 and was NOT met; the method itself
is validated by C1, C2, C4 and C5 and is adopted for the files it certifies.

## Marimba C2 offline reproduction (archive#marimba-c2-offline-reproduction)

Harness: effects/pitchtracker-src/pitchtracker_ac.dsp (shipped tau 0.01 s, commit f3f07e76) compiled
with faust -i -a tools/pitchtracker-render/pt_arch.cpp -vec -fun -dfs -vs 32 -nvi -ct 0 -t 600 -cn
pitchtracker (faust exit 0, 471 s, pt_dsp.cpp 125296 bytes), linked with tools/pitchtracker-render/
pt_render.cpp, block 64, 48 kHz, float32 from marimba_low_C2B2.wav (480000 frames, 10 s). Settled
statistic per the row: median of nonzero block-end Hz at t >= 1.0 s (6750 block ends).

- Unscaled corpus input: settled median 69.767 Hz, 5492 voiced, p10 64.62, p90 685.71 Hz.
  Against the measured peak 65.21: +117.0 c. Against the certified 65.31: +114.3 c.
- Level-normalised input (tools/corpus-level/normalise-corpus.mjs, rms 0.1): settled median 69.767 Hz,
  6158 voiced, p10 64.53, p90 72.95 Hz. The median is unchanged; the scaling removes the 685-717 Hz
  spikes and raises voiced blocks from 81 to 91 percent of the window.
- Top settled values on both inputs: 69.8 Hz (about 1335 blocks), 66.9 Hz, 70.5 Hz, and the octave
  spikes 685.7 and 716.9 Hz (unscaled only). Minimum 60.00 Hz is the minTrackHz clamp; maximum
  1500.00 Hz is the maxTrackHz clamp. The 60.00 floor is the same clamp class dawdreamer reports as
  defect-tracker-value-clamp-60-192.

M5 (pre-registered: the unmodified file must reproduce -46.5 c within 20 c): NOT MET. Offline the file
reads +117.0 c against 65.21, a 163.5 c gap from the device claim. The offline result is a
tracker-output fact, identical across two inputs and across dawdreamer's Kaggle kernel (69.77 Hz).
The device's -46.5 c is not reproduced by this harness, so no fix is admitted under the row.
The -46.5 c device claim remains unverified: the device is unplugged, so a witness needs hardware.
The metric gates marimba_low_C2B2 as PASS because its thresholds set no absolute median limit by
design (tools/corpus-pitch-metric/thresholds.json); the offline failure is therefore invisible to CI.

## First-loop origin, click-capture run (archive#first-loop-origin-click-run)

Device: aloop b99d7543 on the Pi, freshly restarted (empty), Focusrite line 7 playing a 1 Hz click train
into the AIR 192 ch2 input, passthrough latched by SHIFT+sustain. Arm = looper 1 pad (note 2) at host
3.12 s, finish = second press at host 10.14 s. Return captured on Focusrite Analogue 2 (ch index 1).
The click train also passed through live, so the return mixes live clicks with the loop.

- Recorded loop: 14 beats, 336831 samples (7.0175 s), tempo derived to 119.70 BPM.
- Grid origin fitted from 50 post-finish phase polls, taken modulo the loop: 3.0739 s, spread 6.6 ms.
- Arm press modulo the loop: 3.1205 s. Origin minus press: -46.6 ms (-2236 samples, -0.093 beats).
- The finish press falls on the arm press modulo the loop, because the loop length equals the take. An
  arm-origin and a finish-origin therefore produce the same phase, so this take cannot tell them apart.
- Resolution is limited by host-side timing: the press is stamped before the injector process starts,
  and the phase is sampled over UDP. Sample-exact validation needs device-side timestamps.

Verdict: the grid origin lies within about 50 ms of the press, with no drift across 50 polls. It is not
sample-exact, and it does not discriminate the arm origin from the finish origin.

## Device timing rules, telemetry run (archive#device-timing-rules-run)

Witness: gm bash dispatch 1792906114734-1744-6b768ba1c25e21f2 (session verify-timing-rules, exit 0).
Device aloop b99d7543 after a fresh restart, a 4-beat master, then three takes on looper 2 to 4.

| take | host duration | beats | wraplen (samples) | result on a 4-beat phrase |
|---|---|---|---|---|
| master | 2.087 s | 4.00 | 100031 | sets the phrase |
| late press | 2.338 s | 4.49 | 100031 | 4 beats (earlier boundary) |
| far extend | 3.086 s | 5.90 | 100031 | 4 beats (one-phrase cap) |
| fold | 1.498 s | 2.87 | 50016 | 2 beats (ladder step) |

Tempo 115.2 BPM. Host durations are the press-to-press spans, so each take's beat count carries the
host timing error (tens of ms). The fold check is near the boundary at 3 beats, so its margin is 0.13 beats.
Scope: phrase 4 only. Odd phrases are unmeasured, and the DSP re-snap in dsp/loop.dsp still uses the old
ladder (dsp-finish-snap-odd-phrase), so timing-fold-ladder stays pending.

## Odd-phrase finish on the device (archive#odd-phrase-finish-device)

Build a36ed841 (commit 0ce2b568, loop.dsp trusts the finish target). Witness dispatch
1792906879959-1786-c454639037b21a72, session verify-dsp-odd-phrase5, exit 0. Clean restart before each run.

Phrase 3 (3.0 beats, 113.6 BPM):

| take | host duration | beats | wraplen beats | rule (C++ target) |
|---|---|---|---|---|
| 1.60 beats | 0.843 s | 1.60 | 1.500 | 1.5 |
| 4.14 beats | 2.188 s | 4.14 | 2.999 | 3 |
| 2.82 beats | 1.489 s | 2.82 | 2.999 | 3 |

Before the fix the DSP re-snapped with the old ladder and ceil, so a 1.6-beat take played 2 beats. Phrase 4
regression (4.0 beats, 115.0 BPM): late press 2.335 s wraps at 4 beats, far extend 3.087 s at 4 beats, and
the 2.8-beat fold at 2 beats. All unchanged.

## First-loop origin, late-take discrimination (archive#first-loop-origin-unstable)

Method: tools/timing/origin-discrim.py. A 4-beat master, a 4.49-beat late take that wraps at 4 beats, then a
2.5 s master-window calibration constant c (the master's arm and finish coincide, so its error is the
telemetry constant). For each run the device origin is solved as arm + (model origin error - c), mod 4.

- Run B (1792908365404-1853-5d78f51a298c39a4): c +0.058; arm-origin error -1.020, finish-origin error -0.348;
  device origin = arm + 1.08 beats.
- Run C (1792908400294-1855-3b89166a341dbdd4): c +0.073; arm-origin error +1.595, finish-origin error -1.745;
  device origin = arm + 2.48 beats.
- Run A (1792908327788-1848-cf78a9112fdb119d): no calibration; arm error +1.595 (vs -1.463 earlier run, same method).

Within-run scatter is about 0.015 beat. Between runs the origin moves by 1.4 beats, and in each run it is
more than a beat off the arm press. Host timing error is about 0.1 beat, so the offset is real. Row:
first-loop-origin-unstable.

## Correction: first-loop origin is stable at the press (archive#first-loop-origin-correction)

The earlier "unstable origin" result (archive#first-loop-origin-unstable) was measured against the wrong
reference. A late take does not re-origin the loop: the grid origin is the first take's press. Solving the
origin against the late take's press therefore reported offsets that depended on the gap between presses.

Against the first take's press, the master-window calibration constant c (telemetry error when the origin is
the press) was +0.058, +0.073, +0.060, +0.068 and +0.060 beats over five runs (ledger witnesses
1792908365404-1853-5d78f51a298c39a4, 1792908400294-1855-3b89166a341dbdd4, 1792908827639-1893-be1ffa95012264e7).
The origin is stable and sits at the press to about 0.07 beat, which is 35 ms, within host timing error.

On the first take the tempo is solved from the take's own span, so the loop length equals the span in beats.
The press origin and the finish origin then coincide, so a standalone first take cannot tell them apart. The
origin change (raw span mod loop length, commit 38eeb13f) matters only when the first take's tempo comes from
Link peers, where the loop length is rounded from the Link tempo. That case needs a second device to witness,
and the sample-exact claim still needs device-side timestamps.

## Correction: the DSP origin tracks the finish press (archive#first-loop-origin-finish-based)

The "origin is the press" closure (timing-origin-at-arm-press) was measured on a 4-beat master, where arm and
finish coincide modulo the loop, so it could not separate them. It is contradicted by a late take.

Host-clock comparison (ledger 1792914617704-2110-850b8547b166d9cd, verify-host-vs-dsp, exit 0): a 4-beat
master, then a 4.49-beat late take. The telemetry sample_clock.master_phase_samples against the host press
time: finish-press model residual mean -38849 samples, sd 1011 (about 21 ms). The arm-press model residual is
wide, and its spread is inflated by the wrap at L/2. The DSP phase follows the finish press with a constant
offset of about 0.81 s.

The device sample clock gives the same picture: the origin sits a constant near half a loop from the
arm-sample model in every take (4.0 and 4.49 beats). The origin fix (38eeb13f) sets the phase to
span mod loop at creation, and the device does not reach that value. Row: first-loop-origin-finish-based.

## First-loop origin is the master's arm edge (archive#first-loop-origin-master-arm)

Creation build 8784f9d2. Probe dispatch 1792915408580-2164-35ce983377089798 (verify-create-probe, exit 0).
The master is the first take, so its origin is its own arm edge. Creation block values: audio 469376,
span 104640, master length 104575, phase 65 (span mod length). Master arm = creation audio minus creation
span = 364736. At audio 649984 the DSP phase is 76162 and the arm model is 76098: residual 64 samples, one
64-sample block. The earlier "finish-based" reading came from comparing against the late take's press; that
is a constant offset, not the origin. Press-to-arm-edge latency is still unmeasured, so the origin is exact
to the DSP arm edge, not to the MIDI press. Row: first-loop-origin-finish-based (premise refuted; close blocked
on references).

## First-loop origin lies inside the arm block, not on its edge (archive#first-loop-origin-sub-block)

Witness: session verify-timing-origin-sample-exact, dispatch 1792919051560-2621-bf506c0efb34c0f2 (standalone only; no ESP peer, so no 20813 poll). Six aloop restarts; per run one arm press on looper 0 at a random phase (2.0-3.3 s), finish 1.5 s later, status polled over UDP 4445 about every 8 ms, press sent over TCP 9401 and host-timed at write. First take: 72000-sample loop (120 bpm, rb 3).

- Origin minus the arm-edge block (sample domain: origin = centre((audio count - master phase) mod master_len), centre(x) = ((x + master_len/2) mod master_len) - master_len/2, because `master_phase_samples` is wrapped by `fmod(.., masterLen)` at `src/dsp/audio_thread.cpp:1022` and the raw difference gains one master_len per wrap; arm edge = last_take_arm_sample; origin minus arm edge = centre((audio count - master phase - arm edge) mod master_len), implemented by `tools/timing/origin-formula.js` and guarded by `tools/timing/origin-wrap-regression.js`): runs 1-5 -39.1, -6.0, -47.5, -11.1, -41.9 samples, within-run sd 2.6-8.3. The origin is inside the observing block, never on its end. The old "64-sample residual" is that block offset, not an origin error.
- Press to arm edge, host raw: 2.2-4.1 ms (sd 0.7 ms, one block is 1.33 ms). Press to origin, host raw, clean runs: 2.0-2.2 ms (run 1 3.2 ms, mapping noise).
- Clock map: a status reply is built at the publish tick, so the host receipt time is the content time to a common offset of about 0.8 ms. Map on receipt time, never the send/receive midpoint (midpoint error is RTT/2, about 21 ms here).
- rb 4 two-bar takes (exploratory, not verdict runs): origin minus arm edge -46.7 (sd 5.7) and -33.5 (sd 19.2) samples.
- Run 6 (verdict run, outlier): after creation the master phase ramps against the audio count, origin moved from -38 to +1692 samples over 1.6 s. The phase trim chases a Link target folded by the 16-beat fallback (link target minus phase: -18498, -37762, -57026 samples). This is a beat-scale rb 3 defect, filed as its own row, not an origin sub-block error.

Decision: no origin code change. The claim that the origin is block-accurate is refuted (row timing-origin-sample-exact: stale). Sample-exactness against the Link arm stamp was not read directly, because telemetry does not expose recordArmMicros. Host-to-processing transport of about 1.2 ms on the TCP injection path is outside the origin definition.

## Gate silence at the corpus gain (archive#gate-silence-corpus-gain)

The v3 harness scales every corpus file by 10^(-43/20) = 0.00707945784384138 and leaves the sines at 1.0 (tools/ceiling-dedup/render_candidate.cpp:89). The tracker energy gate is absolute: a 3 ms one-pole of x^2 must stay above 1e-6 (-60 dBFS RMS) for 1680 consecutive samples (effects/pitchtracker-src/pitchtracker_ac.dsp, energyReady), and holdLastGood publishes a value only when that gate and confidence both hold.

Live replay (verify-gate-silence-23-of-37, dispatch 1792918098137-2397-a60b1cffff25d6bb): the shipped predicate replayed per sample in float32 on the 34 test-audio-corpus/instruments files (manifest = directory, 34 = 34) and on the 5 sines from tools/ceiling-dedup/make_sines.py (recorded sha256 verified, dispatch 1792918050481-2386-511e5a42dcca083b).

- At the corpus gain 14 of 34 files hold the gate. The file-average RMS shortcut in .gm/witness/gate-silence-gain.txt (7 pass, 27 silent) is wrong: loud passages with a peak near 0.4 clear the 35 ms hold (cello_low_sulC_A2 has rms 0.110 and is ready from 0.78 s).
- 20 of 34 are gate-silent at the corpus gain. At gain 1.0 all 34 and all 5 sines are ready. The smallest uniform gain that clears all 34 is 0.237 (balloon_pop_transient).
- The per-sample replay and the sliding-window formulation agree on all 34 files.
- Reconciliation of the 37 inputs (34 corpus + 3 sines in v3): 17 are gate-ready at the corpus gain (14 corpus + 3 sines). v3 voiced 14, which is at most 17. v3 silent 23 = 20 gate-silent + 3 ready-but-unvoiced. crotale_high_C7 is one of the three (v3 T3: no settled value). The other two are not identifiable from the repo.

Verdict: the gain convention explains 20 of the 23 silent inputs. The 27/7 counts in the row are refuted. The remaining 3 are a tracker-level question (confidence, octave flicker or value clamp at the corpus gain) and need per-file settled output from the shipped tracker at that gain. Row: gate-silence-23-of-37 (open); residual row: gate-silence-23-of-37-ready-unvoiced. The fix belongs to gate-level-normalisation.

## Marimba C2 settled-window scope (defect-marimba-c2-offline-plus117c)

- CI run 40178097047 (pt-render-base, unmodified tracker) settles marimba_low_C2B2 at 69.767 Hz (+116.95 c) over every voiced block from t >= 1.0 s. The same trace split by window: 1.0-3.6 s median 65.526 Hz (+8.4 c, 1950 blocks); 6-10 s median 69.767 Hz (2733 blocks, 47.5 percent at exactly 69.767). Raw-file Goertzel: [0,6) s peak 65.21 Hz (the reference), [6,10) s peak 69.58 Hz with 65.21 Hz 12.9 dB below it, tail rms -36 dBFS. Normalised autocorrelation of the raw file at 6.5-9.5 s peaks at lags 677-691 (r >= 0.998). 69.77 / 65.21 is not an integer or simple ratio, so the offset is not an octave or harmonic lock. Witness: dispatch 1792922745694-3069-404da0200617f3 (verify-defect-marimba-c2-offline-plus117c). Window choice: decision-marimba-c2-metric-window.
- Tracker-side knobs on a replica of pitchtracker_ac.dsp (matches the CI settled values of 32 corpus files to 0.01 c and voiced counts exactly): octave gate 0.03, coarse tau 0.03 below 100 Hz, coarse tau 0.02 or 0.03 below 150 Hz, saturated-refinement guard, refinement cap 64, corrAtLagVar tau 0.02. None moves marimba_low_C2B2 within 10 c. Cap 64 gives 68.549 Hz and moves cello_low_sulC_A2 to -17.4 c. Witness: dispatch 1792922662704-3054-15dbb2040cfbe7da.

## Unpinned pin-hit readings vs reference tools (defect-pin-hidden-readings)

Method: `tools/pitch-reference/comb.mjs --only <file>` (default flags; excludes `_run_` phrase files by rule) and `tools/pitch-reference/submultiple.mjs --wav <file> --peak <hz> --lo <hz> --hi <hz>` (margin 12 dB, step 0.02 Hz, 6 s). Relation test: settled vs reference within 50 cents of octave, subharmonic or integer partial. Bands were chosen around each settled reading, so a band-local "no clearing peak" is a conservative check, not a search. Reference method: Hermes 1988, DOI 10.1121/1.396427.

- violin_high_sulE_C7E7, settled 780.6 Hz: comb peak 2234.07 Hz, combF0 557.67 Hz, not certified (H2,H5,H6,H7 missing). Submultiple 500-800 Hz: 0 clearing peaks; /3 744.69 Hz and /4 558.52 Hz fail the 12 dB margin. Settled is +582.2 c from combF0 and -1820.4 c from the peak. No relation within 50 c. Verdict: not the fundamental, octave or subharmonic of any measured reference; no certified reference covers this file.
- vocal_tenor_operatic_PD, settled 137.5 Hz (raw 119.9): comb peak 461.06 Hz, combF0 114.18 Hz, certified (0 missing low partials), identical on rerun. Submultiple 100-150 Hz: 0 clearing peaks; /4 = 115.27 Hz at -65.4 dB fails the margin. Settled is +321.7 c from combF0 (ratio 1.2042). No octave or subharmonic relation within 50 c. Verdict: the settled 137.5 Hz is not an octave error of the certified 114.18 Hz fundamental. The two tools disagree on whether a line exists at 100-150 Hz (comb floor = median over 60-4000 Hz, submultiple floor = median over the test band).
- xylophone_run_C7B7, settled 573.0 Hz (phrase, comb excludes): submultiple 500-650 Hz: 0 clearing peaks; ladder fallback 556.52 Hz with H1-H3 below floor+12 dB. Settled is +50.5 c from the ladder, just outside 50 c. Peak 2498.76 Hz / 556.52 Hz = 4.490 (not an integer), so the file is inharmonic for this test. Verdict: no certifiable fundamental, octave or subharmonic.
- tuba_run_C2B2, settled 93.6 Hz (phrase): submultiple 80-110 Hz: 0 clearing peaks. Ladder fallback 99.20 Hz with all 8 partials above floor+12 dB; peak 496.50 Hz = H5 (ratio 5.005). Settled is -100.6 c from 99.20 Hz; the 93.88 Hz line is at floor+13.9 dB but -19.2 dB below the peak. Verdict: not an octave or subharmonic of the ladder fundamental; the ladder (uncertified) points to 99.2 Hz.

Correction to the row's earlier note: vocal_tenor_operatic_PD was recorded as "none certified". Two reruns of comb.mjs certify 114.18 Hz.

## Pitch-reference floor rule (archive#pitch-reference-floor-rule)

- `tools/pitch-reference/comb.mjs` uses the median FFT-bin power over 60-4000 Hz and a 12 dB margin. `tools/pitch-reference/submultiple.mjs` uses the median Goertzel magnitude over the requested test band and a 12 dB margin plus a 12 dB peak margin. For vocal_tenor_operatic_PD, comb certifies 114.18 Hz against 60-4000 Hz while submultiple finds no clearing candidate against 100-150 Hz. This disagreement is expected, not a defect: every verdict must name its floor band and estimator.

## Creation-window origin, rb 3 first take, 2026-10-26 (archive#creation-impose-window)

Witness lane: drain-defect-rb3-link-target-fold-origin-drift, one take on aloop as deployed (impose telemetry present, no restart). Arm press note 2 at +1.0 s, finish press at +2.5 s, status polled over UDP 4445 at 40 Hz (telemetry publishes at about 5 Hz). Scratch driver and analyzer kept outside the repo.

- Span 72192 samples, create_phase 385, master_len 71807, rb 3. Pre-impose Link target 52258 samples: circular offset to the master phase 19934 (0.83 beat). Clear of the offset between +0.113 s and +0.313 s, consistent with one controlTick (kControlLoopHz 5).
- Origin minus arm edge: +64.0 at +0.113 s (the pre-impose window), then +45 to +50 steady, max |origin| 64.6 at +9.54 s. Link target minus master phase after the clear: within 20 samples throughout.
- Earlier take run2 (2026-10-25) reached +234.9 samples in the same window. Run3 reached 64.0.
- Reading: the origin sits inside the arm block (archive#first-loop-origin-sub-block), so the steady +45 to +50 is block offset, not drift. Only the pre-impose window is a creation defect. Fix: the Link target is not used until the creation impose is consumed (edit in src/dsp/audio_thread.cpp; sim mirror in tools/loop-quantization-sim/world.js). Acceptance (origin within 64 samples over 10 s, 6 restarts) is open until a fresh witness.

## Peer-present ALSA roundtrip and derived end-to-end, 2026-11-06 (archive#peer-present-alsa-rise)

Window 4a: read-only, no deploy, no restart, no flash. Pre-registration 8ac272b2 + 50d781d8; raw .gm/witness-out/window4a-peer-present-latency-20261106.txt and .jsonl; verdict .gm/witness-out/window4a-end-to-end-verdict-20261106.txt. Device build 6abaacee, link.synced=true peers=1 in all 29 samples, xruns flat at 1, phase_err ~0.

- esp AFTER series (15 s spacing, /config/workspace/esp-idf-link/.gm/witness-out/window3-adr034-witness-20261106.txt): t+00s peers=0 bias 185.4 rt 121.4; t+15s peers=1 bias 237.3 rt 173.3; t+30s 237.4/173.4; t+45s 237.1/173.1. Both bias and rt rose +51.9 samples = 1.081 ms at peer re-acquisition and stayed elevated to t+45s.
- Window 4a 1 Hz medians: BEFORE bias 237.6 rt 173.6 idleMs 4.950 derived engaged 364.6 smp / 7.596 ms (over7ms 12/12); DURING 238.6 / 174.6 / 4.971 / 365.6 / 7.617 (5/5); AFTER 238.1 / 174.1 / 4.960 / 365.1 / 7.606 (12/12). 29/29 samples over 7 ms on the derived engaged figure; peerViolations 0.
- Pre-deploy peer-present LOW baselines: window 2 BEFORE 196.7/132.7; window 3 BEFORE 190.3/126.3; window 3 AFTER peers=0 184.7/120.7. Restart + peer re-acquisition happened twice (after window 2 and after window 3); only the second elevated the roundtrip.
- Identity: bias = N 64 + alsa_roundtrip_samples + trim 0 (src/dsp/audio_thread.cpp:1503); rt is a 4 s average of capDelay + playDelay from snd_pcm_delay (:648, :1472, :1485-1495), never a fast EMA. The rise is entirely in rt.
- Derived engaged = bias + 127 samples (engaged free-transpose stage above); 7 ms = 336 samples. Using low baseline 190.3: 317.3 smp / 6.610 ms -> 364.6 smp / 7.596 ms, delta 47.3 smp / 0.985 ms. Using esp t+00 185.4 -> t+15 237.3: 51.9 smp / 1.081 ms. Both baselines stated. This is a DERIVED figure from live telemetry plus a shipped constant, NOT a live USB loopback capture; no live round-trip is claimed.
- Parent pre-registered ALSA investigation: prereg 02c64a78a0beecc9a3bd55d94789a239edae7f30, verdict 25f46b9278e21e40273ea904569198a435917799. H1 exact ALSA period/buffer quantum REFUTED (0.8109 periods, 0.4055 buffers); H2 direct Link phase-trim -> snd_pcm_delay path REFUTED; H3 restart/ALSA state effect SUPPORTED; H4 additive to derived engaged SUPPORTED. Conclusive proof needs a device restart control: NOT_MEASURABLE_OFFLINE, not executed.
- Pre-registered source diff 71adb371 -> 69e47f66: 77bd050c..6abaacee is telemetry-only (src/dsp/audio_thread.cpp:920 and :949; requestPhaseImpose :916 byte-identical), so REVERT_TO_77bd050c_CANNOT_CLEAR_ON_SOURCE_EVIDENCE; the fold patch is present in both shas.
- AGENTS.md exempts engaged wet-effect latency; the non-exempt idle bias is 4.950..4.971 ms, under 7 ms. The ~7 ms invariant call belongs to the owner. All device work is frozen; no revert, no flash, no restart since window 4a.

## Final rig timing and guard, 2026-11-13 (archive#final-rig-timing)

- Final-tree first-loop bar-aligned trials: five arm offsets 1.73, -0.53, -2.90, -1.83, 0.30 ms; mean -0.65 ms, stdev 1.81 ms. Finish offsets 4.44, 2.64, -0.53, -2.77, 3.26 ms; mean 1.41 ms, stdev 2.97 ms. Accent phase 2, ratio 1.347, period 500.03 ms, 120 calibration beeps.
- Computed audio path from /etc/aloop.conf and src/dsp/audio_thread.cpp: 48000 Hz, 64-frame block, period=N, bufSize=period*2 -> 2 periods / 128-frame playback buffer / 2.667 ms; capture + processing + playback buffer = 256 frames / 5.333 ms. Measured telemetry round trip 161.8 samples / 3.371 ms early and 173.7 samples / 3.619 ms final; latency bias 225.8 then 237.7 samples (4.704 then 4.952 ms).
- Focusrite input-2 guard with Line In 2 Pad cap, Air off, Level Line: latch-on channel 2 RMS 0.000901, peak 0.0466, 20 onsets at 500 ms; latch-off RMS 0.06418, peak 0.7028, 22 onsets at 500 ms, zero clipped samples. Press-to-beep harness note 2 gave quantisation-to-next-beat 353.875 and 336.458 ms, not device latency.
- Owner-confirmed correction (2026-11-14): the AIR192 USB/Direct knob is already fully USB; latch-off clipping on Focusrite channel 2 is the high mic/beeper gain used for the timing test, not a hardware direct-monitor loop. The earlier claim that the knob must be turned fully USB or is the remaining root fix is wrong.

## Exponent-list loop quant on the device, 2026-11-22 (archive#exponent-quant-device)

Build `7a68a1ce` (aloop sha256 `b54a16a6`, build-binary run 44999992611) hot-deployed over `e094c5af`, standalone Link, MIDI injected over tcp/9401. Boot log `[quant] exponent-list at boot`, telemetry `quant_all_beats` 0. First take held 1450 ms: `solvedBeats=4.000 solvedBpm=156.252 masterLen=73727`, loop 73727 samples, so the first loop was not cut. Non-first takes, `[diag-quant]` takeBeats -> finalBeats: 5.5000 -> 4, 3.3993 -> 4, 1.3958 -> 1, 0.5937 -> 0.5, 1.5972 -> 2. Pad 6 flipped `quant_all_beats` to 1; the same 1.5972-beat take then gave finalBeats 1 (accept-all-beats ladder); a second press returned it to 0 and `/run/aloop/quant_mode` read `0`. CLEAR_ALL left play 0, rec 0, master_len 0, latch on, inputs [0,1], FX bank Dub. The served netboot apkovl was refreshed with `NETBOOT_PIN=7a68a1ce` (backup `aloop.apkovl.tar.gz.bak-20261122T075647Z`, sha256 `b2064863`); same 212 entries and 4 LV2 bundles. Witness files: `.gm/witness-out/quant-exponent-20261122/`.

## Pitch tracker consolidation

- Host bench, 2026-12-01 (`tools/pitch-tracker-bench`, corpus level-normalised to 0.1 rms, AC traces from test-pitch-tracker run 45008301819 `pt-render-base`). Tracker cost: legacy SNAC 252 ns/sample, new 100 ns/sample at 4x the detection rate (FFT autocorrelation, hop 2048 -> 512, continuity by running sums). Real-FFT autocorrelation vs the direct sum: worst error 3.5e-7 of window energy.
- Reliable files, median / p90 |cents| / octave-error fraction after 1 s: piano_mid_C4 legacy 5.9 / 489 / 0.047, new 4.9 / 9.9 / 0, AC 1.9 / 6.4 / 0.073; clarinet_high_C6B6 legacy 90.6 / 4797 / 0.070, new 12.1 / 98.1 / 0, AC 7.7 / 97.7 / 0 (two-note phrase; the 4797 c tail was 60-68 Hz hum in the gaps, removed by the -65 dBFS floor); marimba_low_C2B2 legacy 177.5 / 1667, new 138.3 / 347, AC 117 / 194; cello, sax and trumpet within 1 c of legacy and better than AC.
- Octave demote margin sweep 1.0 / 0.004 / 0.01 / 0.02 / 0.04: piano octave errors 0.095 / 0 / 0 / 0.029 / 0.050; 0.01 kept. The piano error is the fundamental fading under the 2nd harmonic at 5.0-5.7 s; every tracker without the demote reads it an octave up.
- Octave glitches (an octave-type excursion that returns within 300 ms), whole corpus: AC 692 (9.0 s), new SNAC 24-27 (1.7 s), both 0 after the pitch-lock guard.
- Synthetic note changes (64 notes, intervals to +-19 st, 70-1100 Hz), lock = within 35 c for 30 ms: legacy SNAC median 140 ms with 14 never locked; new SNAC 26.7 ms, all locked; AC + guard 60/120 (device until ADR-042) 115 ms, p90 237 ms, 3 never locked, 14 % of note time in the wrong octave; new SNAC + guard 16/32 33 ms, p90 94 ms, none unlocked, 4.7 %. Guard sweep: shorter counts or a direct jump after confirmation brought glitches back (15-23).
- Shifter (`tools/pitch-tracker-bench/shift.cpp`, 84 cases: 6 f0 x 7 shifts x vibrato 0/25 c): mean off-harmonic energy -29.27 -> -30.04 dB, 23 better and 1 worse by 0.5 dB (523 Hz +19 st, 1.2 dB); fine alignment without the 0.003 gain floor cost 2.5 dB at 110 Hz +19 st. Corpus `--solad` + `--glitch-check` at -12/+7/+12/+24 st: 1417 -> 1295 glitches. Pitch-lock CI renders: 82 Hz onset 14.7 -> 8.3 c, 110 Hz +12 st 12.5 -> 5.8 c, chord worst 3.9 -> 3.3 c; plosive 440 Hz -19 st 6.5 -> 12.0 c (limit not reached).

## Latency batch 2026-12-02

- Engaged free-transpose stage, impulse through `dubfx_pitch_tick` at scale 1 (host, `pitch_ffi.h` built directly): `DUBFX_BS` 64 -> 128 samples, 16 -> 80 samples, so the stage is block + read offset exactly. `DUBFX_BS` is now a knob: the FFT tracker (ADR-042) detects on a 512-sample count, not a per-block lag sweep, so the earlier "a 32-sample chunk double-steps the sweep" limit no longer applies.
- `INITIAL_READ_OFFSET_DEFAULT` re-measured with the new splice search, archive protocol (34 files x semis {0, +7, -5}, `normrms=0.21`, `--glitch-check threshold=0.25 minGapMs=5`, hits before sample 1100 excluded): 64 -> 635 glitches, 48 -> 636 (6 files +1..+2, 4 files -1..-3), 32 -> 637 (`flute_high_C7|+7` 37 -> 45). Kept at 64.
- Pitch-lock guard at 32-sample updates (`setUpdateInterval`): corpus octave glitches 0, synthetic note-change lock median 32.7 ms vs 33.3 ms at 64, p90 94.4 ms both, reliable-file medians within 2.8 c.
- `kernel/rt.fragment` on `rpi-6.12.y` 8f5f2e158 with `bcm2711_defconfig` + `merge_config.sh` + `olddefconfig`: PREEMPT_RT, HZ_1000, NO_HZ_FULL, RCU_NOCB_CPU, SQUASHFS(+XZ), BLK_DEV_LOOP, USB_DWC2 all `=y`; kernelrelease `6.12.119-aloop-rt+`. Alpine 3.20.3 rpi boot files for reference: one kernel `6.6.49-0-rpi`, `PREEMPT` (not RT) at `HZ_250`, `SQUASHFS=m`, modloop layout `modules/<kver>/` + `modules/firmware/`, initramfs features include kms, mmc, usb and af_packet.

## Native vector pass 2026-12-02 (archive#native-vector-pass)

Host x86-64, `g++ -O3 -fno-math-errno -fno-trapping-math`, `tools/pitch-tracker-bench/bench.cpp` over the level-normalised corpus plus `synth_leaps`/`synth_vibrato` (12,714,276 samples). Scalar build from `HEAD` headers vs vector build, same run: new tracker 76.5 -> 57.8 ns/sample (legacy reference 182-185 ns/sample both times). Traces compared file by file: maximum difference 0 cents, 0 voicing flips in 198,654 detections. Tracker gate PASS (guarded lock median 33.3 ms, p90 94.4 ms, 0 octave glitches); shifter gate PASS (84 cases, mean noise/harm -30.04 dB, 23 better, 1 worse by 0.5 dB, clicks 11980 -> 11913). `test/pcm-format` block conversion equals per-sample conversion for every format. Loop engine parity PASS, CI contract PASS.

## Surge synth host bench 2026-12-02 (archive#surge-synth-host-bench)

`tools/surge-bench/bench.cpp` (CMake target `surge_bench`), host x86-64 container, Surge `5bc43b6a`, 32-sample blocks at 48 kHz, an 8-note chord held 1 s per Twist model. First run, inline, governor not yet present: 70-125 µs per block for 15 models (10.5-18.6 % of one core), particle noise 233-246 µs (35-37 %). Every model produced finite audio (RMS 0.004-0.046 before the 2x output gain). All 16 dials swept 0 to 1 in 17 steps with 4 voices held: no non-finite sample, no allocation outside the arena. Before the arena, each note-on allocated (`SurgeSynthesizer::playVoice` list node, `TwistOscillator` state) and each dial sweep counted 32 allocations, all from note-ons; with the arena, 1,536 allocations over the run came from it and 0 fell back to malloc, and its usage returned to 0 bytes. Governor: in this container single blocks stall 2-5 ms (worst-block column), so the inline limit (30 %) sheds voices on several models; threaded (80 %) it shed 0 voices in one run. Device binary: 1,223,520 bytes without Surge, 11,675,072 bytes with it (glibc host build). Surge build on 4 host cores: about 25 min cold. CI (`build-binary`, commit `942f0ea`, Alpine 3.20 musl): `aloop-aarch64-musl` 9,987,504 bytes, `aloop-x86_64-musl` 11,704,648 bytes; `surge_bench 8 32 48000 16 1` on the x86-64 runner: worst model 137 µs per block (20.6 % of one core) with 8 voices, 1,536 arena allocations, 0 fallbacks, 0 voices shed, PASS. Musl needed a no-op `execinfo.h` shim (Surge's debug stack-trace printers) and in-thread affinity (`pthread_attr_setaffinity_np` is glibc-only).

## Boot pool, full-speed buffers, synth envelope 2026-12-03 (archive#boot-pool-synth-2026-12-03)

Host x86-64 container. Sample pool 256 MiB (16,384 chunks) under `mlockall(MCL_CURRENT|MCL_FUTURE)`: `samplePool()` returned after 85.9 / 89.5 ms with the old mapping (pool prefaulted on the start path) and 0.1 / 0.1 ms with the `MCL_ONFAULT` window; the background `populate()` then took 74.8 / 85.7 ms and reported `locked=1`; a later 8 MiB mapping was still prefaulted. A Pi's memory bandwidth is several times lower, so the Pi saving is larger; unmeasured. `test/alsa-device-select`: 12/12 including full-speed detection by index and by id through `plughw`. Surge `5bc43b6a`, `envprobe` (note 60, velocity 100, 64-sample renders, RMS per 100 ms): old default (contour 0.35) held 0.066, 0.031, 0.001 then 0.000 from 0.3 s; new default (0.45) held 0.082-0.084 for 3 s, released 0.064, 0.033, 0.014, 0.005, 0.001; contour 0.1 plucks (0.049, 0.005); contour 0.8 releases over about 2 s. All 16 Twist engines at the new default read 0.015-0.094 RMS at 0.1, 1.0 and 2.9 s held. `surge_bench 8 32 48000 16 1`: PASS, 1,536 arena allocations, 0 fallbacks.

Idle skip (ADR-050), same host and build: engaged with no notes 8.6 / 9.0 µs per 64-sample block before, 0.1 / 0.1 after; 12 s after the last note 7.5 / 11.4 before, 0.1 after. With the skip, note 60 after 5 s idle reads 0.082 RMS in its first 100 ms; contour 0.8 with space 0.9 releases 0.137 falling to 0.023 at 3 s (tail intact). `surge_bench 8 32 48000 16 1` PASS, 1,536 arena allocations, 0 fallbacks.

## Granulator playability 2026-12-03 (archive#granulator-playability-2026-12-03)

Host x86-64, `tools/granulator-playability/render_playability.cpp` against `sampler.h`, 220 Hz sine at 0.3 FS, patch grain 80 ms, 25 Hz, jitter 5 ms, scan 1, env 0.5, 64-sample blocks, velocity 110. Before -> after: live-ring voice held RMS 0.108 -> 0.108 (the sampler path worked; the keybed never routed to it). Chromatic granular note-off at 1 s: tail to -60 dB 20 ms -> 450 ms, level 100 ms after key-up silent -> -10.8 dB, silent by 3 s in both. Granular drum slot, key-up at 1 s: level at 4-5 s +0.1 dB with 1 voice still active -> below -60 dB with 0 voices. Pedal down, key-up at 0.5 s, pedal up at 2.5 s: 1.5-2.4 s silent -> -0.1 dB, 4.2-5 s silent -> silent. `granulator-transpose`, `granulator-controls`, `granulator-scan-reverse-size` and `granulator-patches` all exit 0 after the change.

## Status displays 2026-12-03 (archive#displays-2026-12-03)

Host x86-64, `-O2`, 2,000 frames with 20 playing loopers: `drawGui` 30.2 / 30.8 µs, `drawCompact` 5.4 / 5.7 µs, `layoutText` 20x4 0.70 / 0.78 µs per frame. At 30 fps the GUI is about 0.1 % of a host core before the tile blit; a Pi core is several times slower, unmeasured. `tools/display-render/test_drivers.cpp`: 21/21 (CRC-16/X-25 check value 0x906E; CFA633 version string selects 16x2; an unchanged frame sends nothing on every driver; one changed character sends one 1-character command-31 span; one changed OLED pixel rewrites one page column; HD44780 20x4 row 2 at DDRAM 0x14; SH1106 pages start at column 2). `render_display` PASS (stalled sample clock reads `NO AUDIO` after 1 s, not before; xrun raises a warning; sustain gate 0 reads muted). The display manager ran 4 s on the host with no screens attached: it scanned, found none and stopped cleanly.

## MIDI batching and idle screens 2026-12-03 (archive#midi-batch-and-display-idle-2026-12-03)

Host x86-64, `-O2`, 20,000 frames with 8 playing loopers, old then new `canvas.cpp`, two runs each: `drawGui` 32.0 / 29.2 µs -> 15.6 / 17.7 µs, `drawCompact` 5.9 / 4.5 µs -> 2.1 / 2.7 µs. `render_display` output (13 files) byte-identical old vs new; `test_drivers` PASS. Idle screens (empty or stopped, no alert, meters < 0.01) redraw at 10 fps HDMI, 6.7 fps OLED, 2.7 fps text. `midi.cpp`, `telemetry.cpp`, `main.cpp` compile with `-Werror -Wformat=2` against libasound2 headers. No hardware MIDI timing yet.

## Pitch FFI and the idle engine 2026-12-03 (archive#pitch-ffi-and-idle-engine-2026-12-03)

Host x86-64 build of the device sources (`tools/host-build/build-device.sh`, Faust 2.70.3 from `apt-get download faust faust-common` + `dpkg -x`, the version CI installs) run with `instrument_device = null` (the audio loop runs flat out), no effects, no controller, Link off. Callgrind, instructions per 64-sample block (worker inclusive / `LoopEngine::compute` calls): 194,276 before; 163,575 with the namespace-scope voice bank; 146,877 with the cold paths split out; 144,502 with the vector stage peaks; 143,897 with the mono shifter in the same form (-25.9 %). Wall clock, alternating runs (noisy shared host): 28.4 / 29.5 / 31.8 / 35.4 µs per block before, 24.7 / 23.7 / 24.8 / 28.2 µs after. Idle profile before: `dubfx_poly_voice` 14.5 % exclusive, `dubfx_pitch_tick_poly` 9.9 %, Faust pre `compute` 19.5 %, worker glue 10.1 %, `powf` 5.2 %, `tanf` 5.1 %, `SnacPeriodTracker::tick` 3.9 %. Exactness: a 6-voice harness (engage toggling, scale 0.5-2, formant 0/0.3) and a mono harness on balloon_pop_transient, clarinet_high_C6B6, oboe_mid_C5B5 and vocal_soprano_range_PD byte-identical old vs new headers; 67 `tools/chain-render/run.sh` outputs byte-identical; `parity.sh` 29 cases 0 failures; `aloopAbsMax` equals the scalar loop bit for bit on 200,000 random blocks including NaN, -0.0 and 1e-30 inputs; `shifter-bench` PASS. Process start to first audio block on the host is about 55 ms before and after.

## ARM native pass 2026-12-03 (archive#arm-native-pass-2026-12-03)

Host x86-64 build of the device sources (Faust 2.70.3, `instrument_device = null`), 6 transpose voices held through `tcp/9401`, callgrind: `EngineSoladSnac::processBlock` inclusive 5,279,102,508 Ir over 878,112 calls (6,012 per 16-sample call) before, 1,932,719,124 Ir over 375,624 calls (5,145) after, -14.4 %. Standalone 6-voice harness on cello_low_sulC_A2 (engage toggling, scale 0.5-2, formant 0/0.3): 1,104,274,411 -> 1,066,035,333 Ir. Exactness: 6-voice and mono harnesses byte-identical old vs new header on all 34 corpus files (68 runs); `tools/chain-render/run.sh` 66 outputs byte-identical; `parity.sh` 29 cases 0 failures. Threads after the change (host, `ps -L`): worker FIFO 95, the two threads that set their own class FIFO 90 and 94, every other thread `SCHED_OTHER`; before, the effects loader and storage helpers were FIFO 95 on the audio core. With no controller attached, 6 injected notes reached telemetry `midi.events` = 6 (before: never serviced). Not measured on a Pi.

## Shifter and LPC caching 2026-12-03 (archive#shifter-lpc-caching-2026-12-03)

Host x86-64, `-O3 -fno-math-errno -fno-trapping-math -march=x86-64-v2`, callgrind instructions for the 6-voice harness (engage toggling, scale 0.5-2, formant 0/0.3), ADR-056 header -> this change: clarinet_high_C6B6 2,136,937,501 -> 1,748,859,000; vocal_soprano_range_PD 990,453,490 -> 872,203,664; cello_low_sulC_A2 1,104,274,411 (before ADR-056) / 1,066,035,333 (ADR-056) -> 1,020,484,253 (log2f/sqrtf caches) -> 1,002,611,953 (LPC ring buffers and tap trim). Device host build, `instrument_device = null`, 6 voices held through `tcp/9401`, formant 0: `dubfx_poly_run_block` inclusive per call 5,843 -> 5,612 Ir. Before the change the LPC layer was 31.9 % of the cello harness inclusive, of which per-sample state shifts (`memmove`) were 3.9 % of the program. Exactness: poly and mono harness outputs byte-identical on all 34 corpus files; `tools/chain-render/run.sh` 66 outputs byte-identical; `parity.sh` 29 cases 0 failures; `shift.cpp` and `dsp_cli` compile clean. Not measured on a Pi.

## Surge efficiency 2026-12-03 (archive#surge-efficiency-2026-12-03)

Host x86-64, Surge `5bc43b6a`, `-O3 -march=x86-64-v2`, `costprobe` (median of 3 thirds of a held chord, 64-sample blocks at 48 kHz, wall time). Runge-Kutta ladder (before): idle engaged 0.05 us; 1 voice 98.3 us; 2 voices 111.2; 4 voices 114.4; 8 voices 216-246 (16-18 % of a core). Other filter models at 8 voices: OBXD 4-pole 86-88, diode 80, K35 LP 83, BP24 74, K35 HP 78, notch 70, comb 72. Ladder subtypes at 8 voices: Runge-Kutta 228, Runge-Kutta compensated 267, Huovilainen 178, compensated 159, Huovilainen 2010 119, compensated 118. Mono voice mode 105. Callgrind, 8 voices, Runge-Kutta: `VintageLadder::RK::process` 39.5 % of all instructions; with OBXD the largest render items are Plaits `VirtualAnalogEngine::Render` 7.6 %, `Reverb2` 4.7 %, `Delay` 3.6 %, `SurgeSynthesizer::process` 3.3 %, Lanczos 48k-to-96k resampler 2.3 %. After (Huovilainen 2010 default): 8 voices 85.4 / 82.4 us, 4 voices 46.9 / 45.6, 1 voice 29.6 / 32.0. `SurgeSynth::init` 41.1, 20.0, 11.1 ms (three runs). `surge_bench 8 64 48000 16 1` and `surge_bench 4 64 48000 16 0`: PASS, worst engine 571 us per 64-sample block with 8 voices (42.9 % of a core, the governor shed 1 voice), 1,536 arena allocations, 0 fallbacks. `SURGE_COMPILE_BLOCK_SIZE=64`: the build fails, `AliasOscillator.cpp:192: iteration 64 invokes undefined behavior [-Werror=aggressive-loop-optimizations]`. `defaultSynthVoices`: A53 4 cores 4, A53 2 cores 4, A72 4 cores 8, A72 2 cores 6, 1 core 3. CI `build-binary` for `ee0533c0`, musl, 64-sample blocks, all 16 Twist engines: aarch64 runner (`ubuntu-24.04-arm`) 8 voices threaded 80.1-120.6 us per block (6.0-9.0 % of a core), 4 voices inline 38.0-58.0 us (2.8-4.3 %); x86_64 runner 8 voices 72.0-132.7 us, 4 voices 31.0-57.1 us; both PASS, 0 fallbacks, 0 voices shed. The arm runner is a server core, not a Cortex-A53. Not measured on a Pi.

## Surge worker non-blocking 2026-12-03 (archive#surge-worker-nonblocking-2026-12-03)

Host x86-64, Surge `5bc43b6a`, 64-sample blocks at 48 kHz. `costprobe` (median of three thirds of a held chord, wall time), two runs after the change: 8 voices 82.9 / 73.9 us, 4 voices 42.0 / 41.7, 1 voice 30.3 / 24.1 (before, ADR-058 build: 82-85, about 46, 30-32). Callgrind, 1 voice held: `ProcessFBQuad<7>` (wide) -> `ProcessFBQuad<0>` (serial 1); Huovilainen 2010 ladder 28,934,484 -> 14,467,284 instructions. Remaining render items at 1 voice: Reverb2 5.4 %, Delay 4.2 % (now off after 12 s at default space), `SurgeSynthesizer::process` 3.9 %, Plaits VA 3.7 %. `envprobe` (RMS per 100 ms, held note then release), old vs new: default, filter zones, engine 0.1875 + drive 0.8, engine 0.3125/0.9375, space 0.9: held within 3 %, release tails within 0.003. `surge_bench 8 64 48000 16 1`: worst 151.8 us (11.4 %), PASS, 0 voices shed; `surge_bench 4 64 48000 16 0`: worst 146.9 us (11.0 %), PASS, governor shed 3 (one spike on the shared host). `paceprobe` (worker FIFO 80 on core 3, caller FIFO 81, `clock_nanosleep` 1.333 ms pacing, 6 s, 2,989 counted blocks): no grace, 1/4/8 voices: 25/17/5 late; 15 % grace: 8/16/11 late. Late blocks coincide with caller wake lags of 1.1-3.9 ms (hypervisor steal), and several fell before any note. Not measured on a Pi.

## Pi 3 freeze 2026-12-03 (archive#pi3-freeze-2026-12-03)

Report: Pi 3B booted from SD (not netbooted), several USB audio adaptors, whole box frozen after the third loop of several tracks, once with one loop playing; no USB drive. Host repro, x86-64 glibc build at `d5f2090c` with `-fsanitize=address,undefined` on aloop sources (Surge unsanitized), `instrument_device = null` (runs faster than real time), Surge engaged, notes injected on `tcp/9401` while recording: loops of 1.5/1.5/4 s wall with SHIFT held on the third, with 70 then 71 held on the third, erase-hold of loop 2 then re-record plus a fourth loop, and eight loops; plus 2/2/7 s with a 30 s tail. All alive afterwards, 0 xruns, 0 sanitizer reports, pool free 1,997-3,619 of 4,096 chunks. Sources: dwc_otg threaded-IRQ lockup patch (https://osadl.org/monitoring/patches/r7s3/usb-dwc_otg-fix-system-lockup-when-interrupts-are-threaded.patch.html, raspberrypi/linux commit 05dd5c4), Pi 3B 6.6 dwc_otg freeze (https://github.com/raspberrypi/linux/issues/6172, first bad 6.6.8, open; `dwc2` reported as the reliable workaround), `sched_rt_runtime_us = -1` (https://access.redhat.com/solutions/1604133).

## Pi 3 synth soak 2026-12-04 (archive#pi3-synth-soak-2026-12-04)

Pi 3B+ booted from SD, `uname` 6.12.119-aloop-rt+ PREEMPT_RT, `sched_rt_runtime_us` 950000, USB host bound to `dwc2` (the built-in `dwc_otg` banner still prints at 1.4 s), M-Audio AIR 192 4 (S32_LE, 48 kHz, 64-sample period, 128 buffer), the only USB audio adapter connected. Load: 3 loops, Surge engaged, 1-note, 4-note and 8-note holds and both dial layers swept through `tcp/9401`; one row every 10-30 s from `/run/aloop/status.json`; no SSH session during the run except where stated. Idle with no loops: 0 xruns in 30 s; audio thread 20 % of core 1, `irq/51-dwc2_hsotg:usb1` 23 % of core 0, `irq/51-3f980000.usb` 10 % of core 2.

- Flashed image, commit `2b948ba9` (CI binary, Surge inline on the audio core): 1760 s, xruns 33 -> 2506 (1.41/s), core 1 busy 38 % with notes held (max 47), synth load 0.33, voice cap 1 in 92 of 95 rows, shed 58, late 0, arena fallbacks 0, USB irq about 10300/s, 67 C, no freeze.
- Core-count fix, source of `565b2083` built in a local Alpine 3.20 aarch64 chroot (md5 `ed1f92cd`), Surge on core 3: 1909 s, xruns 2 -> 7515 (3.9/s; 3.3/s after the first 40 s), in bursts of up to 718 per 9 s between flat stretches of up to 270 s, core 1 busy 21 % loops only and 38 % average (max 46) with notes, synth load max 0.61, voice cap 2-4, shed 33, late 2342, arena fallbacks 0, USB irq about 10500/s, 69 C, no freeze.
- Same fix binary, 150 s windows: loops only 2 xruns; 4-note synth 78 in the first 30 s, then 0 for 106 s; an SSH window at the end of the phase coincided with 453 more. Inline binary, same windows: loops only 0 (4 with the USB irq threads at FIFO 92), synth 87 and 128 (irq at FIFO 92). Raising the USB irq priority does not help.

## Pi 3B Surge engine sweep 2026-12-04 (archive#pi3-surge-engines-2026-12-04)

Source of `565b2083` (local Alpine 3.20 aarch64 build, md5 `ed1f92cd`), AIR 192, 3 loops, Surge engaged, dial 1 stepped through 16 values with one note held 3 s each (`tcp/9401`, `/run/aloop/status.json`). Every step published a non-zero synth peak (0.026-0.132), load 0.28-0.40, voice cap 4, shed 0, arena fallbacks 0, late 6 in total, core 1 busy 28-41 %. Xruns 2 -> 985: all 983 in the first 12 s after engaging (which began 3 s after the SSH window closed), then 0 over the remaining 54 s. Both dial layers (8 dials each) were swept every cycle of the 30 minute soak (archive#pi3-synth-soak-2026-12-04).

## Pi 3B non-blocking synth witness 2026-12-04 (archive#pi3-surge-nonblocking-2026-12-04)

Same build and setup as archive#pi3-surge-engines-2026-12-04, fresh `aloop` restart, 3 loops, rows every 15 s. One note held 60 s: xruns 2 -> 2476 in two bursts (660 in the first 15 s, 0 for 45 s, 1790 in the last 15 s), synth late 1, load 0.33-0.44, shed 0, voice cap 4, core 1 busy 34-39 %. Four notes held 60 s: xruns 2544 -> 2972 (all in the first 30 s), synth late 1 -> 295 (about 4.9/s), load 0.59-0.63, shed 0, voice cap 4, core 1 busy 41-45 %. `[diag-gap]` lines grew about 61 per 60 s in every phase, which is its 1/s rate limit, mostly `readi gap=2ms`. An xrun burst with synth late at 1 is not caused by the synth worker missing a block. Focusrite analogue 1 on the dispatcher host carries the Pi output: median RMS -11 dBFS (1 note), -6 dBFS (4 and 8 notes), -59 dBFS with the notes released.

## Pi 3B Surge efficiency witness 2026-12-04 (archive#pi3-surge-efficiency-2026-12-04)

Boot line `[synth] surge engine ready: 32-sample blocks, 4 voices, 48000 Hz`. CI `build-binary` run 47273125086 (`2b948ba9`, aarch64 runner, not the Pi): `surge_bench` 8 voices threaded 114.6 us per 64-sample block (8.6 %), 4 voices inline 54.3 us (4.1 %), shed 0, PASS. On the Pi 3B with the source of `565b2083`, default ladder filter, an 8-note chord held 60 s with 3 loops: 0 xruns (2972 flat), synth load 0.43-0.47 (0.62 at release), voice cap 3, shed 1, synth late 310 -> 467, arena fallbacks 0, core 1 busy 37-45 %. The 4-note figures are in archive#pi3-surge-nonblocking-2026-12-04. Not done: the by-ear ladder comparison at high resonance.

## MPK Mini mk3 on the Pi 3B, 2026-12-04 (archive#mpk-absent-pi3b-2026-12-04)

After the reported re-seat, the Pi 3B's USB bus held only the hubs 0424:2514 (two) and 0424:7800, APC Key 25 `09e8:0027`, M-Audio AIR 192 4 `0763:410b` and Crystalfontz CFA635 `223b:000b`; no `09e8:0049` or `09e8:1049`, no rawmidi port beyond the APC's, and `dmesg` held no USB connect, disconnect, descriptor, over-current or enumeration-error line after the first 5 s of a 7553 s boot. The dispatcher host's bus does not list it either. Named cause: the Pi never saw a connect event, so the unit is not electrically connected to it (unplugged, on another machine, or a cable without data or power); the 2026-11-28 `error -32` did not recur. The stored-program SysEx query was not sent, and the profile numbers stay unwitnessed.

## Pi 3B synth thread A/B 2026-12-04 (archive#pi3-synth-thread-ab-2026-12-04)

Source of `565b2083` on the Pi 3B (AIR 192, 3 loops, 4-core layout in every mode), `synth_core = -1` appended to `/etc/aloop.conf` for the inline runs, each run a fresh restart then four cycles of 1 note 15 s and 4 notes 15 s with no SSH session open. Inline: xruns 2 -> 84 and 2 -> 110 (0.6-0.8/s), spread over every interval, synth late 0. Worker on core 3: 2 -> 2306 (2030 in the first 15 s with late 0, then 0 for 90 s, then 274) and 2 -> 156 (two steps of 76 and 78, 0 otherwise), synth late 219 and 288. `/proc/asound/card0/pcm0p/sub0/status` playback `delay` sampled between 5 and 160 frames of the 128-frame buffer across both modes. The playback stream starts on its first period (`start_threshold` 64) with no prefill, and an xrun recovers only the stream that failed, so the playback cushion after a start or a recovery is whatever phase results. That this indeterminate cushion sustains the bursts is a hypothesis, not a witness; a defined restart of both streams with a fixed playback prefill raises latency in the low-cushion states and waits for the owner.

<a id="pi3-focusrite-spikes-2026-12-04"></a>
## pi3-focusrite-spikes-2026-12-04

Pi 3B+ flashed from 2b948ba9, binary hot-deployed from CI build-binary run 47288834601 (f473e5e3, same source as feacf88c; md5 8f474a45), AIR 192 output into Focusrite input 1. Per config: `sh synth-notes.sh 2 2 core3|inline` on the device (restart, engage Surge, 40 s of 8 s single note C4 and 8 s four-note chord with 2 s gaps, velocity 0x64, twice), `sh tools/pi-window/capture.sh <raw> 75` on the host, `node tools/pi-window/score.js <raw> <hyperagent>/scripts/discontinuity-spikes.cjs 40` (channel 1 extracted from the 20-channel stream; 40 s from note onset).

| config | spikes / 40 s | per minute | single note, 14 s steady, per minute | chord, 14 s steady, per minute | full-scale samples |
|---|---|---|---|---|---|
| default, Surge on core 3 | 1064 | 1596 | 2224 | 1676 (clipped) | 35348 |
| `synth_core = -1` | 59 | 88.5 | 77 | 99 | 13 |

Device xruns over the same 40 s on core 3: 2 -> 3223, synth late 58, voice cap 4. Four-note chords on core 3 drive Focusrite input 1 to full scale (its pad and Air settings are left alone), so the single-note column is the unclipped comparison; `synth_core = -1` capped the chord at fewer voices.

`discontinuity-spikes.cjs` seeds its local RMS with the first 10 ms but then adds from 20 ms, so the second 10 ms of its input stays subtracted for the whole file. A slice that starts mid-note reads up to 3.7 times too many spikes (8224 against 2224 per minute here). `score.js` prefixes 40 ms of zeros to each slice, which makes the term zero, and drops spikes inside the prefix.

<a id="pi3-midi-activity-spikes-2026-12-04"></a>
## pi3-midi-activity-spikes-2026-12-04

Same rig and binary as [pi3-focusrite-spikes-2026-12-04](#pi3-focusrite-spikes-2026-12-04) (f473e5e3). Device: `sh midi-ab.sh 4 <config> <flood>` (all eight dials set to 0x40 first, then `midi-player` plays the same 40 s of notes through `tcp/9401`); with flood on, the same connection adds one dial CC every 5 ms at the unchanged value 0x40 and a pad 6 press or release every 125 ms (7163 to 7173 CC, 288 pad messages). Host: `capture.sh` and `score.js ... 40`. The traffic is injected: it runs dispatch and the controller LED output, not USB MIDI input from the APC Key 25.

| config | MIDI traffic | spikes per minute | single note steady | chord steady | device xruns over the run |
|---|---|---|---|---|---|
| synth_core = -1 | notes only | 231 | 304 | 266 | 2 -> 49 |
| synth_core = -1 | notes + flood | 987 | 1123 | 1226 | 2 -> 230 |
| default, core 3 | notes only | 444 | 377 | 626 | 2 -> 129 |
| default, core 3 | notes + flood | 2831 | 3124 | 3887 | 2 -> 3745 |

MIDI traffic raises the count 4.3 times with the inline synth and 6.4 times on core 3. The core-3 quiet-MIDI figure here (444) and in the baseline above (1596) are the same code with different dial settings and one run each: core-3 counts vary several-fold between runs. MIDI service time stayed at or under 428 us (`midi.max_input_us`).

APC Key 25 on this boot: USB 09e8:0027, ALSA card 1 `A25` ("AKAI PROFESSIONAL,LP APC Key 25"), `/dev/snd/midiC1D0`, held by aloop, input overruns 0. `amidi` and `aconnect` are not in the image and the kernel has no sequencer node. `midi.events` did not move while untouched; notes and CC from the unit itself are not witnessed.

<a id="pi3-head-start-spikes-2026-12-04"></a>
## pi3-head-start-spikes-2026-12-04

`duplex_restart = 1` (feb6b340, CI build-binary run 47333628585, md5 b4272d20): both streams are dropped, prepared and restarted with a two-period playback prefill (one period beyond the one being captured) at start and after any xrun. Same rig, notes and scoring as [pi3-midi-activity-spikes-2026-12-04](#pi3-midi-activity-spikes-2026-12-04), 40 s per run, notes only; `tools/pi-window/series.sh`.

| config | spikes per minute (each run) | device xruns over the run | ALSA round trip, samples | looper latency bias, samples |
|---|---|---|---|---|
| core 3, switch off | 812, 600 | 622, 425 | 174.8, 171.0 | 238.8, 235.0 |
| core 3, switch on | 3347, 3365 | 3150, 3161 | 115.5, 115.6 | 179.5, 179.6 |
| synth_core = -1, switch off | 261 | 89 | 173.2 | 237.2 |
| synth_core = -1, switch on | 3054 | 3337 | 104.3 | 168.3 |

The fixed one-period head start is worse by 4 to 12 times. Its latency cost is negative: 55 to 69 samples (1.1 to 1.4 ms) less round trip, which is the cushion it lost. A running stream that has not just restarted queues about one period more than this prefill. The switch stays off.

<a id="pi3-midi-split-spikes-2026-12-04"></a>
## pi3-midi-split-spikes-2026-12-04

Same binary b4272d20, switch off, one 40 s run each.

| config | traffic added to the notes | spikes per minute | device xruns | controller output bytes |
|---|---|---|---|---|
| synth_core = -1 | none | 261 | 89 | 534 |
| synth_core = -1 | dial CC, 180/s | 893 | 231 | 534 |
| synth_core = -1 | pad 6 presses, 4/s | 317 | 62 | 1005 |
| core 3 | none | 600, 812 | 425, 622 | 534 |
| core 3 | dial CC | 2175 | 2576 | 534 |
| core 3 | pad 6 presses | 1529 | 1900 | 1005 |

Dial CC raises the count most and causes no controller output, so LED traffic over USB is not the main cause. Threads on the device: MIDI input SCHED_FIFO 90 and one more SCHED_FIFO 94 on cores 0 and 2, audio 95 on core 1, Surge worker 95 on core 3, the USB interrupt threads (`irq/51-3f980000.usb`, `irq/51-dwc2_hsotg:usb1`) SCHED_FIFO 50 on core 0.

<a id="pi3-midi-priority-2026-12-04"></a>
## pi3-midi-priority-2026-12-04

Binary b4272d20 (feb6b340), switch off; thread priorities changed at run time with `tools/pi-window/retune.c`, 40 s per run, `series.sh` entries `config:flood:tune`. Flood 1 is the dial CC flood, flood 4 the same rate on a CC number bound to nothing.

| config | threads (input, clock) | traffic | spikes per minute | device xruns |
|---|---|---|---|---|
| synth_core = -1 | 90, 94 | none | 231, 261 | 49, 89 |
| synth_core = -1 | 90, 94 | dial CC | 893, 885 | 231, 344 |
| synth_core = -1 | 90, 94 | unbound CC | 920 | 252 |
| synth_core = -1 | 40, 94 | dial CC | 347 | 106 |
| synth_core = -1 | 90 pinned to core 2, 94 | dial CC | 1611 | 766 |
| synth_core = -1 | 40, 41 | dial CC | 353 | 83 |
| synth_core = -1 | 40, 41 | none | 186 | 74 |
| core 3 | 90, 94 | none | 444, 812, 600 | 129, 622, 425 |
| core 3 | 90, 94 | dial CC | 2831, 2175, 2661 | 3745, 2576, 3573 |
| core 3 | 40, 41 | none | 350 | 125 |
| core 3 | 40, 41 | dial CC | 1182 | 1104 |

An unbound CC costs as much as a dial CC, so the cost is the wake of the MIDI thread, not what the message does. On core 3 the flood still leaves 1182 per minute.

<a id="pi3-midi-priority-built-2026-12-04"></a>
## pi3-midi-priority-built-2026-12-04

7ddafec7 (CI build-binary run 47339397222, md5 bc46cb21), threads read back on the device: MIDI input 40, MIDI clock 41, audio 95. Same notes and 40 s as above; the earlier column is the same rig on the 90/94 binaries.

| config | traffic | spikes per minute, 90/94 | spikes per minute, 7ddafec7 | device xruns, 7ddafec7 |
|---|---|---|---|---|
| synth_core = -1 | none | 231, 261 | 155 | 46 |
| synth_core = -1 | dial CC | 885, 893 | 350 | 105 |
| core 3 | none | 444, 600, 812 | 401 | 227 |
| core 3 | dial CC | 2175, 2661, 2831 | 503 | 147 |

With the synth inline, MIDI traffic still raises the count 2.3 times; on core 3 the gap is within the run-to-run spread.

<a id="pi3-cpu-ladder-2026-12-04"></a>
## pi3-cpu-ladder-2026-12-04

7ddafec7, `synth_core = -1`, one loop of a single synth note, `sh cpu-ladder.sh 4 inline` on the device (13 s steps), 55 s capture, `ladder-score.js` over 10 s inside each step. `audio core` is aloop's compute share (`core_busy`), `all cores` from `/proc/stat`.

| step | audio core | all cores | spikes per minute | device xruns in the step |
|---|---|---|---|---|
| loop only | 17 % | 21 % | 36, 38 | 0 |
| loop + 1 note | 33 % | 38 % | 96 | 0 |
| loop + 4-note chord (1 voice) | 31 % | 38 % | 204 | 26 |

Steps of 2 to 3 samples (for example -0.446 to 0.013) occur at irregular times in windows where ALSA counted no xrun, so some pops are not xruns. Their cause is not confirmed: the inline synth has no late blocks, flush-to-zero is set on the audio thread and the Surge worker, and the loop seam and the patch itself are not excluded. The kernel logs rate-limited `retire_capture_urb` messages in some runs; none appeared during a later run that still counted 164 per minute, so they do not account for the residual.

<a id="pi3-process-cut-2026-12-04"></a>
## pi3-process-cut-2026-12-04

Pi 3B, long-running userspace processes: before init, syslogd, sshd, autoap.sh, hostapd, dnsmasq, six gettys and aloop (13); after cutting `tty2`-`tty6` from `/etc/inittab`, 8. OpenRC services 15 (sysinit 5, boot 7, default 3) and 3 `local.d` scripts, unchanged. Memory in use moved 120 kB. Start command: none at boot (the `aloop` service starts itself); by hand `rc-service aloop restart`. Applied live and in `image/lib-boot-tree.sh` (not yet booted from a built image). One run after the cut (`synth_core = -1`, no MIDI traffic, 29 s scored) read 164 spikes per minute against 155 before.

<a id="pi3-pop-attribution-2026-12-04"></a>
## pi3-pop-attribution-2026-12-04

Pi 3B+, AIR 192 into Focusrite input 1, `synth-notes.sh 15 2 inline|core3`, 60 s capture, hyperagent `discontinuity-spikes.cjs` at f9f579e. 645475a0 adds the tap (`debug_tap_seconds = 45`: master, synth, loop and input chain, plus xrun and late-block marks). `attribute.js` fits a 128-tap filter from the tap to the 33 ms before each capture spike (control residual 0.0017, the capture noise floor) and asks whether a time shift explains the samples after it. Logs: `docs/pi3-synth-2026-12-04/tap-attribution-7ddafec7-645475a0.log`, `usb-irq-priority-ab-645475a0.log`.

| run, one 40 s each | Focusrite spikes | per minute | device xruns at end | spikes in aloop output (45 s) | clean time shifts (+6 samples) |
|---|---|---|---|---|---|
| 7ddafec7 core 3 | 2106 | 3159 | 1521 | no tap | no tap |
| 7ddafec7 inline | 66 | 99 | 26 | no tap | no tap |
| 645475a0 core 3 | 4394 | 6591 | 3807 | 94, all synth, 79 at a block edge | 0 |
| 645475a0 inline | 100 | 150 | 48 | 14, at note onsets | 33 (25) |
| 645475a0 inline, USB threads FIFO 90 | 39 | 58.5 | 11 | 17 | 22 (14) |
| 645475a0 core 3, USB threads FIFO 90 | 5180 | 7770 | 4670 | 100 | 0 |
| 645475a0 inline, USB threads FIFO 50 | 36 | 54 | 17 | 12 | 13 (9) |
| 645475a0 core 3, USB threads FIFO 50 | 528 | 792 | 63 | 74, 49 late blocks | 9 (4) |

- Pops without xruns: after the spike the analog output matches aloop's own output shifted by +6 samples (one 125 us USB microframe skipped) or by about -24 to -36 (inserted), down to the noise floor. aloop wrote the samples; they were lost or delayed on the USB playback path, and ALSA counted nothing.
- Core 3 digital pops are late synth blocks replaced by silence (46 silent blocks after signal against 94 spikes in the first tapped run).
- Core 3 totals follow an xrun storm that begins at the first note and ends anywhere from 8 s to the end of the run; loop and input channels of the tap carry no spikes. Its cause is not found.
- Raising `irq/51-*` from FIFO 50 to 90 shows no gain: inline 39 against 36, and two inline runs at 50 read 100 and 36, so one run per side cannot resolve less than about 3 times.
- `irq 51` (dwc2) arrives about 2600 times per second on each of the four cores, isolated ones included; `echo 4 > /proc/irq/51/smp_affinity` is refused (`irq-affinity-refused-7ddafec7.log`). The downstream `bcm2836_arm_irqchip_spin_gpu_irq` rotates the shared GPU interrupt over every active core; 730e2609 limits it to housekeeping cores in the CI kernel, not yet booted.

<a id="pi3-usb-microframe-loss-2026-12-04"></a>
## pi3-usb-microframe-loss-2026-12-04

645475a0, `synth_core = 3`, engaged state as left by the last run, no notes. `usb-gaps.sh 30` counts, on the AIR 192 playback endpoint, completed URBs whose usbmon start frame is not the previous one plus the packet count; `skipped_frames` sums the positive gaps. `usb-ab.sh` unbinds the named hub ports for one window and rebinds them (1-1.1.1 lan78xx, high speed; 1-1.1.2 APC Key 25 and 1-1.1.3 Crystalfontz, full speed). No SSH window was open in the last series. Log: `docs/pi3-synth-2026-12-04/usb-microframe-loss-645475a0.log`.

| bound during the window | skipped microframes per 30 s, each window |
|---|---|
| everything | 392, 339, 610, 1120, 570, 0, 0 |
| neither full-speed device | 0, 0, 0, 0, 0 |
| Crystalfontz the only full-speed device (APC25 unbound, Ethernet bound or not) | 1834, 0, 0, 466 |
| APC25 the only full-speed device (Crystalfontz unbound, Ethernet bound or not) | 1, 2813, 16, 709 |
| both full-speed devices, no Ethernet | 531 |

- Either full-speed device is enough; the high-speed Ethernet alone is not. A zero window with a full-speed device bound proves nothing: everything-bound also read 0 in two of seven.
- dwc2 interrupts per second: 10634 everything bound, 9764 without the Crystalfontz, 8014 without both full-speed devices (SOF alone is 8000).
- xruns counted by ALSA during every window: 0. The Focusrite attribution of the same loss is [pi3-pop-attribution-2026-12-04](#pi3-pop-attribution-2026-12-04).
- Not fixed. Candidates, none measured: delay NAKed full-speed bulk retries longer in dwc2 (`DWC2_RETRY_WAIT_DELAY`, CI kernel), keep no read pending on the Crystalfontz except while awaiting its reply.
- On a188b326 with the Crystalfontz port left closed (`display = off`, `usb-display-ab-a188b326.log`) windows read 0, 0, 1, 537 against 0, 476, 425, 501 with the display running: the APC Key 25 alone still costs microframes, so changing how aloop talks to the display cannot close this.

<a id="pi3-playback-refill-2026-12-04"></a>
## pi3-playback-refill-2026-12-04

e0abb80f, core 3, `playback_refill = 1` against the default, alternating, one 40 s run each; the refill writes one silence period and then the lost block after `snd_pcm_recover` on playback. Log: `docs/pi3-synth-2026-12-04/playback-refill-ab-e0abb80f.log`.

| run | device xruns | settled round trip, samples | single-note 7 s windows, spikes per minute | four-voice chord windows | Focusrite spikes / 40 s |
|---|---|---|---|---|---|
| off | 107 | 171.6 | 394, 17 | 1474, 1483 | 530 |
| on | 3 | 184.5 | 34, 60 | 1620, 1629 | 453 |
| off | 831 | 173.0 | 7226, 9 | 1089, 1414 | 1255 |
| on | 3 | 181.5 | 43, 17 | 1517, 1509 | 415 |
| inline (645475a0, two runs) | 48, 17 | not read | 60, 231 and 34, 17 | 51, 69 and 43, 51 (capped at one voice) | 100, 36 |

- The storm after the first underrun is playback restarting with nothing queued; refilling ends it. A whole period settles 8 to 13 samples longer, so that form is not acceptable as a default.
- Chord windows on core 3 are capture clipping, not the Pi: Focusrite input 1 reads full scale (4891 to 15625 samples per 7 s) while aloop's master peaks at 0.48 to 0.50 of full scale. Capture over aloop output is about 2 (+6 dB), set by the Focusrite input 1 gain knob and its Air stage; both were left as found.
- With the refill the unclipped single-note windows on core 3 read the inline level.

<a id="pi3-thermal-soft-limit-2026-12-04"></a>
## pi3-thermal-soft-limit-2026-12-04

Idle aloop at 63 to 64 C: `throttled=0x80008`, ARM measured 1200000000 Hz while every `scaling_cur_freq` read 1400000 (`docs/pi3-synth-2026-12-04/thermal-soft-limit.log`; probe `tools/pi-window/throttled.c`, static build, `/dev/vcio`). The 3B+ firmware drops the ARM above `temp_soft_limit`, default 60. With `temp_soft_limit=70` and a reboot: 1400000000 Hz, `throttled=0x0`, 66.6 C; under the note runs 68.8 to 69.8 C and `0x80000` (the limit was touched), 1.4 GHz at every sample. Every Pi 3 figure measured before this on 2026-12-04 ran at 1.2 GHz. The margin to 70 C is about 1 C: cooling decides whether the clock holds.

<a id="pi3-full-clock-refill-2026-12-04"></a>
## pi3-full-clock-refill-2026-12-04

c99956c0, 1.4 GHz, refill of the pre-underrun queue depth, one 40 s run each in table order. Log: `docs/pi3-synth-2026-12-04/full-clock-ab-c99956c0.log`.

| run | device xruns | late synth blocks | settled round trip, samples | single-note 7 s windows, spikes per minute | digital spikes in the tap |
|---|---|---|---|---|---|
| core 3, refill off | 2 | 5 | 175.8 | 60, 26 | 16 |
| core 3, refill on | 2 | 6 | 177.2 | 77, 51 | 14 |
| core 3, refill off | 1464 | 15 | 176.5 | 10251, 43 | 15 |
| core 3, refill on | 4 | 14 | 173.4 | 60, 34 | 15 |
| inline | 48 | 0 | 180.0 | 180, 9 | 18 |

- Late synth blocks at 1.2 GHz were 32 to 58 per run; at 1.4 GHz 5 to 15.
- The queue-depth refill adds no measurable latency; across both clocks four refill runs had 2 to 4 xruns, four runs without had 2, 107, 831 and 1464. It is the default (`playback_refill = 0` turns it off).
- Core 3 single-note windows and tap digital spikes now read the inline level. Four-voice chord windows still clip the capture; inline sheds to fewer voices, so chords are not comparable between the two.

<a id="pi3-midi-flood-split-2026-12-04"></a>
## pi3-midi-flood-split-2026-12-04

25a795c7, 1.4 GHz, one 40 s Focusrite run per cell. Logs: `docs/pi3-synth-2026-12-04/midi-ab-full-clock-25a795c7.log`, `midi-flood-split-25a795c7.log`.

| injected during the notes | spikes per minute | lost-microframe (+6 sample) shifts |
|---|---|---|
| notes only | 188, 182, 198, 168 | 93, 61 |
| pad 6 toggled every 125 ms | 202 | 70 |
| dial CC every 5 ms | 420 | 102 |
| unbound CC every 5 ms, into aloop over tcp/9401 | 468, 515 | 121 (the 515 run) |
| the same bytes every 5 ms over UDP to another process | 248, 248 | 99, 87 |
| all of the first three together | 447, 539 | not read |

- Tap digital spikes were 0 or 1 in the single-part runs: the extra spikes arise after aloop's output.
- A stream of 200 messages per second costs the same whether the CC is bound or not. The same traffic outside aloop raises the count far less.
- Per-thread CPU over 10 s, notes only -> CC into aloop: MIDI input thread 177 -> 800 ms (about 175 us per message), both dwc2 interrupt threads 4577 -> 5037 ms, audio and Surge threads 11102 -> 11764 ms.
- The thread ran its whole housekeeping and LED pass once per received message; it now runs it at most every 10 ms.
- The injection is TCP over loopback, not the APC Key 25's USB path.
- With the 10 ms cap (5a0b3f9e, `midi-coalesce-5a0b3f9e.log`) the CC stream costs the MIDI input thread 612 ms per 10 s instead of 800, and reads 550 and 522 spikes per minute against 202 notes only: not fixed. What remains moves with the messages themselves: the TCP sender spends 470 ms, both dwc2 threads gain 440 ms and the audio and Surge threads 740 ms for the same work. A CC stream from the APC Key 25's own USB endpoint has not been measured; it needs hands on the unit.

<a id="pi3-trial-boot-image-2026-12-04"></a>
## pi3-trial-boot-image-2026-12-04

The pi3 SD tree of build-image run 47388197520 (530219a8) was copied beside the running SD files and booted once with `reboot '0 tryboot'` (`tools/pi-window/stage-tryboot.sh`, `reboot-arg.c`; a failed trial returns to the old set on a power cycle), then swapped in with `promote-tryboot.sh`, leaving the previous set as the tryboot fallback. Log: `docs/pi3-synth-2026-12-04/trial-boot-image-530219a8.log`.

| setting | expected | read on 6.12.120-aloop-rt+ |
|---|---|---|
| `uname -v` | PREEMPT_RT | `#1 SMP PREEMPT_RT Fri Dec  4 15:15:24 UTC 2026` |
| isolated, nohz_full | 1,3 | 1,3 and 1,3 |
| governor, clock, all four cores | performance, 1400000 | performance, 1400000; measured 1400146000 Hz, `throttled=0x0`, 68.7 C |
| `sched_rt_runtime_us` | 950000/1000000 | 950000/1000000 |
| `snd-usb-audio lowlatency` | Y | Y |
| irq 51 (dwc2) per 5 s | none on cores 1 and 3 | 27600, 0, 27617, 0 (before: about 13900 on each of the four) |
| any device irq on core 3 | none | none; the timer and IPI lines read 0 on core 3 as well |
| core count in rt-tune and aloop | 4 | `[rt-tune] 4 CPU core(s)`, `[aloop] 4 CPU core(s): audio on core 1, user FX on core 3` |
| threads on core 3 | Surge worker only, besides per-CPU kernel threads | one aloop thread (FIFO 95), plus cpuhp, irq_work, migration, rcuc, ksoftirqd, kworker, backlog_napi |

- `/proc/irq/*/smp_affinity` still reads `f`: the steering is in the patched chip driver, and rt-tune logs `0 accepted, 3 refused`.
- Processes on this image: init, syslogd, sshd, aloop, autoap.sh, hostapd, dnsmasq, one getty (8; 13 on the old SD set). OpenRC services 16 (sysinit 5, boot 8 with loopback, default 3), `local.d` scripts 3.

<a id="pi3-patched-kernel-core3-2026-12-04"></a>
## pi3-patched-kernel-core3-2026-12-04

5a0b3f9e on 6.12.120-aloop-rt+ with `irq-bcm2836` patched (no device interrupt on cores 1 and 3), 1.4 GHz in every sample, one 40 s run per row. Log: `docs/pi3-synth-2026-12-04/patched-kernel-core3-inline-5a0b3f9e.log`.

| run | xruns | late synth blocks | single-note 7 s windows, spikes per minute | tap digital spikes | whole 40 s, Focusrite spikes | temperature, C |
|---|---|---|---|---|---|---|
| core 3 | 4 | 5 | 26, 60 | 16 | 455 | 69.8 |
| inline | 9 | 0 | 34, 69 | 18 | 39 | 69.8 |
| core 3 | 4 | 10 | 137, 51 | 13 | 478 | 70.9 |
| inline | 9 | 0 | 34, 26 | 21 | 41 | 69.8 |

- Against the old kernel the inline runs fell from 48 xruns and 93 to 100 whole-run spikes to 9 and about 40.
- Core 3 reads the inline level on single notes, digital spikes and xruns. The whole-run difference is the four-note chords: only core 3 holds four voices (inline sheds), aloop's master peaks at 0.45 to 0.50 and Focusrite input 1 sits at full scale (about 16800 samples per 7 s window).
- 70.9 C with `throttled=0x80000`: the soft limit is being touched under load. Cooling is the remaining margin.

<a id="pi3-surge-flags-2026-12-04"></a>
## pi3-surge-flags-2026-12-04

`surge_bench` (4 voices requested, 64-sample blocks, inline) from workflow `surge-flags-bench` run 47397495816 (cf90d615), on Pi 3B+ core 3 with aloop stopped, two rounds each. Engines 3 to 15 held one voice in every run, so their time is CPU per voice. Log: `docs/pi3-synth-2026-12-04/surge-flags-cf90d615.log`.

| build | mean ns per block per voice, round 1 and 2 |
|---|---|
| baseline (`-O3 -fno-math-errno -fno-trapping-math`) | 241526, 248944 |
| `-mtune=cortex-a53` | 241722, 243762 |
| LTO | 237175, 244228 |
| both | 235107, 240529 |

- One voice costs about 18 % of a core at 1.4 GHz. The best variant is 3 % under the baseline, which moves 3 % between its own two rounds: not a gain that measures, so no flag changed.
- The firmware read 1.2 GHz before two of the eight runs (`throttled=0x80008`) with aloop stopped: the bench alone reaches the 70 C limit.
- Flush-to-zero is already set on the audio thread and the Surge worker; Surge's SSE code already maps to NEON.

<a id="pi3-trimmed-services-2026-12-04"></a>
## pi3-trimmed-services-2026-12-04

Image of 8527cf5f (build-image run 47398345327), booted by tryboot and then normally on the Pi 3B+. The overlay lists its services itself instead of stamping `.default_boot_services`. Log: `docs/pi3-synth-2026-12-04/trimmed-services-8527cf5f.log`.

| count | old SD set (2dc56b76) | image of 530219a8 | image of 8527cf5f |
|---|---|---|---|
| processes | 13 | 8 | 8 |
| OpenRC services | 15 | 16 | 13 (sysinit devfs mdev hwdrivers modloop; boot modules hostname loopback local syslog swclock; default aloop autoap sshd) |
| `local.d` scripts | 3 | 3 | 2 (rt-tune, usb-automount; the gadget script only ships to boards with a device port) |

- Cut: dmesg, sysctl, bootmisc, firstboot. swclock is added by the boot loader itself.
- Start: nothing to type, `aloop` starts at boot; by hand `rc-service aloop restart`.
- Spike check, 40 s runs: inline 41 and 35 (39 and 41 before the cut), core 3 437 (455 and 478); xruns 10, 11 and 4 (9, 9 and 4, 4).
- Working after the cut: aloop, AP 192.168.4.1, sshd, loopback, AIR 192 and APC Key 25 cards, `i2c_dev`. Not exercised: a USB stick for the recorder.

<a id="pi3-capture-clipping-2026-12-04"></a>
## pi3-capture-clipping-2026-12-04

Core 3, Focusrite input 1 reads aloop's master 11.1 dB up (fitted by RMS on single notes; the same figure in all six runs). `tools/pi-window/clip-model.js` applies that gain to the tapped output and clips it. Chord-window spikes per minute. Log: `docs/pi3-synth-2026-12-04/capture-clipping-6c685534.log`.

| chord | Focusrite capture | aloop output | output at capture gain | and clipped | peak at capture gain |
|---|---|---|---|---|---|
| 2 notes (two runs) | 446, 441 | 86, 90 | 291, 300 | 291, 300 | 0.95 |
| 3 notes | 1071 | 257 | 266 | 861 | 1.38 |
| 4 notes (three runs) | 1560, 1603, 1646 | 4, 17, 4 | 4, 17, 4 | 2027, 2061, 2100 | 1.64 to 1.81 |

- The four-note spikes are the capture clipping: aloop's own output has almost none, and clipping it at the capture gain produces more than the capture shows. So core 3 is not worse than inline there; inline sheds to one voice and never reaches the level.
- Four notes need input 1 about 6 dB down (peak 1.81 at the present gain). The gain knob is analog: an owner action. Pad and Air were not changed.
- The scorer's 0.02 floor and the chord's own waveform count too: 2 and 3 note chords score 86 to 300 a minute without any clipping.
- Note velocity does not change this patch's level (velocity 32 read the same full scale as 100).

<a id="pi3-surge-pgo-2026-12-04"></a>
## pi3-surge-pgo-2026-12-04

`surge_bench` from workflow `surge-flags-bench` run 47403169994 (b8fbc876), Pi 3B+ core 3, aloop stopped. Mean ns per 64-sample block over engines 3 to 15 (one voice each). Log: `docs/pi3-synth-2026-12-04/surge-pgo-b8fbc876.log`.

| build | round 1 | round 2 |
|---|---|---|
| baseline | 246546 | 246059 |
| profile guided | 235555 | 237077 |

- 4.1 % less CPU per voice (0.8 % of a core), and the two builds' own rounds differ by under 0.7 %. The bench output levels vary as much between two baseline runs as between builds.
- The profile is the bench's own run, so this is the trained case: a path the bench never plays is compiled as cold.
- Only the Surge tree takes the profile flags; aloop and the Faust engine compile as before. x86_64 CI is unchanged (not measured there).

<a id="dub-filter-resonance-2026-12-04"></a>
## dub-filter-resonance-2026-12-04

Resonance maximum raised 40 %: `lpQ12` tops at 11.2 (was 8.0), `lpQ24b` at 20.44 (was 14.6). Filter stage alone at full resonance, input -12 dBFS peak, host faust. Log: `docs/pi3-synth-2026-12-04/dub-filter-resonance.log`.

| low-pass dial, slope | noise peak old, new | saw peak old, new |
|---|---|---|
| 0.35, 12 dB | -13.6, -12.6 | -0.1, +1.1 |
| 0.35, 24 dB | -16.5, -15.6 | -2.4, -0.6 |
| 0.55, 12 dB | -7.3, -6.0 | -3.4, -2.3 |
| 0.55, 24 dB | -9.2, -7.7 | -5.3, -4.3 |
| 0.75, 12 dB | -1.1, -0.1 | -3.8, -3.5 |
| 0.75, 24 dB | -3.3, -1.9 | -6.5, -6.2 |

- Peaks rise 0.3 to 1.8 dB, rms 0.2 to 1.5 dB. One case now passes 0 dBFS: the saw at dial 0.35 on the 12 dB slope, +1.1 dB, 0.33 % of samples. Louder input than -12 dBFS peak goes over further at the resonance.
- Not measured on hardware; no high-pass resonance mapping exists.

<a id="pi3-surge-pgo-shipped-2026-12-04"></a>
## pi3-surge-pgo-shipped-2026-12-04

The bench from the release build of 40ce5b7b (build-binary run 47407706711) against the baseline bench, Pi 3B+ core 3, mean ns per 64-sample block per voice (engines 3 to 15): 239030 against 233050, 239228 against 231516. 2.5 and 3.2 % less, below the 4.1 % of the trial build. Log: `docs/pi3-synth-2026-12-04/surge-pgo-shipped-40ce5b7b.log`.

<a id="pi3-surge-pgo-spikes-2026-12-04"></a>
## pi3-surge-pgo-spikes-2026-12-04

40ce5b7b (profile-guided Surge) on the Pi 3B+, 40 s runs: inline 42 and 34 Focusrite spikes (39, 41, 41, 35 on the unguided 5a0b3f9e binary), core 3 461 (455, 478, 437), digital spikes in aloop's output 17, 13, 14 (11 to 21 before). No change in the count; the gain is CPU only. Log: `docs/pi3-synth-2026-12-04/surge-pgo-spikes-40ce5b7b.log`.

<a id="pi3-image-72ba2321-2026-12-04"></a>
## pi3-image-72ba2321-2026-12-04

The SD card now boots the image of 72ba2321 (build-image run 47410659027); the previous set (8527cf5f) is the tryboot fallback. Read after a normal reboot, log `docs/pi3-synth-2026-12-04/image-72ba2321-boot.log`.

| setting | expected | read |
|---|---|---|
| kernel | PREEMPT_RT | 6.12.120-aloop-rt+, `#1 SMP PREEMPT_RT Fri Dec 4 15:15:24 UTC 2026` |
| aloop | the 72ba2321 CI binary | md5 d869dc3b, equal |
| isolated, nohz_full | 1,3 | 1,3 and 1,3 |
| governor, clock | performance, 1.4 GHz | all four, 1400000 |
| `temp_soft_limit` | 70 | 70 |
| rt_runtime / period | 950000 / 1000000 | same |
| `snd_usb_audio` lowlatency | Y | Y |
| USB interrupt 51 | cores 0 and 2 only | cores 1 and 3 count 0 over 5 s |
| threads on core 3 | Surge worker and per-CPU kthreads | aloop, cpuhp, irq_work, migration, rcuc, ksoftirqd, backlog_napi |
| services, `local.d` | 13 and 2 | 13 and 2 (rt-tune, usb-automount) |

<a id="pi3-loop-seam-2026-12-04"></a>
## pi3-loop-seam-2026-12-04

Pops with no xrun, item S7: the loop wrap was a hard splice from the take's last sample to its first. On d869dc3b, a loop of one held note playing alone: aloop's tapped loop channel has 13 spikes in 11.6 periods of 149117 samples, 12 at one phase, the samples there stepping -0.097 to 0.093 within 7 samples and identical on every pass; the Focusrite capture has 28 spikes, 10 of them in one hundredth of the period over 11 periods. Log: `docs/pi3-synth-2026-12-04/loop-seam-d869dc3b.log`.

Fix (ADR-063), in the offline parity test: the largest second difference of a playing loop across its wraps falls from 0.316 to 0.0022, and engine and `dsp/loop.dsp` stay at -65.7 dB difference.

<a id="pi3-loop-seam-fixed-2026-12-04"></a>
## pi3-loop-seam-fixed-2026-12-04

b6cc2aaf (ADR-063) on the Pi 3B+, same loop-alone runs as [pi3-loop-seam-2026-12-04](#pi3-loop-seam-2026-12-04). Log: `docs/pi3-synth-2026-12-04/loop-seam-fixed-b6cc2aaf.log`.

| run, 40 s | spikes in aloop's loop channel (36 s) | Focusrite spikes folded on the period: total, largest hundredth | Focusrite spikes per minute, whole run |
|---|---|---|---|
| d869dc3b core 3 | 13, 12 at one phase | 28, 10 | 55.5 |
| b6cc2aaf core 3 | 1 | 22, 2 | 43.5 |
| b6cc2aaf inline | 1 | 15, 2 | 36 |

- The once-a-pass pop is gone from both the output and the capture. The remaining capture spikes sit at no particular phase.

<a id="pi3-midi-ab-seam-build-2026-12-04"></a>
## pi3-midi-ab-seam-build-2026-12-04

b6cc2aaf on core 3, one 40 s Focusrite capture each, alternating. Log: `docs/pi3-synth-2026-12-04/midi-ab-b6cc2aaf.log`.

| run | spikes per minute | spikes explained by a time shift after aloop | digital spikes in aloop's tap |
|---|---|---|---|
| MIDI off | 187.5, 157.5 | 95 of 125, 89 of 105 | 0, 0 |
| dial CC every 5 ms | 285, 337.5 | 109 of 190, 131 of 225 | 0, 0 |

- MIDI on and off still do not read within noise. None of the extra spikes is in aloop's own output.
- The MIDI input thread costs 205 ms per 14 s without the CC stream and 560-566 ms with it (about 97 us per message and wake; user time grows 150 ms, system time 200 ms), 2.6% of one core.

<a id="pi3-midi-sender-pin-2026-12-04"></a>
## pi3-midi-sender-pin-2026-12-04

Does the injection's TCP sender cost the extra spikes by sharing a core with USB handling? b6cc2aaf, core 3, one 40 s run per cell, one unbound CC every 5 ms. Log: `docs/pi3-synth-2026-12-04/midi-sender-pin-b6cc2aaf.log`.

| sender | spikes per minute |
|---|---|
| pinned to core 0 | 343.5, 382.5 |
| pinned to core 2 | 315, 348 |
| no CC stream | 207, 162 |

- Moving the sender does not bring MIDI on to MIDI off. The USB interrupt is delivered on both control cores, so neither placement avoids it.
- Still unmeasured: a CC stream from the APC Key 25's own USB endpoint, with no network stack in the path. It needs a person at the unit.

<a id="pi3-image-aeb1d64f-2026-12-05"></a>
## pi3-image-aeb1d64f-2026-12-05

The SD card now boots the aeb1d64f image (build-image run 47429304408), aloop md5 c927cd2b with the loop-seam fix of ADR-063. Trial boot, promotion, then a normal reboot with no apkovl argument: both read md5 c927cd2b, `#1 SMP PREEMPT_RT Fri Dec  4 15:15:24 UTC 2026`, cores 1 and 3 isolated, performance governor at 1.4 GHz, `temp_soft_limit=70`. The 72ba2321 set is the tryboot fallback. Log: `docs/pi3-synth-2026-12-04/image-aeb1d64f-boot.log`. The reboot was by software; a power cycle takes the same default boot files.

<a id="pi3-chords-new-gain-2026-12-05"></a>
## pi3-chords-new-gain-2026-12-05

Chords after the owner lowered Focusrite input 1. aloop md5 c927cd2b, core 3, one 40 s scored run per row. Log: `docs/pi3-synth-2026-12-04/chords-new-gain-c927cd2b.log`.

- Input 1 now reads 34.2 dB below aloop's tapped master; before it read 11.1 dB above ([pi3-capture-clipping-2026-12-04](#pi3-capture-clipping-2026-12-04)): 45 dB less, far more than 6. A four-note chord peaks at 0.011 of full scale, 0 clipped samples; the capture noise floor fell from -59 to -99 dBFS with it.
- The scorer's absolute threshold cannot trigger at that level, so `tools/pi-window/rescale.js` scales each capture digitally to 5.1 dB above the tap (6 dB under the old level) before scoring.

| chord | spikes per minute in the chord windows, before | now | whole run now | spikes per minute in aloop's own output, chord windows |
|---|---|---|---|---|
| four notes | 1560, 1603, 1646 | 34, 21 | 36, 33 | 26, 9 |
| three notes | 1071 | 103 | 74 | 150 |
| two notes | 446, 441 | 197 | 113 | 99 |

- The four-note figures before were capture clipping; with it gone, 12 of 24 and 9 of 22 remaining capture spikes sit on a spike in aloop's own output, and about 6 per run are time shifts after aloop (lost USB microframes).
- The three- and two-note runs carry more spikes in aloop's own output than the four-note runs. One run each; cause not found.

<a id="pi3-usb-queue-depth-2026-12-05"></a>
## pi3-usb-queue-depth-2026-12-05

Where the lost AIR playback microframes fall, on c927cd2b, core 3, 42 s per run, usbmon on the AIR 192 isochronous-out endpoint. Log: `docs/pi3-synth-2026-12-04/usb-queue-depth-c927cd2b.log`.

- MIDI flood off: 9 gaps, 10 skipped frames, all 9 at queue depth 0 at submit. MIDI flood (unbound CC every 5 ms): 296 gaps, 307 skipped frames; 251 of the gaps sit on URBs submitted with no other URB in flight.
- Reading: a URB submitted with nothing in flight means the previous URB had completed before the refill, so the next submit came late. That is consistent with dwc2 completion latency (the interrupt thread on cores 0 and 2) or a late playback fill. Not isolated, not fixed.
- Earlier usb-gaps.sh counts (`pi3-usb-microframe-loss-2026-12-04`) came from a different gap rule and are not comparable to these figures.

<a id="pi3-apc25-window-2026-12-05"></a>
## pi3-apc25-window-2026-12-05

The APC Key 25 enumerates on c927cd2b (card 1, A25, full speed, owner aloop) and aloop's output counter grows with LED traffic (Tx 52773 to 53589 over a 45 s window). No input arrived: the input counter stayed at 3597 and aloop's MIDI event counter at 4 through a 45 s window where the owner was asked to play. The capture is silent. Log: `docs/pi3-synth-2026-12-04/apc25-window-c927cd2b.log`. Repeat with the owner playing.

<a id="pi3-seam-fix-boot-record-2026-12-05"></a>
## pi3-seam-fix-boot-record-2026-12-05

Boot record for the seam fix on the SD card, read from the running Pi: one boot in volatile /var/log (current boot only), no apkovl or tryboot argument on the command line, aloop md5 c927cd2b, kernel 6.12.120-aloop-rt+. That boot followed a software reboot (`reboot`), not a power cycle: the Pi cannot be power-cycled from this host. The firmware path a power-on takes is the same default boot set, but the power-cycle witness is still owed.

<a id="pi3-apc25-window2-2026-12-05"></a>
## pi3-apc25-window2-2026-12-05

Second APC25 window on c927cd2b with a visible lead: banner, 30 s countdown, 45 s capture, the owner asked to play notes and CC. Rawmidi Rx stayed at 3597 before and after; aloop MIDI event count stayed at 4; the capture is silent (-99 dBFS, peak 0.000 in every 2 s block). Log: `docs/pi3-synth-2026-12-04/apc25-window2-c927cd2b.log`. LED output moved (Tx 56271 to 57354), so the output path works. No APC25 input reached aloop in either window. Whether the owner played in either window is not recorded; the owner confirms that. Item 4 stays open on that confirmation.

<a id="pi3-seam-fix-power-cycle-2026-12-05"></a>
## pi3-seam-fix-power-cycle-2026-12-05

After the owner power-cycled the board, the Pi booted the SD set: uptime 25.5 s at check, kernel 6.12.120-aloop-rt+ PREEMPT_RT, /opt/aloop/aloop md5 c927cd2b (seam fix), aloop running, /tmp cleared. The OS cannot distinguish power-on from reset here (get_throttled gave no output), so the power cycle rests on the owner's report. Log: `docs/pi3-synth-2026-12-04/seam-power-cycle-c927cd2b.log`.

<a id="pi3-apc25-window3-2026-12-05"></a>
## pi3-apc25-window3-2026-12-05

First APC25 window with real input: owner played notes and CC for 120 s. APC Rx 3597 to 22902, aloop MIDI events 4 to 7630. Discontinuity count 145, all within 5 active seconds (first at 21.07 s). Not comparable to the injected-MIDI per-minute figures (different scorer). Log: `docs/pi3-synth-2026-12-04/apc25-window3-c927cd2b.log`.

<a id="pi3-lost-spike-match-2026-12-05"></a>
## pi3-lost-spike-match-2026-12-05

Two runs of tools/pi-window/lost-spike-run.sh on c927cd2b, each a 110 s capture with usbmon on the AIR 192 (device 1-1.3) and the aloop tap; MIDI flood 0 (off) and 4 (on). Evidence: docs/pi3-synth-2026-12-04/lost-spike-off-c927cd2b.json and lost-spike-on-c927cd2b.json. These are two separate captures through the same pipeline, not one run.

Flood off: 1149 lost-frame events (5199 frames) in the 50 s usbmon window; 92 spikes, all inside the 43 s flood window (128/min). Spikes within 5 ms of a lost frame: 28 of 92 (30%); fixed shifts of ±3..12 s give 12.9 (14%).

Flood on: 3378 lost-frame events (15341 frames); 319 spikes (445/min in the 43 s window). Spikes within 5 ms of a lost frame: 198 of 319 (62%); fixed-shift null 104.9 (33%).

Depth-0 URBs (none in flight at submit) with a gap: 1472 of 14152 (10.4%) with flood on, 484 of 8101 (6.0%) with flood off.

Caveat: the lag was chosen to maximise matches, so these gaps are upper bounds on association. No cause is confirmed and no fix was applied.

<a id="pi3-apc25-input-path-2026-12-05"></a>
## pi3-apc25-input-path-2026-12-05

Window ended 07:56 UTC host time (75 s, apcres.sh on c927cd2b, Pi uptime about 35 min): host IN URBs submitted 0, completed 0, data 0; OUT URBs submitted 309; aloop rx 22974 at window end (the before value is not in the saved output, so no delta is claimed). The owner-played window (c55f7ef8, 07:29) recorded 19300 bytes from the APC over 120 s. The two windows disagree on IN polling. The cause is not isolated and no fix is applied.

<a id="pi3-boot-recheck-2026-12-05"></a>
## pi3-boot-recheck-2026-12-05

Read-only SSH recheck of the SD set: uptime 2111 s, kernel 6.12.120-aloop-rt+, /opt/aloop/aloop md5 c927cd2b.

## opi-governor-ab-2026-12-13

Matched 10-minute runs on the Orange Pi Prime CI board (aloop build of 2a8eb929, no MIDI, no input signal, UDP status polled at 1 Hz). Performance, kept: xruns 2219 in 599 s (222 per min), latency_bias 305 to 357 samples (mean 330), alsa_roundtrip mean 266 samples. Schedutil: xruns 20794 in 599 s (2084 per min), latency_bias mean 328, alsa_roundtrip mean 264. Decision: keep performance, since schedutil multiplies xruns about nine-fold. The four cores were restored to performance afterwards.

Without the 1 Hz poll (two status reads 180 s apart): 432 xruns in 180 s (144 per min) and 49 diag-gap lines. Counters are xruns from snd_pcm_readi and snd_pcm_writi errors (src/dsp/audio_thread.cpp), so one capture stall also counts a playback underrun. The rate is set by the musb USB host and the AIR 192 at period 64, and is not caused by the GUI: with display_fb off after a restart the rate was about 100 per s (18078 in 180 s), though that run is confounded by the restart.

<a id="opi-boot-timeline-2026-12-13"></a>
## opi-boot-timeline-2026-12-13

Orange Pi Prime, the boot in CI image 2a8eb929 and its boot-partition apkovl. Times come from dmesg (printk.time), OpenRC run-state marks in /run/openrc/started (1 s resolution), process start ticks in /proc/<pid>/stat, and the [boot] marks in /var/log/aloop.log. Two boots: the normal cmdline gave crng init 27.67 s, aloop process 27.78 s, first audio block 28.44 s; the initcall_debug cmdline gave crng init 27.98 s, sshd 28.01 s, aloop 28.09 s, first audio block 28.65 s.

Timeline of the initcall_debug boot: the last module init (rtw_drv_entry) ends at 9.83 s, and the slowest are deferred_probe_initcall 491 ms and sunxi_musb_driver_init 122 ms. eth0 PHY comes up at 12.5 s and link at 16.8 s. OpenRC marks hwdrivers and modules at 12.7 s. networking and local are marked at 22.7 s, udhcpc is forked at 22.0 s, and the boot partition is remounted rw and ro at 22.15 to 22.28 s (local.d 05-pstore). CRNG completes at 27.98 s. The default runlevel forks sshd at 28.01 s, aloop at 28.09 s, autoap at 28.20 s and getty at 28.28 s.

Reading: local is in the boot runlevel with depend() after *, so it waits for networking, and networking (eth0 DHCP) finished at 22.7 s. aloop is after local, so audio starts only after DHCP, which ADR-041 says it should never wait for. The one in-tree wait between link (16.8 s) and udhcpc (22.0 s) that the sources show is if-up.d/dad from ifupdown-ng: it polls up to 100 times at 0.2 s while an address is tentative. Its share of the 5.2 s is not measured. CRNG is not a gate on this image: sshd declares after entropy and no service provides entropy, so OpenRC ignores it.

Not measured: moving networking out of the boot runlevel, or disabling the dad hook. The board did not return to the network after a boot-partition apkovl test, so those numbers are open.

<a id="opi-xrun-rate-2026-12-13"></a>
## opi-xrun-rate-2026-12-13

Orange Pi Prime, CI image f79df94 (it contains the capture/playback dedupe of b2b5d90b), idle: no MIDI events, no controller. The `status` reply on udp/4445 was polled every 10 s for 9.92 min (60 reads, 0 errors) by a host node script.

xruns went 9043 -> 10931 (+1888). The least-squares slope is 191.2 per min and the endpoint slope 190.3 per min. The earlier baseline was 144 per min over 180 s and 144-222 per min across windows (see the section above with the 1 Hz poll).

Reading: the rate sits inside the earlier band, so the total does not show the dedupe. The counter is one total for capture and playback, and the dedupe removes only the playback count that directly follows a capture xrun. Witnessing the dedupe needs separate capture and playback counters in `src/control/telemetry.cpp`; this measurement does not add them. The diag-gap log grew about one line per second over the same uptime (2887 lines in the first 50 min of uptime, `/var/log/aloop.log`).

<a id="opi-rss-attribution-2026-12-13"></a>
## opi-rss-attribution-2026-12-13

Orange Pi Prime, CI image f79df94, aloop (pid 1398) after 50 min of uptime. `/proc/PID/status`: VmRSS 165260 kB (RssAnon 154020 kB, RssShmem 11232 kB) and VmLck 165840 kB (mlockall, `src/main.cpp`). The image sets `pool_mb = 64` (`image/lib-boot-tree.sh`).

Resident mappings from `/proc/PID/smaps`, kB. For the anonymous mappings Rss equals Size, so they are fully touched:

- 65688 the sample pool (`pool_mb` 64, locked)
- 27576 anonymous, owner not identified
- 16584 the executable's brk heap
- 16396 anonymous, owner not identified
- 14212 anonymous, owner not identified
- 5964 `/opt/aloop/aloop` text
- 5308 and 4092 anonymous, owner not identified
- 2628 `libstdc++.so.6`, 1028 `libasound.so.2`

Reading: the pool is about 40 % of RSS and is locked on purpose, so the audio thread takes no page faults. About 100 MB sits outside the pool and its owners are not identified. The board has 1948 MB of RAM with 1679 MB available, so this is not a memory fault. Shrinking the pool changes how much audio can be recorded, which is a product decision, so it is not made here. Attributing the anonymous mappings needs a heap profile of the host build (`tools/host-build`), not a board change.

<a id="opi-wifi-sdio-2026-12-13"></a>
## opi-wifi-sdio-2026-12-13

Orange Pi Prime, the r8723bs staging driver (v4.3.5.5, SDIO `mmc1:0001:1`), read at 1 h of uptime. Module parameters before the change: `rtw_power_mgnt=1`, `rtw_ips_mode=1`, `rtw_smart_ps=2`, `rtw_low_power=0`. `/etc/modprobe.d` had no r8723bs entry. The dmesg of this boot held no `SdioXmitBufSema` or `SdioXmitStart` line; its only r8723bs lines are the module load (8.4 s) and the firmware request (26.6 s). The failures in the pstore records are from earlier boots (54 s, 688 s and 3917 s uptime).

Reading: commit 8979ff2c writes `options r8723bs rtw_power_mgnt=0 rtw_ips_mode=0` into the overlay. That is a hypothesis, not a witness: power save is a common cause of SDIO transmit stalls on this chip. The witness is a 30-minute soak with the AP serving a client, no `SdioXmitBufSema` or `SdioXmitStart` line in dmesg, on an image whose `/sys/module/r8723bs/parameters/rtw_power_mgnt` reads 0.

<a id="opi-ci-49118458646-boot-xrun-2026-12-13"></a>
## opi-ci-49118458646-boot-xrun-2026-12-13

CI image 49118458646 (build of commit 8936b7d0), Orange Pi Prime at 192.168.137.99 over eth0, kernel 6.18.64-aloop-rt, aloop running, no MIDI and no controller. Sources: the `[boot]` and `[diag-gap]` lines of `/var/log/aloop.log` (counted with awk), dmesg, `/proc/<aloop>/stat` field 22 at CLK_TCK 100, and the `status` reply on udp/4445, read from the host.

First audio: `[boot] first audio block` at 32.996 s. The same log gives `[boot] process start` at 32.689 s and `[boot] instrument open` at 32.946 s. dmesg gives `random: crng init done` at 32.274 s, and the process start tick (field 22 = 3238 at CLK_TCK 100) reads 32.38 s. The baseline in opi-boot-timeline-2026-12-13 is 28.44 s (normal cmdline) and 28.65 s (initcall_debug), so this boot's first audio is 4.35 s after the later of the two. CRNG completes 4.3 s later than on the baseline (27.67 s and 27.98 s), and aloop starts after it. Why CRNG is later on this image is not measured.

xruns (the status `xruns` total since aloop start): 1 at 1367 s uptime and 1 at 1570 s, so 0 new in that 180 s window. The baseline opi-xrun-rate-2026-12-13 on f79df94 is a least-squares 191.2 per min. The change is not explained by this measurement.

Split (capture and playback): not available on this image. The status reply carries only `xruns`. The split fields `xruns_capture`, `xruns_playback` and `xruns_playback_follow` come with commit ca1d7f7d, which is not an ancestor of 8936b7d0 (`git merge-base --is-ancestor`). The first board reading of the split is after the item 13 deploy of 42f0b455, which contains ca1d7f7d.

diag-gap lines in `/var/log/aloop.log` (awk count): 17 at 1391 s uptime, 17 at 1572 s, 19 at 1746 s. The baseline opi-xrun-rate-2026-12-13 on f79df94 is 2887 lines in the first 50 min of uptime, about 58 per min. This image prints at most one diag-gap line per 10 s (commit 8936b7d0), so the observed rate is 0.34 to 0.65 per min.

<a id="opi-ap-soak-sdio-2026-12-13"></a>
## opi-ap-soak-sdio-2026-12-13

CI image 49118458646 (build of 8936b7d0), Orange Pi Prime at 192.168.137.99 over eth0. A 30-minute soak of the AP (wlan0 `type AP`, hostapd running, SSID ticker) from uptime 1623.79 s to 3423.84 s, 1800.05 s in all. The host job `soak30` ran `sh /root/soak.sh` on the board, which counted dmesg `SdioXmit` lines (awk), read `iw dev wlan0 station dump`, the r8723bs parameters and `iw dev wlan0 info` at the start and at the end.

- SDIO transmit failures: 0 `SdioXmit` lines at 1623.79 s and 0 at 3423.84 s, so 0 during the soak. The dmesg read at 1367 s uptime was also 0.
- Parameters at the start: `rtw_power_mgnt=0`, `rtw_ips_mode=0`. wlan0 `type AP` and hostapd running at the end.
- Clients: 0 stations at the start and at the end. The witness in opi-wifi-sdio-2026-12-13 asks for a soak with a client; none was available on this bench, so this soak is beacon-only. The host's own wlan0 is on another network and was not reassigned.
- pstore baseline: `/sys/fs/pstore` is empty and the boot partition holds no pstore copy, so per-record counts cannot be read now. opi-wifi-sdio-2026-12-13 lists failure records at 54 s, 688 s and 3917 s uptime from earlier boots, with no count per record. The comparison is 0 failures this boot against those three earlier records.

Reading: with power save off (commit 8979ff2c) a beacon-only AP gave no SDIO transmit failure in 30 minutes. This supports the hypothesis; the client-serving witness is still open.

<a id="opi-hot-deploy-42f0b455-2026-12-13"></a>
## opi-hot-deploy-42f0b455-2026-12-13

Hot-deploy of the 42f0b455 aloop binary to `/opt/aloop/aloop` on the board over eth0. The binary carries the item 13 preset buttons (2fbf5b82) and the split telemetry (ca1d7f7d). Artifact `aloop-aarch64-musl` of CI run 49134069537 (build-binary): extracted 7744656 bytes, md5 `6e93678f981cad3eeeefa5852c76c12a`. The board binary before the deploy was md5 `15017ff78fe8f900636cebec8e6441ee`.

- The first copy kept mode 644, because the artifact extraction dropped the exec bit. `start-stop-daemon` refused it ("Permission denied") and aloop was down. `chmod 755` and one `rc-service aloop restart` brought it up as pid 18052 with md5 6e93678f. The downtime is the interval between those two steps; it was not timed.
- After the restart: `[boot] first audio block` at 3463.577 s (a service restart, not a reboot).
- The status reply on udp/4445, read after the restart, gives `xruns` 1, `xruns_capture` 1, `xruns_playback` 0 and `xruns_playback_follow` 1. This is the first board reading of the split (see opi-ci-49118458646-boot-xrun-2026-12-13). The counters run from the restart, and the one capture xrun is the startup one.
- `preset_store` ok 0, fail 0, last_us 0, max_block_us 0; pool free 4096 of 4096.

Item 13 board witness (MIDI injection, tcp/9401, no controller attached):
- Double-tap on preset pad 0 (note 0, channel 0) with no drum held, then one single tap: 7 messages sent. The status `midi.events` went from 0 to 10. aloop kept running. The preset store counters stayed at 0 and the pool stayed at 4096 free, as expected: with no drum held the double-tap stores the looper mask, not a drum.
- Drum key held (note 48, channel 1), then a double-tap on preset 0 and the release: 10 messages sent. aloop kept running. The store counters stayed at 0, because the held key has no loaded drum.
- Held, not witnessed: (1) storing a drum needs a loaded drum, and a drum loads only from input above `TRIM_THRESH` (200 of 32768, about -44 dBFS, src/dsp/sampler/sampler.h). The bench input idle peak is 0.0001 (about -80 dBFS), so a recording trims to length 0 and no drum loads. (2) "Hear the drum": the bench has no audio source to record. (3) The red light: the LED output has no reader without a controller.

<a id="opi-wlan0-scan-window-2026-12-13"></a>
## opi-wlan0-scan-window-2026-12-13

Orange Pi Prime, CI image 49118458646 (8936b7d0), over eth0. The Orange Pi's Wi-Fi is r8723bs on SDIO. autoap was stopped for the test and started again afterwards. The script ran over ssh, so SSH on eth0 was not cut.

- A, hostapd running, wlan0 `type AP`: `iw dev wlan0 scan` rc 0, 4 BSS listed, 0 with SSID ticker, no error line. Afterwards the interface was still `type AP`, so this scan did not knock it off AP mode.
- B, hostapd stopped, `ip link set wlan0 down`, `iw dev wlan0 set type managed` rc 0, `ip link set wlan0 up`: the type read `managed`, and `iw dev wlan0 scan` rc 0, 4 BSS listed, 0 with SSID ticker.
- C, `ip addr add 192.168.4.1/24`, `ip link set wlan0 up`, `hostapd -B /etc/aloop-net/hostapd.conf` rc 0: the type read `AP`, hostapd was running, autoap started again with `role=ap`, and aloop was running.

Reading: this board has no second ticker host, so the yield path cannot be exercised here. The scan with hostapd running returned neighbours, not nothing, and did not knock the AP off in this one scan. That does not reproduce the premise of item 15 (a scan that returns nothing while hostapd runs), but one scan is not enough to revise the AGENTS.md note about the knock. The own ticker was absent from both scans. The host test, `test/autoap/election-test.sh`, passes 14 of 14.

<a id="opi-boot-regression-2026-12-14"></a>
## opi-boot-regression-2026-12-14

First audio on the flashed image 49118458646 (build 8936b7d0) was 32.996 s in the boot of 2026-12-13 19:12 (boot A). A reboot of the same image on 2026-12-14 at 04:51 gave 27.226 s (boot B). The baseline is CI image 2a8eb929 in opi-boot-timeline-2026-12-13: 28.44 s (normal cmdline) and 28.65 s (initcall_debug). Sources: dmesg with printk.time (every line read), the `[boot]` marks in /var/log/aloop.log, /var/log/rc.log (rc_logger=YES), and the saved copies of both boots. The board clock is unset until a boot sets it, so the /run/openrc/started mtimes are usable for boot A only; boot B's marks are shifted by a clock step and are not used.

| stage (seconds since boot) | baseline 2a8eb929 | boot A, no carrier | boot B, carrier |
| --- | --- | --- | --- |
| eth0 PHY attached | 12.5 | 11.16 | 11.05 |
| eth0 link up | 16.8 | none until 775.7 | 15.29 |
| wifi firmware request | 26.6 | 32.52 | 26.72 |
| crng init done | 27.98 (27.67 normal) | 32.27 | 26.45 |
| sshd start (rc mark / ssh answers) | 28.01 | mark 32, after crng | ssh answers at 27.73 uptime |
| aloop process start | 28.09 (27.78 normal) | 32.69 | 26.99 |
| first audio block | 28.65 (28.44 normal) | 32.996 | 27.226 |

Default runlevel order, the same in boot A and boot B (rc.log): aloop-wdt, networking, sshd, aloop, autoap, run one after another (rc_parallel is off). The boot runlevel is hostname, hwclock, local, loopback, modules.

Reading:
1. The first stage that diverges from the baseline is the eth0 carrier. In boot A the PHY attached at 11.16 s and the link came up at 775.7 s, so there was no carrier for 764 s. networking's udhcpc sent five discovers and forked to the background with no lease (rc.log). Boot B and the baseline had carrier at 15 to 17 s and a lease.
2. CRNG follows the carrier: 32.27 s with no carrier, 26.45 s with carrier, 27.7 to 28.0 s in the baseline. The measured correlation is with eth0 carrier and its traffic. The mechanism (network interrupts crediting the entropy pool) is not measured. A no-carrier counterfactual on the same image would need the board disconnected from its only SSH path.
3. sshd and aloop start after CRNG. In boot A sshd's rc mark (32) lands on CRNG (32.27), and aloop's process start follows (32.69). In boot B aloop starts at 26.99, just after CRNG (26.45). aloop links std::random_device (nm -D on the aarch64 build), so its own startup may also block on CRNG. The rc log cannot separate the two.
4. Not on the critical path: networking finished before CRNG in boot A (its rc mark is 26 s), so networking did not gate audio. The dad hook and the r8723bs options (8979ff2c) do not change the order: the firmware request follows CRNG in both boots, so neither is the first divergent stage.
5. The image is not slower. Boot B's first audio (27.23 s) is 1.2 s earlier than the 28.44 s baseline.
6. Structural exposure: in the serial default runlevel, aloop starts after networking's foreground DHCP attempt. That contradicts the older AGENTS.md line that aloop never waits for DHCP. It did not show here, because CRNG finished after networking in both boots. If CRNG finishes before a slow DHCP, aloop waits for networking. The candidate fix is to start aloop in the boot runlevel after local, so it runs before networking. It is not verified: it needs a CI image and a flash, so nothing is pushed for it in this run.

<a id="drum-store-copy-2026-12-13"></a>
## drum-store-copy-2026-12-13

Host build, x86_64, `g++ -O1`, `test/drum-store/drum-store-harness.cpp` (Sampler and SamplePool, 32-chunk pool, a 9024-frame drum of 3 chunks, 64-frame blocks). A store copies one 4096-sample chunk per audio block. Measured: 17 us total for the 3 chunks, longest single block 8 us. The first version copied all chunks inside one block and measured 21 us total.

Reading: these are host numbers, not Pi numbers. The Pi 3B+ copies several times slower. The per-block split bounds the audio-thread work to one chunk copy per 64-frame block. A full 2 s drum (24 chunks) finishes in 24 blocks, about 32 ms at 48 kHz. The board witness is `preset_store.max_block_us` and `preset_store.last_us` in the status reply after a store on the deployed build.

<a id="opi-autoap-scan-timeout-2026-12-14"></a>
## opi-autoap-scan-timeout-2026-12-14

Item 21: every `iw` scan in `src/net/autoap.sh` runs under `timeout -s KILL $SCAN_TIMEOUT` (default 20 s). Host test `test/autoap/election-test.sh`: before the change 14 of 16 PASS, `boot-scan-hang-moves-on` and `idle-scan-hang-restarts-hosting` FAIL (autoap child killed at 20 s, exit 124, role `none`, hosting never started); after it `ALL PASSED: 16 case(s)`, exit 0.

Board 192.168.137.99 (OPi Prime, CI image 49118458646), autoap sha256 `ceb4f1f7` deployed over `8d1c461f` (backup `/root/autoap.8d1c461f.sh`, sha `f86f87b2`; image copy `/root/autoap.image-4634823a.sh`). ESP32 station e4:65:b8:77:0d:14 denied by `/run/aloop/deny.txt` from 07:09:41 and lifted at 07:11:53.

- Before the idle window (07:09:41, AP up, station gone): tx_packets 17987, tx_dropped 970.
- Idle cycle 1: hostapd down and wlan0 managed for 5 s (07:11:12 to 07:11:17). After (07:11:28): tx_packets 17992, tx_dropped 985.
- Idle cycle 2: managed for 27 s (07:14:21 to 07:14:48), hostapd started twice. tx_dropped 999 to 1093 inside that window, tx_packets flat at 17993. Dropped frames only rose while wlan0 was managed; flat while AP was up.
- Neither cycle hung. The board syslog has no autoap lines, so whether the 20 s timeout fired in cycle 2 is not witnessed; the 27 s managed window is unexplained.
- Rejoin: the ESP was not reset. It joined at 07:15:31, 3 min 38 s after the deny was lifted, on lease 86257 (previous lease 85556), ping and tx rising from 07:15:31. The ESP firmware gives up STA reconnects after 30 down-retries and re-hosts (`esp-idf-link/main/wifi_config.cpp:1180-1222`), so a deny longer than that leaves it waiting on its own cadence.

<a id="opi-diag-gap-2026-12-14"></a>
## opi-diag-gap-2026-12-14

Item 23: `[diag-gap] readi gap` lines of 2.0 to 2.45 ms against 1.333 ms on CI image 49235859650 (build 321450dc), Orange Pi Prime at 192.168.137.99 over eth0, kernel 6.18.64-aloop-rt. Sources: `/var/log/aloop.log` (awk), `/proc/interrupts`, `/proc/<tid>/stat`, `/proc/irq/N/smp_affinity_list`, the `status` reply on udp/4445 read from the board's loopback and the host, `iw dev wlan0 station dump`.

- Placement: the audio thread (FIFO 95) runs on CPU1, which `isolcpus`/`nohz_full` isolate. No device IRQ is routed to CPU1. `image/lib-boot-tree.sh` (`15-irq-affinity.start`) puts every eth0, sunxi-mmc (Wi-Fi SDIO), ehci, ohci and musb IRQ on CPU0 (mask 1). That includes the AIR 192's EHCI controller (IRQ 165, about 2380 interrupts per s), whose `irq/165` thread is SCHED_FIFO 50 on CPU0 with the SDIO and eth0 threads.
- Log cap: `diagGapAllow()` (`src/dsp/audio_thread.cpp:288-296`, `kDiagGapMinIntervalS = 10.0`) is one static gate shared by the readi, readi-itself and writei branches. At most 6 diag-gap lines per minute reach the log, so counts above that are not visible in the log.
- Timestamps: the `t=` of each line is CLOCK_MONOTONIC since boot, the same basis as dmesg `printk.time`.
- First 3.3 h of uptime: 39 gap lines at t = 27.8 s, then 789 s to 12031 s, spacing 100 to 1000 s (not ms). 7 xruns in the same period.
- Quiet 603 s window (no SSH from the host), Wi-Fi moving from station-connected to AP: 48 gap lines, one every 10 to 12 s, which is the cap. xruns 5 to 7.
- A/B, Wi-Fi SDIO (IRQ 160, 161) and eth0 (IRQ 162) moved from CPU0 to CPU2 against the image default, 240 s per arm, board-side script (`/root/item23-ab.txt`, `/root/item23-ab2.txt`):
  - AP, no station: unsteered 11 gap lines, steered 16.
  - Station associated for both arms: unsteered 16 gap lines, xruns 7 to 7; steered 17 gap lines, xruns 7 to 9.
- Reading: moving the Wi-Fi and NIC IRQs off CPU0 does not reduce the gap rate, so the SDIO/CPU0 contention hypothesis is not the cause. Station association does not change the rate either (16 against 11 per 240 s). The rate in these quiet states was about 4 per min, against about 0.2 per min over the first 3.3 h. The state that moved it is not identified.
- Baseline 2a8eb929 (see `archive#opi-xrun-rate-2026-12-13` and the 1 Hz poll note above): matched 10-minute runs recorded 2219 xruns in 599 s and 49 diag-gap lines in 180 s. This image has 7 xruns in about 4 h. The gaps were already present in 2a8eb929 at a much higher xrun rate, so they are not new. The two builds may differ in the limiter, so the line counts are not strictly comparable.
- Not done: an unlimited gap counter in telemetry (a code change, needs a CI build to witness). The IRQ steering experiment is reverted on the board.

## ep40-stalls-2026-12-15

Stall counters (`stalls.readi`/`stalls.writei`, ADR-072) on the instrument `hw:EP40,0` (48 kHz, 64-frame periods, Orange Pi Prime at 192.168.137.99, kernel 6.18.64-aloop-rt). Each row is a 180 s window, read from UDP `status` at its start and end. Rates are per minute.

- 5d98f328 (pre-item-28), MIDI reader bound to the EP-40 raw port: xruns 3000/min.
- 6326f053 (de2acec7 + ce5f3681, MIDI reader unbound): 2989/min with every service on; 2965 with autoap stopped; 2989 after autoap restart; 2989 with wlan0 down and hostapd and autoap stopped.
- 3a899f54 (91662f70): 2216 with the default (KO2 clock on); 2999.8 with `midi_clock = 0`; 2999.9 with `midi_clock = 0` and `[link] enabled = false`; 2988.9 with those and `display = off`. Conf restored to default afterwards.
- readi, writei and xruns agree within 1 per window. The rate is steady at 49.7 to 50.1 per second in every window.
- Log: `[audio] instrument route: hw:EP40,0`. With clock on, `[midi-clock] sending clock to hw:1,0,0`; with `midi_clock = 0` there is no `[midi-clock] started`.
- Telemetry at uptime ~1345 s: capture PCM RUNNING with avail 0, playback XRUN. No USB error in dmesg after boot.
- Not the cause: the MIDI reader, the KO2 clock output, Wi-Fi/hostapd/autoap, Link, the display, the 5 Hz control loop. 50 events per second matches the 50 Hz mains here; this is not tested.
- Late in the session an APC Key 25 appeared on `hw:2,0,0` and was bound (`[midi] reading hw:2,0,0 (APC Key 25 profile...)`). Stalls were present before it appeared.

## ko2-capture-exclusion-2026-12-15

Binary e249eeca (c4f33690, ADR-073). Restart: the owner's PID stop had left a stale pidfile and OpenRC reported crashed, so the start needed `rc-service aloop zap` first.

- Start log: `[audio] instrument route: hw:EP40,0`, then `[input] KO2 is the instrument: its capture is kept out of the master and cue mix`.
- Telemetry `audio_peak` (in, out, master), no synth voices, note 60 injected with test/hardware/midi-inject.js for about 2 s:
  - before: in 0.2682, out 0.0, master 0.0
  - note-on, +2 s: in 0.1251, out 0.0, master 0.0; synth.voices 0, synth.engaged false
  - note-off, +3 s: in 0.2454, out 0.0, master 0.0
- The KO2 capture is live (in above zero) while master and cue stay silent: the exclusion holds in this window.
- Not shown: the synth playing out (the note did not engage it). The xrun and stall counts keep rising at the item 30 rate (xruns 1524 to 1731 across the readings).
- Host witness: input-routing PASS (12 new cases), alsa-device-select PASS.

## ko2-irq-priority-2026-12-15

Binary b9d51f7d (48ffcfc4, ADR-074), then b87452d3 (6e0ece09, ADR-075 key off). Baseline from the owner: 1894 xruns in 60 s, 1887 capture (about 31 per second).

- Build 0caa06ba (binary e0dde33e): `[irq] ohci_hcd:usb6 host IRQ thread -> SCHED_FIFO 90 refused: Function not implemented` (sched_setscheduler); thread 132 `irq/170-ohci_hcd:usb6` stayed at priority 50. Build 48ffcfc4 (binary b9d51f7d, sched_setattr fallback): `[irq] ohci usb6 host IRQ thread -> SCHED_FIFO 90`; thread 132 reads priority 90, policy 1.
- Window (one, 120 s, about 10 s after start, `/run/aloop/status.json`): `xruns_capture` 278 to 3573 = 3295, which is 27.5 per second. `xruns` 281 to 3599, `stalls.readi` 279 to 3574.
- Trial 6e0ece09 with `ko2_period_frames = 256`: `capture: 2 ch S16_LE, period 256, buffer 1024 frames`, the same for playback. `audio_samples` stayed at 0 over 7 s; `[diag-gap] readi ITSELF took=110.0ms (expected ~1.333ms)` repeated every 10 s. Window xruns 0 to 0, void (no audio ran).
- Revert: key removed, `rc-service aloop restart` failed to stop the old process (SIGTERM not honoured while blocked in ALSA); kill -9 of the old pid, `rc-service aloop zap`, start. New build at period 64, buffer 192 frames; `audio_samples` 349312 to 456128 in about 4 s; `xruns_capture` reached 368 in the first 16 s.
- Board state after this section: binary b87452d3 (6e0ece09), `/etc/aloop.conf` without `ko2_period_frames` (backup `/etc/aloop.conf.pre-item35`), previous binary kept as `/opt/aloop/aloop.48ffcfc4`.

## ko2-256x4-default-2026-12-15

Item 37. Build 77b552 (commit 6e46fbe3, CI run 49623103927), board EP-40 as KO2, `ko2_period_frames = 256`.
- Start: `[audio] instrument start: 4 of 4 priming blocks written (prepare 0 0, capture start 0)`; `/proc/asound/card2/pcm0c` and `pcm0p` both RUNNING; `audio_samples` advancing.
- SIGTERM: `kill -TERM` on the running aloop exited in 0.72 s with no kill -9 and no instance left (a1fbcedd).
- 120 s window at 256 x 4, `xruns_capture` from `/run/aloop/status.json`: 0 to 3, 0.025 per second (wall 120.03 s, audio 119.95 s); `xruns_playback` delta 0; one pid; no stall line.
- 64 x 3 on the same boot: 50 per second (dispatcher figure after the reboot, not re-measured here). Before the reboot, binary 48ffcfc4: 27.5 per second (archive#ko2-irq-priority-2026-12-15).
- Start-order cause of the 2026-12-15 trial stall (archive#ko2-irq-priority-2026-12-15): the start threshold was the period, so playback waited for four blocks while capture waited for playback. Fixed by 4ff6a747 and 6e46fbe3.
- ENOSYS: the board's musl `ld-musl-aarch64.so.1` implements `sched_setscheduler` as a stub that returns -ENOSYS (disassembly at 0x511f0). The raw syscall `sched_setattr` (aarch64 nr 274) is not stubbed, so the fallback in usb_irq.h works.
- Final build 556ba2c0 (f6ddb373, CI run 49631194346) at 256 x 4, clean 120 s window: `xruns_capture` 66 to 76 (10, 0.083 per second), `xruns_playback` 3, audio 119.49 s of 120.03 s wall, one pid, no stall line.
- Same build, second window (49 capture, 0.41 per second, audio 117.64 s): it overlapped the overlay write (`cp` and `sync` to the boot partition), so it is not used. Keep board disk writes out of a measurement window.
- Board overlay after the default change: `/media/mmcblk0p1/aloop.apkovl.tar.gz` sha256 prefix `b2c18425efd25f63`, built from the CI baseline with the 556ba2c0 binary and the live conf (`ko2_period_frames = 256`), root-owned, numeric ids. Extracted binary and conf compared identical to the live files.

## e7db-xrun-floor-2026-12-16

Build 556ba2c0 (f6ddb373), EP-40 at 256 x 4, live instance 13159 (not restarted today). Windows are 120 s from `/run/aloop/status.json` unless noted; counts are capture / playback.
- Idle, autoap running: 103 / 53 (audio 114.99 s of 120.05 s wall).
- Idle, autoap stopped (SIGSTOP, running iw killed): 0 / 0 (audio 120.08 s of 120.02 s wall).
- Alternating windows, 149 to 150 s each, no iw process seen in any window: paused 4 / 4, running 22 / 11, paused 18 / 8, running 65 / 28 (the last one lost 3.3 s of audio).
- Refuted: autoap scanning as the source. The bursts happened with no scan running, and the Wi-Fi SDIO interrupt rate (sunxi-mmc, IRQ 161, CPU 0) was 94 to 244 per s in both states.
- Synth, one voice sounding (two held notes, voices 1 at both ends, load 0.25 to 0.31): 179 / 97, late +2448 (about 20 per s), audio 111.17 s of 120.05 s wall.
- Scheduler (60 s): audio thread 13169 (FIFO 95, CPU 1) runs 17% of the time, waits 0 us per slice, 0 non-voluntary switches. EP-40 IRQ thread irq/169-ohci_hcd:usb6 (FIFO 90, CPU 0) runs 3.8%, 38 us per wake, waits 0 us. The synth worker (FIFO 95, CPU 3) is idle with no voice.
- EP-40 endpoints: playback and capture are both ASYNC with explicit feedback (sync EP 0x85); playback momentary 48001 Hz, capture 48000 Hz. Playback avail is free space (0 to 288 frames in 8 samples), so the ring runs 15 to 21 ms full and writei blocks by design.
- The earlier clean windows at 256 x 4 (77b552: 3; 556ba2c0: 10) are the low end of a bursty floor, not the steady rate.
- Control reader (item 4): the rawmidi read handle on card 1 (A25, APC Key 25) is open on pid 13159; the EP-40 raw MIDI (card 2) is write-only (clock). The bind is by name in src/control/control_bind.h.
- Boot (item 10): live first audio 27.44 s, CRNG 26.77 s; the 33.0 s boot had CRNG 32.27 s with eth0 carrier absent until 775.7 s. Ledger row prd-mxq1x23pcee2.
- Restart gap (item 2): not reproduced; ledger row prd-mxq1x22wc668.

## synth-cost-host-2026-12-16

Host: Raspberry Pi 5 (aarch64, 4 cores), Surge `5bc43b6a` built with `tools/surge-bench` (`surge_bench` target, configure-only pkg-config shim for the missing ALSA dev package), 32-sample Surge blocks, 64-sample audio blocks at 48 kHz, one held voice, default patch (space 0.3).
- `surge_bench 1 64 48000 16 1 30` (threaded, paced, 30 s, 22,500 blocks), two runs: late 15 (0.50/s, 0.07 %) and 10 (0.33/s, 0.04 %); load 0.048; shed 0.
- `surge_bench 1 64 48000 16 0` (inline engine sweep, 16 engines): mean 41006 ns per 64-sample block, min 36210, worst 48754 (3.7 % of one core); PASS.
- Reverb and delay split (scratch probe, not committed; inline, one voice, default engine, 14 s hold then 5 s measured): space 0.0 26515 ns per block (2.0 %), space 0.3 36735 ns (2.8 %), space 0.7 38806 ns (2.9 %). The reverb send is about 10 us per block at the default space, the delay about 2 us; the remaining 26.5 us is the voice and shared chain.
- The Pi 3B+ one-voice figure in archive#pi3-surge-flags-2026-12-04 is 241 us per block (18 % of a core at 1.4 GHz). The host runs the same voice far cheaper and reads 0.3 to 0.5 late blocks per second, against 20 per second on the Pi 3B+. The host does not reproduce the board's late rate, so the late count cannot witness a cost cut here.
- The only cut candidate found that changes no code path is the boot default space 0.3: space 0 at boot removes about 27 % of the one-voice block on the host, but it changes the default sound (no reverb tail). Not applied; awaiting the owner's decision.

## synth-space-knob-2026-12-16

`synth_space` in `[synth]` sets the default reverb space (dial 0.7 of layer A) before the synth engine is built and before the APC knob model reads its defaults. Unset keeps 0.3, so the default sound is unchanged.
Host probe (Raspberry Pi 5, inline, one held voice, default engine, 14 s hold then 5 s measured; `probe2` scratch program, not committed): knob at 0 -> 26040 ns per 64-sample block (1.95 % of a core); knob at 0.3 -> 35392 ns (2.65 %); default with no knob -> 35280 ns (2.65 %); setDial path at 0 -> 26300 ns (1.97 %).
Witness scope: a host cost split only. The late count on the board is not reproduced by the host (see archive#synth-cost-host-2026-12-16).


## ko2-record-tap-2026-12-16

Board, read-only (status.json, /proc/asound/cards, pgrep, /etc/aloop.conf without the token line), 2026-12-16:

- Cards: 0 Codec, 1 APC Key 25, 2 EP-40. No AIR 192, so the EP-40 is the sole full-duplex interface: it is the instrument (ADR-070) and the ADR-073 exclusion applies.
- pid 13159 `/opt/aloop/aloop`. status: keys_multimode 0; dry_gate 1.0; glitch_engaged false; fx_bank 0 (Dub); input_recordable [1,1]; synth ready true, engaged false, voices 0, late 4972 (cumulative); stage_peak fin 0, fin_fx 0, pre 0, post 0 (no note sounding); loopers[0] wraplen 145279, play 1, level 0.
- /etc/aloop.conf: input1_mode and input2_mode processed; synth_voices 2; disable_core3_lv2 commented (the home and user FX run).
- HPCUT, LPCUT, LPRES, DIV and the fx/* knob positions are not in any readable file on the board (/run/aloop holds status.json, wifi_role and wpa_supplicant.conf only). They are unread.

Host render (`tools/chain-render/synth-path.sh`, host faust 2.81.10, a 220 Hz sine at 0.04 into `fin`, peak after 0.5 s):

| scenario | preFilterOut | masterIn |
|---|---|---|
| pre, defaults | 0.04000 | 0.04000 |
| LPCUT=0 (closed LP) | 0.00033 | 0.00033 |
| LPCUT=0.5 | 0.03971 | 0.03971 |
| HPCUT=1 | 0.00000 | 0.00000 |
| LPRES=1 | 0.04000 | 0.04000 |
| ENGAGED=1 | 0.04000 | 0.04000 |
| fx/keys/multimode=1 | 0.00000 | 0.00000 |
| DIV=4 MLB=16 | 0.00222 | 0.00222 |
| fx/extfreqdet=220 | 0.04000 | 0.04000 |

| scenario (input-stage LV2 before the pre-chain) | homeFx | preFilterOut |
|---|---|---|
| defaults | 0.04000 | 0.04000 |
| fx2/GATEAMT=1 at GATEPHASE 0.125 | 0.00000 | 0.00000 |
| fx2/DISTAMT=1 | 0.76265 | 0.76262 |
| fx2/BITCRUSHAMT=1 | 0.00000 | 0.00000 |
| fx2/FLANGEAMT=1 | 0.20952 | 0.20951 |
| fx2/VINYLAMT=1 | 0.13344 | 0.13343 |
| fx2/FLUTTERAMT=1 | 0.04000 | 0.04000 |
| fx2/TREMOLOAMT=1 | 0.04000 | 0.04000 |
| fx2/PHASERAMT=1 | 0.04057 | 0.04057 |

Verdict: at the defaults nothing in the synth path zeroes a 0.04 signal. Each zeroing state above is an owner-set control (keys multimode, HP, closed LP, microrepeat, bitcrush, gate). The board's readable keys and glitch flags were 0 when read. On the next note, stage_peak fin_fx separates the two: fin_fx 0 with fin above 0 points at the input-stage LV2; fin_fx above 0 with pre 0 points at the Dub chain or the dry gate.

Split (`test/input-routing`, input 1 = 0.8, input 2 = 0.6):

- KO2, both recordable: toFin 0, toMix 0, toRec 0.7.
- KO2, input 1 recordable only: toRec 0.4; toFin + toMix 0.
- KO2, both passthrough, third channel 0.4 (capture of 3): toRec 0.1333; toFin 0; toMix 0.
- AIR 192 (unchanged): toFin 0.4 and toMix 0.3 for input 1 recordable, input 2 passthrough; toFin 0.7 and toMix 0 for both recordable; toRec 0 in both.

Not verified on hardware. The aloop binary is not built on this host (no ALSA headers), so the audio-thread wiring is checked by reading and by the CI build. The board runs binary 556ba2c0, which is not this build.

## synth-lookahead-2026-12-16

Host x86-64 container, not the Pi. Real `SurgeSynth` (pin 5bc43b6a), 4 voices, 480 calls of 64 samples at 48000 Hz, paced one period per call. Events: 60+67 on at call 0; 60 off, 72 on at 120; 67+72 off at 240; 55 on at 300. `test/synth-lookahead/run.sh`.

- Bit-exact shift, send reverb silent (space 0): depth 2 block n equals depth 1 block n-1 for n = 1..479 (`cmp` over the byte stream). Depth-1 control in a separate process: identical.
- Bit-exact shift, default space 0.3 (send reverb on): same result; control identical.
- Stall 1.8 ms on job 10, paced: depth 1 late 1 (late 2 in an earlier run); depth 2 late 0. Paced baseline, depth 2, no stall: late 0.
- Added latency: 64 samples = 1.333 ms at 48000 Hz. Worker budget per block: depth 1 one period plus 0.200 ms grace (1.533 ms); depth 2 two periods plus grace (2.867 ms).
- Two `SurgeSynth` instances in one process do not match. The second instance differs from the first from block 1 onward: 18535 of 30720 samples, worst 1.03e-5. The result repeats exactly across runs. Seeding `storage.rngGen` and `storage.noiseRng` (`setRandomSeed`) does not remove it. Process-global Surge state is the likely cause; not identified. Random sources not seeded by the hook: `RandomModulationSource` (`std::random_device`, not routed by the patch builder) and chowdsp spring and tape effects (not on the send path). Neither is confirmed.
- `surge_bench 8 64 48000 16 1` (threaded, 8 voices): PASS; worst engine 186607 ns per 64-sample block = 14.0 % of one core; governor shed 0. `surge_bench 4 64 48000 16 0` (inline): PASS.
- `test/input-routing`: PASS.

Not measured on the Pi. The board runs binary 556ba2c0 and was not touched.

## synth-lookahead-3-2026-12-17

Host, same harness as synth-lookahead-2026-12-16 (`test/synth-lookahead/run.sh`), depth 3 added.

- Bit-exact: depth 3 equals depth 1 delayed two blocks, silent sends and default space 0.3 (`cmp` over the stream). Depth 2 still equals depth 1 delayed one block. Depth-1 control in a separate process: identical.
- Stall 3.0 ms on job 10, paced: depth 1 late 2; depth 2 late 1 (budget 2.867 ms); depth 3 late 0 (budget 4.2 ms).
- Neighbour thread sleeping 3.0 ms in a loop, no shared state: depth 3 late 0. Paced baseline, depth 3: late 0.
- Added latency: depth 3 = 2 blocks = 128 samples = 2.667 ms at 48000 Hz (depth 2 = 1.333 ms).
- `surge_bench 8 64 48000 16 1` (threaded): PASS; `surge_bench 4 64 48000 16 0`: PASS; arena 0 fallbacks on the host. `test/input-routing`: PASS.
- Lock audit (see ADR-078): no lock shared with the MIDI or main thread; the event queue has one producer. Not confirmed on the board: `synthArenaFallbacks` and the late count after deploy.

## ko2-loop-feed-2026-12-17

Host, `test/ko2-loop-feed/run.sh`: `LoopEngine` takes one 1 s take (master length 48000 samples, 220 Hz chain at 0.3, 440 Hz KO2 at 0.5).

- KO2 only, no SHIFT: take playback rms 0.000000 (silent).
- KO2 only, SHIFT held: rms 0.353553 (= 0.5/sqrt 2).
- Chain 0.3 + KO2 0.5, no SHIFT: playback bit-identical to chain only. Chain 0.3, SHIFT held, no KO2: bit-identical to chain only without SHIFT.
- Chain 0.3 + KO2 0.5, SHIFT held: differs from chain only.
- Negative control (gate removed, KO2 passed through): no-SHIFT rms 0.353553; the witness FAILs.
- Harness note: a take needs a running master phase. With master length 0 the read head stays at zero and playback is a flat level (rms 0.0287 and 0.0086 in the first run). Fixed by advancing the master phase one per sample over 48000.
- `input-routing`: PASS. `surge_bench 8 64 48000 16 1` and `4 64 48000 16 0`: PASS.
- Not run: compile of `audio_thread.cpp` (no generated Faust sources or ALSA headers on this host).

## duplex-drift-2026-12-17

Board (dispatcher-supplied, not re-read): round trip 95, 226, 432, 1570, 2114 samples over minutes after each start, xruns about 2.5/s. Also seen on 9a84cd49 and the depth-3 build; unchanged with the Wi-Fi AP stopped or the SDIO IRQ moved to cpu 3 (overlay d660eabc: 47 xruns cpu 0, 45 cpu 3).

Host, `test/duplex-drift/run.sh`: a model of the duplex loop with a 1024-frame capture ring and a 1024-frame playback ring, N 64, prime 256, 48 kHz, 900 s simulated, slow clock 100 ppm (0.0001). Round trip is the mean per minute.

- Slow playback clock, no servo: 400 688 976 1264 1552 1840 1332 1392 1680 1740 1232 1520 1808 1413 1360; overruns 3; settled spread 864.
- Slow playback clock, servo: 261, then 258 for 14 minutes; overruns 0, underruns 0; spread 0.0.
- Slow capture clock, no servo: 128, then 64; underruns 644936 (the loop runs on the capture clock and playback starves).
- Slow capture clock, servo: 251, then 254 flat; overruns 0, underruns 0; spread 0.0.
- `duplex-drift: PASS`.

Caveats. The model reproduces the climb and the saturation (ring sum 2112, the board plateau 2114). It does not reproduce the board's ~2.5 xruns/s from ppm drift alone (3 overruns in 15 min without the servo), so xrun behaviour on hardware needs the board data. A 0.25 % run (25 x the realistic error) gave a biased first lock and is not used.

## duplex-plateau-2026-12-17

Board (dispatcher): 9a12ea18 deployed, round trip flat at 1528 samples (32 ms) over 280 s, xruns +0. Host sim (100 ppm playback slow) settled at 258 with the ADR-080 servo.

Host, `test/duplex-drift/run.sh`, 900 s simulated, 60 s means, settled from 180 s. The sim now calls `reset()` on capture overrun and playback underrun, as `worker()` does, and models stalls (lateness uniform 0 to the stated maximum, every 0.5 to 2 s).

Cause, ADR-080 servo: priming from the first window after start and after each reset. Priming at 1024 (playback queue 962) settled at 1026 (capture 0); priming at 256 settled at 258. The servo never moved the playback queue, so the plateau equalled the priming level.

After ADR-081 (setpoint N + 4 ms = 256):
- prime 256: plateau 256 (capture 0, playback 192), zero xruns.
- prime 1024: 361 in the first minute, then 256; zero xruns.
- stalls to 4 ms, prime 256 and prime 1024: plateau 256, zero xruns.
- capture slow 100 ppm: plateau 256, zero xruns.
- no servo control: grows 400 to 1800 and overruns 3.

Stall budget sweep (stalls to 4 ms, prime 256):
- 2 ms: plateau 172, 76 underruns.
- 3 ms: plateau 208, zero underruns.
- 4 ms: plateau 256, zero underruns.
- 6 ms: plateau 352, zero underruns.

Why the budget needs the block: the stall check runs after the previous block was written, so the queue it sees is the setpoint minus the capture backlog, one block above the settled playback reserve. A stall of S frames leaves setpoint minus S.

Caveats. The stall profile is an assumption, not a measurement. The EP-40 stall counters (archive#ep40-stalls-2026-12-15) count blocking call durations (readi about 10 ms, writei about 7.8 ms, about 50 per second), not thread lateness, so they do not bound the budget. The board's lateness distribution is the open measurement; the playback queue shrinks from 15 to 21 ms to about 4 ms.

## click-free-seams-2026-12-17

Host, `test/click-free/run.sh`: a tone (0.5 amplitude, 100 Hz, 1 kHz, 5 kHz) streamed through the servo schedule from the duplex ring model. The playback-slow schedule gives 288 drops in 60 s; the capture-slow schedule gives 288 inserts. Capture xruns are injected every 90 blocks with a random 48 to 208 frame loss; synth late blocks every 70 blocks. Ratio = largest sample-to-sample jump / the tone's steady step 2A sin(pi f / fs). "before" is the pre-change behaviour (read-and-drop, zero insert, skipped block, no fades).

- 100 Hz: drops 2.000 to 1.016; inserts 76.07 to 1.000; capture xrun 148.08 to 1.552; synth late 1.527; fade bound 1.557.
- 1 kHz: drops 1.996 to 1.013; inserts 7.06 to 0.998; capture xrun 15.22 to 0.998; synth late 0.998; fade bound 1.007.
- 5 kHz: drops 1.894 to 1.011; inserts 1.54 to 0.998; capture xrun 3.10 to 0.998; synth late 0.998; fade bound 1.000.
- Model underruns 0. `duplex-drift: PASS` (item 10 unchanged by the one-frame cap). `surge_bench 8 64 48000 16 1`: PASS; `surge_bench 4 64 48000 16 0`: PASS (rebuilt against the changed `surge_synth.cpp`). The aloop host build compiles `audio_thread.cpp`.

Caveats. The witness replays the seam sequence in a model, not the audio thread; the thread wiring is verified by compile only. The 100 Hz fade ratio is the envelope of a 1.3 ms fade, not a discontinuity. The board's pop rate before and after is unmeasured.

## sample-path-2026-12-17

Host, `test/sample-path/run.sh` (ADR-083). A 1.5 s sweep (60 Hz to 10 kHz), a 15 ms burst and a 0.75 s decaying tone, 0.5 amplitude, int16-representable. It is fed to both KO2 channels, recorded through the real `Sampler` (record start, captureBlock per block, record stop), then played at MIDI 60 velocity 127. Two windows: "quiet" (no servo drops, blocks 0 to 1500) and "servo" (the ring model's first drop minus 100 blocks, 5 drops). "mirror" = the stored sample rebuilt from the captured stream with the trim and fades (head 8, tail 64) applied exactly as `_autoTrim` does.

Before (c0e34278 sources, `git archive HEAD`):
- quiet: record lag 64 frames (backdating, unchanged); stored 75782 frames; tail cut 13651 nonzero frames, max 204 LSB.
- quiet, playback vs source: defaults 66611 of 75782 differ, max 467 LSB; filter off with amp 2 ms 158 differ, max 198 LSB (attack 95 of them); filter off with amp 0 71 differ, max 198 LSB (declick 8, edge 63).
- quiet, playback vs mirror: defaults 66572 differ, max 467 LSB; filter off with amp 2 ms 94 differ, max 155 LSB; filter off with amp 0 0 differ.
- servo: 5 frames removed; record lag 64 at the start, 61 at source frame 60000; playback vs source defaults 69940 of 75778 differ, max 8296 LSB.

After (ADR-083):
- quiet and servo: record lag 64 at start and at source frame 60000 (constant under drops); stored 89353 frames.
- playback vs mirror, all three rows and both windows: 0 of 89364 frames differ.
- playback vs source: 61 of 89353 differ, max 158 LSB; attack window 8 (declick), declick 8, edge 53. Nothing outside the declick and fade.

Conversion (unquantized uniform input, 10^6 samples): truncation toward zero max 1.000 LSB; rounding max 0.500 LSB. S32 capture round trip max 3.8e-10 full scale.

Other gates run: preset-buttons harness ALL PASSED 0 failures; drum-store harness ALL PASSED 0 failures; granulator-transpose `-fsyntax-only` OK (its CI job renders and uploads measurements).

## ko2-period-64-2026-12-18

Host, `test/duplex-period/run.sh` (the real `src/dsp/duplex_servo.h`, N 64, 48 kHz, KO2 ring 1024 frames, setpoint 256 = N + 4 ms, 900 s simulated, plateau = mean after 180 s, clocks 100 ppm, startup prime max(2, period/N) blocks). Witness output on this commit:

```
duplex-period: period 64, ideal clocks holds 256 with zero xruns: yes
duplex-period: period 64, playback 100 ppm slow holds 256 with zero xruns: yes
duplex-period: period 64, capture 100 ppm slow holds 256 with zero xruns: yes
duplex-period: control period 256, playback 100 ppm slow underruns: yes
duplex-period: control period 256, capture 100 ppm slow underruns: yes
duplex-period: control period 128, playback 100 ppm slow underruns: yes
duplex-period: PASS
```

| period | clocks | plateau | capture xruns | playback xruns | readi waits over 4 ms |
|---|---|---|---|---|---|
| 256 | ideal | 256 | 0 | 0 | 168750 |
| 256 | playback -100 ppm | 596 | 0 | 293 | 168750 |
| 256 | capture -100 ppm | 355 | 0 | 173 | 168734 |
| 128 | playback -100 ppm | 285 | 0 | 28 | 0 |
| 64 | ideal | 256 | 0 | 0 | 0 |
| 64 | playback -100 ppm | 256 | 0 | 0 | 0 |
| 64 | capture -100 ppm | 256 | 0 | 0 | 0 |

Injected stalls (scratch model only, not in the witness): 4 to 6 ms capture stalls every 0.5 to 2 s on top of the period wait, prime 256 at period 256: playback -100 ppm 393 underruns, plateau 620; capture -100 ppm 311, plateau 600. Period 128: 248 and 188. Period 64 (prime 128): 122 and 128, plateau 360 and 355. At period 64 the settled playback queue reaches 262 frames under stalls and still underruns: a stall longer than the queue cannot be held at a 256 setpoint.

Hardware: not measured. The board result for 64 x 16 is open.

## playback-gate-sweep-2026-12-19

Host model of the paced playback loop (`test/playback-pacing/test.cpp`, ring 1024, period 64, block 64, 900 s per run, one seed per scenario). Stalls: 3.61 a second, 5 to 10 ms, with a 13.8 ms tail at 1 in 815 (the board histogram). Each cell is playback xruns / capture xruns per 900 s; then the settled round trip in frames (mean of minutes 3 to 15). Fill primed to the gate at start.

| scenario | 704 (setpoint 768) | 832 (896) | 896 (960) | 960 (1024) |
|---|---|---|---|---|
| compute 16, nominal | 9/0; 772 | 2/0; 897 | 3/1; 961 | 0/0; 1024 |
| compute 16, playback +100 ppm | 10/0; 771 | 2/0; 897 | 5/1; 955 | 0/0; 1024 |
| compute 16, playback -100 ppm | 5/0; 769 | 3/0; 897.5 | 0/0; 960 | 0/0; 1024 |
| compute 16, capture +100 ppm | 11/1; 771 | 1/0; 896.5 | 0/0; 960 | 0/0; 1024 |
| compute 16, capture -100 ppm | 11/0; 772 | 1/0; 896 | 1/0; 960 | 0/0; 1024 |
| compute 32, nominal | 18/1; 777 | 3/0; 897 | 3/1; 955 | 0/0; 1024 |
| compute 32, playback +100 ppm | 25/1; 771 | 5/0; 898 | 6/2; 955 | 5/2; 1010 |
| compute 32, playback -100 ppm | 28/2; 769 | 5/1; 894 | 4/1; 954 | 0/0; 1024 |
| compute 32, capture +100 ppm | 34/2; 773 | 3/1; 892 | 7/2; 956 | 6/2; 1010 |
| compute 32, capture -100 ppm | 25/0; 774 | 8/1; 893 | 2/1; 955 | 6/2; 1011 |

Totals (10 histogram scenarios per gate): 704 gives 183 xruns (worst run 36); 832 gives 36 (worst 9); 896 gives 40 (worst 9); 960 gives 23 (worst 8). 960 discards 217 frames in total (0 to 99 per run). Under the as-coded two-block prime, the totals are 204, 53, 64 and 41 (worst 38, 11, 12, 10).

Stress (not the board profile): stalls uniform 5 to 13.8 ms at 3.61 a second, compute 32, nominal: 704 gives 93 playback and 14 capture xruns; 832 gives 95 and 21; 896 gives 57 and 15; 960 gives 57 and 19.

## direct-soak-old-and-new-2026-12-22

Two 71 minute soaks of the real binary on two `snd-aloop` loopbacks (`tools/audio/host-soak/direct-soak.sh`): a click every second is captured back and timed, while a driver plays, records and clears loops. Old is the gate that held its highest rise, new is the adaptive gate of ADR-096 (e120b048).

| | old | new |
| --- | ---: | ---: |
| click delay, median | 21.40 ms | 10.65 ms |
| click delay, mean of the minutes | 21.24 ms | 11.03 ms |
| minutes above 15 ms | 97 % | 7 % |
| lowest minute late in the run against the first five | +7.98 ms | -1.72 ms |
| trend over the run | +1.36 ms | +0.41 ms |
| playback dropouts | 4 | 8 |
| verdict | STAYS_UP | WANDERS |

The old build went from 13 to 21 ms at minute 2 and stayed there. The new one rises to 17 to 19 ms for one or two minutes, four times in the run, and comes back each time. `WANDERS` is a new verdict: the last five minutes differ from the first five by more than a block (here +1.70 ms) while the trend over the whole run does not. A made-up run with 2.5 ms of creep still reads as a rise.

<a id="pi4-deferred-witnesses-2026-12-22"></a>
## Pi 4 deferred witnesses 2026-12-22 (archive#pi4-deferred-witnesses-2026-12-22)

Netbooted Pi 4, CI binary of 77022fc4, MC-420 at 64 x 2 (128 frames), notes injected over `tcp/9401`, telemetry every 200 ms, one 6-minute run with three loops playing. No signal came in on either input (peak 0.001 or less), so input-driven load is not covered.

| phase | xruns | audio core, % | synth load | voices | synth late | MIDI input worst, us |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| idle | 0 | 9 | 0 | 0 | 0 | 67 |
| 16 engines, 2.8 s note each (peak 0.034 to 0.147) | 0 | 11 to 15 | 0.082 to 0.113 | 1 | 0 | 753 |
| 1 note, 60 s | 0 | 15 | 0.114 | 1 | 0 | 675 |
| 4 notes, 60 s | 0 | 16 | 0.137 | 4 | 0 | 97 |
| 8 notes, 60 s | 0 | 16 | 0.243 | 8 | 0 | 97 |
| twenty 10-note chords | 0 | 16 | 0.276 | 8 | 0 | 177 |
| 60 pad presses at 50 ms | 0 | 9 | 0.033 | 0 | 0 | 670 |
| 6 pitch-lock voices, 30 s | 0 | 14 | 0.042 | 0 | 0 | 89 |

Shed and arena fallbacks 0, LED send 73 us at worst, ALSA round trip 170 to 176 frames throughout. `uname -v` shows PREEMPT_RT. Only the audio thread (core 1) and the synth worker (core 3) run at FIFO 95; MIDI input 40, MIDI clock 41, USB interrupt 50; Link threads on core 2. Process start to first audio block 0.45 s; kernel start to first audio 16.3 s on netboot; an `rc-service aloop` restart 0.33 s.

The same run on the CI netboot overlay of 334660ac (the day's efficiency commits, and the watchdog and panic settings as the image build writes them): 0 xruns, late 0, synth peaks as above. Engine 11, sparse particle noise, read 0.004 at the 5 Hz sampling.

| audio core, % | 77022fc4 | 334660ac |
| --- | ---: | ---: |
| idle | 9 | 5 |
| three loops recorded | 14 | 9 |
| 8 notes held | 16 | 8 |
| 6 pitch-lock voices | 14 | 9 |
| synth load, 8 notes | 0.243 | 0.183 |

Round trip by sound on 334660ac 9.8 to 9.9 ms at an ALSA level of 198 frames, against 8.8 to 9.1 ms at 148 to 170. The level is set at start-up: over fifteen boots it was 147 to 191 with one or two playback xruns while starting, 233 with more. It then holds, and the ring caps it at 256, where the build before 2026-12-19 always sat.

<a id="performance-save-pi4-2026-12-22"></a>
## Performance save, load and delete on the Pi 4 2026-12-22 (archive#performance-save-pi4-2026-12-22)

Netbooted 91a593fb, 2 x 128, the user's USB drive, 20 loops, a pattern of 176 notes, seven filled sampler states, synth off. The longest block is the audio thread's run time per wake from the kernel's scheduler trace; the budget is 1333 us.

| step | result | longest block, us | xruns |
| --- | --- | ---: | ---: |
| 12 s before a save | telemetry `core_busy` at most 10 % | 453 | 0 |
| save, 26.5 MB | 7.5, 5.6 and 11.6 s | 462 | 0 |
| 12 s after a save | `core_busy` at most 10 % | 474 | 0 |
| load over another loop at 139.6 bpm | new loops in telemetry 268 ms after the release | 641 | 0 |
| the same after an aloop restart | 261 ms | 906 | 0 |
| delete | only that folder went, the other three kept their checksums | 844 | 0 |

The load times are upper bounds, telemetry ticks every 200 ms. After a load: 120.1 bpm, 20 of 20 loops playing, the pattern back, Link phase error 0.000 beats without a peer. The Scarlett capture shows no gap at the switch and no sample step above the music's own; a small click under a drum hit would not show, and nobody listened. The REC light's lit share grew with the progress. A load does not bring back the play mode. The median block was 173 us after the restart against 148 us before it, not explained.

<a id="factory-kit-overlap-2026-12-22"></a>
## Factory kits hit again before they fade 2026-12-22 (archive#factory-kit-overlap-2026-12-22)

On the Pi 4 (kits of ea358e85) the first sound came after 16.92 and 16.78 s with kits, 16.95 and 16.92 s without; the kits were in place at most 1.2 s after the audio started, 1 s of it deliberate. Kick, snare and bass at velocity 127 every 0.3 s peaked at the output tap at -0.01 dBFS (EDM), -2.4 (psytrance), -0.7 (lo-fi), -0.6 (percussive); boom bap reached the ceiling for 191 samples.

The headroom rule in kit.json covers one strike of the three. A pad struck again plays over its own tail. Summed offline from the files of 0e969d59 with their gain, at intervals of 125, 187.5, 300 and 500 ms, each hit up to 5 ms early or late, 24 runs a kit:

| kit | worst peak, tails overlapping, dBFS | worst peak, a new hit fades its own tail in 5 ms, dBFS |
| --- | ---: | ---: |
| EDM | +5.08 | -0.26 |
| psytrance | +0.81 | -1.36 |
| lo-fi | +2.78 | -1.23 |
| boom bap | +3.13 | -0.59 |
| percussive | +0.76 | -0.82 |

The remedy is in the sampler, not in the kits: lowering EDM enough would cost 5 dB on every hit.

<a id="stall-and-pattern-rig-hours-2026-12-22"></a>
## Stall and pattern rig hours 2026-12-22 (archive#stall-and-pattern-rig-hours-2026-12-22)

KO rig on Actions, simulated interface, daa0ac0f, two seeds of 60 minutes with a 10 ms stall every 400 s (run 51075538526): 18 stalls, playback gate 192 frames before and after each, servo at most 46 frames higher, 0 xruns, 0 s above the floor, 0 % of the hour above 15 ms, mic-through at most 5.92 ms, no slips, the KO within 2.6 ms.

Patterns, 67d8c775, five seeds of 30 minutes (run 51084927773): all 335 pattern passes played every note, no note dropped, no slips. Three seeds on the code before the fix (run 51084023681) also passed, so these runs do not show the fix; `test/note-sequencer` does, it fails without it. One mic-through reading of 54 ms in seed 5 is unexplained; the medians are the other runs'.

Sampler notes read 13 ms instead of 4 in some minutes of a jam. In the recordings of two earlier jams (sv-1, sv-2) every such note is one that sounded only through an effect, more than 60 dB below the direct note: the effect's own delay, not a rise in latency.

<a id="ko-hour-pi4-2026-12-22"></a>
## KO against the loops for an hour on the Pi 4 2026-12-22 (archive#ko-hour-pi4-2026-12-22)

Netbooted 91a593fb, 2 x 128, 1500 MHz. The KO's own sequencer (kick on every beat, hats, backbeat snare) on aloop's MIDI clock, against a blip loop, both in one Scarlett recording of 3524 s: nine first loops from 101 to 134 bpm, each after a clear, with loops, sampler and synth over them. 6058 beats, read by `tools/ko-sync/kick-grid.py`.

| figure | result |
| --- | --- |
| kick after the loop beat, at the output | 21.8 ms (1-beat first loop), 21.7 ms (4-beat), from a separate calibrated run |
| spread around the steady beat | p50 0.34, p95 0.66, worst 1.78 ms |
| drift, five cycles with a 1-beat first loop | -1.6 to +1.6 ms an hour |
| drift, four cycles with a 4-beat first loop | -30 to -38 ms an hour: the blip loop's length was rounded (ADR-037 amendment), not the KO |
| beats until in place after a new first loop | at most 4; 24 kicks missing in those beats, none later |
| clock ticks sent against beats elapsed | within 2 ticks in every cycle, no restart inside a cycle |
| xruns, late synth blocks, added skipped frames | 0, 0, 0 |
| round trip by sound | 10.21 ms before, 10.48 ms after |

`kick-grid.py` failed seven of the nine cycles. It flagged 79 hits away from their place; at each the low band at the usual place held at least half its usual level, so they are put down to low notes in the other loops. Marker steps of 5 to 138 ms in cycles 0, 2, 6 and 8 were not traced. The snare could not be read in cycles 3, 4 and 8, and a KO that lost clock ticks worth exactly 2 or 4 beats would not show.

Levels with the gains set that day, peak in dBFS at aloop's input, aloop's output and Scarlett input 1: rest -59.2, -59.2, -48.7; four KO pads -6.0, -6.0, -8.2; a loop of pads and four pads -6.0, 0.0, 0.0. The -6.0 is one input at full scale, halved in the mono sum: a recorded loop of struck pads has 5403 flat runs there, up to 69 samples long, so struck pads clip before aloop. The KO's own pattern peaked at 0.41 to 0.44 of 0.5, below it.

<a id="pi4-clock-and-voltage-2026-12-22"></a>
## Pi 4 clock and voltage 2026-12-22 (archive#pi4-clock-and-voltage-2026-12-22)

Netbooted 91a593fb, 2 x 128, 20 loops with sampler and synth, about 4 minutes a step, clock pinned by `scaling_min_freq` = `scaling_max_freq`, without `rcu_nocb_poll`. Longest block from the kernel's scheduler trace, budget 1333 us. Every step had 0 xruns and 0 late synth blocks.

| MHz | voltage setting | longest block, us | p99.9, us | synth load, max | ALSA round trip, frames | mean temperature | core, mV |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1500 | stock | 582 | 441 | 0.191 | 220.8 | 59.9 | 850 |
| 1000 | stock | 821 | 587 | 0.270 | 220.3 | 59.0 | 850 |
| 800 | stock | 834 | 700 | 0.337 | 219.2 | 58.7 | 850 |
| 700 | stock | 960 | 787 | 0.372 | 219.1 | 58.2 | 850 |
| 600 | stock | 1457 | 882 | 0.445 | 271.2 | 57.6 | 850 |
| 1500 | `dvfs=1` | 599 | 474 | 0.251 | 224.7 | 58.7 | 850 |
| 1000 | `dvfs=1` | 745 | 599 | 0.302 | 273.2 | 59.2 | 850 |
| 800 | `dvfs=1` | 866 | 716 | 0.429 | 263.4 | 59.0 | 850 |

The round trip in the two lower `dvfs=1` rows rose when the clock was changed under running audio; why was not looked into. RCU polling: 10,167 interrupts and 19,430 context switches a second with it over 20 minutes (8,769 and 14,997 over 4), 7,482 and 13,485 without. Hiding the console cursor (`vt.global_cursor_default=0`) gained nothing.

<a id="ko-clock-lead-pi4-2026-12-22"></a>
## KO clock lead and exact loop length on the Pi 4, 2026-12-22 (archive#ko-clock-lead-pi4-2026-12-22)

EP-40 on USB taking MIDI clock, four-on-the-floor pattern into input 2, everything heard at Scarlett input 1, 2 x 128 at 48 kHz. Each cycle records a new first loop; a 1318.5 Hz blip in a one-beat loop marks the grid, and the saved take gives the blip's place in the loop, so the figure is the KO's kick against the loop top as heard.

| build | `midi_clock_lead_us` | first loops | tempos, bpm | kick after the loop top, ms | xruns |
| --- | ---: | ---: | --- | --- | ---: |
| 3b05b00e | 0 | 8 (7 readable) | 105.8 to 137.5 | 24.35 to 24.67 | 0 |
| 51b85f67 | 24400 | 6 | 105.9 to 137.5 | -0.35 to -0.16 | 0 |
| dcb00366 | 24400 | 6 | 105.8 to 137.4 | -0.96 to -0.52 | 0 |

24000 suits both builds. The offset does not depend on the tempo or on the first loop's beat count. Around each cycle's usual place the kick spreads 0.35 ms at the median and 0.70 ms at the 95th percentile. Single kicks read 200 to 380 ms away in long jams while other loops sound; they come from the reader picking another sound's onset or are not explained.

Drift: a one-beat loop on a four-beat first loop kept its place against the master phase within 0.04 samples over 400 s on both builds (beat lengths 21455.75 and 24735.75 samples), where the rounded length moved 30 to 38 ms an hour (archive#ko-hour-pi4-2026-12-22). Round trip by sound on 3b05b00e: 8.71 ms, 0 xruns.

Early stops, first loop 4 beats of 500 ms, later takes of 1 and 4 beats stopped 250, 150, 100, 60 and 20 ms before the target and 20 and 100 ms after it: 3b05b00e gave 0.125 beat in 8 of the 10 early takes, 51b85f67 the right length in all 14. A one-beat take stopped 150 or 250 ms early is half a beat by the quantise list.

<a id="instrument-witness-pi4-2026-12-22"></a>
## Undo, performances, controllers and kits on the Pi 4, 2026-12-22 (archive#instrument-witness-pi4-2026-12-22)

Netbooted 51b85f67, 2 x 128, APC Key 25, EP-40, a FAT stick; output captured at Scarlett input 1. 0 xruns in every row.

| what | result |
| --- | --- |
| Clear-all, then SHIFT+PLAY 3 s later, four loops | all four play again; 23 samples from their old phase over about 11 s of capture, the drift of the two crystals; the KO was stopped for this one |
| Clear-all right after the loop top (phase 0.006 to 0.029), four times | the band above 9 kHz ends at -36.8 to -57.3 dBFS peak against -36.4 to -37.2 while playing: no click above the material |
| tcp/9401 client closed 300 ms into a held loop pad | the loop stays |
| APC unbound and bound again on the USB bus, four times read | read again 40 to 70 ms after the bind; loops stay |
| tcp/9401 at the Pi's Wi-Fi address | no token and a wrong token: 0 events and a refusal in the log; right token and loopback: accepted |
| LED writes with 20 loops playing | 133 in 26 s: the metronome pad 104, the drum button 25, 4 the REC light; no loop light |
| KO restarts | one per first loop, none for a clear-all |
| Synth | the start-up probe reads 3908 us p99.9 for an 8-note chord on core 3, so it stays on the worker, three blocks ahead |

Performances in format 2 (ADR-138), the same 20 loops, sampler states and pattern as the format 1 figures of archive#performance-save-pi4-2026-12-22:

| | format 1, 91a593fb | format 2, 51b85f67 |
| --- | ---: | ---: |
| size of one save | 26.5 MB | 8.4 MB |
| first save | 7.5 s | 3.0 s |
| save again | 5.6 s | 0.7 s |
| longest audio block while saving and after, us of 1333 | 474 | 390 |
| longest audio block, load | 641 | 437 |

The writer thread runs at nice 10 on core 2. The load is armed by one press and starts with the second; the loaded set showed 56 ms after it. A 1 s hold turned the light off and moved the folder to `.trash-`, SHIFT+PLAY brought it back.

Kits, kick, snare and bass at velocity 127 every 0.3 s, at aloop's output:

| kit | peak on ea358e85, dBFS | peak on 51b85f67, dBFS | samples over -0.1 dBFS, before and after |
| --- | ---: | ---: | --- |
| EDM | -0.01 | -0.99 | 1, 0 |
| psytrance | -2.39 | -2.62 | 0, 0 |
| lo-fi | -0.69 | -1.56 | 0, 0 |
| boom bap | 0.00 | -1.15 | 191, 0 |
| percussive | -0.58 | -1.13 | 0, 0 |

<a id="playback-only-pi4-2026-12-22"></a>
## Playback-only on the Pi 4, 2026-12-22 (archive#playback-only-pi4-2026-12-22)

51b85f67 on the netbooted Pi 4 with the playback side of the AIR 192 alone (`ALOOP_PROC_ROOT` pointing at a card tree without the capture direction, `instrument_device = hw:Unset,0`), 2 x 128 at 48 kHz, APC Key 25 in use. The log reads `playback: capture none, playback hw:A4,0`, the first block came 34 ms after the control thread was ready. Ten minutes (609 s) with 20 loops, synth chords and dial sweeps: 0 xruns, 0 late synth blocks, 0 skipped frames, output latency 5.0 to 5.3 ms, audio core at most 4 % busy by telemetry, 47998.5 samples a second by the host's clock (-31 ppm). The five kits peak at the Scarlett within 0.2 dB of the duplex run except psytrance, 0.7 dB louder. A PCM5102 and a Codec Zero were not on the bench.

<a id="arm-lead-pi4-2026-12-22"></a>
## First loop length and the arm lead on the Pi 4, 2026-12-22 (archive#arm-lead-pi4-2026-12-22)

dcb00366 (ADR-140), 2 x 128, 40 first loops of 0.5, 0.73, 1 and 2 s, presses sent over the wired link and timed at the sender. Loop length minus the time between the two presses: median 0.12 ms, lowest -0.10 ms, highest 1.37 ms. `arm_lead` read -63 samples, the clamp, in 25 of the 40; every take off by more than 0.2 ms is one of them, and the takes with a free lead are within 0.1 ms. The capture reaches the block about a millisecond after it was sampled, so a press handled at the top of a block often belongs after that block's last sample. Arming such a take one or two blocks later, by its press time, would remove the error without adding delay. On the same build: round trip by sound 8.71 ms, all 14 early and late stops at the right length, a loop erased by a 1.3 s hold plays again after SHIFT+PLAY, 0 xruns.

<a id="display-beat-2026-12-22"></a>
## Beat to screen, before and after the beat line, 2026-12-22 (archive#display-beat-2026-12-22)

`.github/workflows/display-beat.yml` run 51175758493 (d9725199), before 970a0929: panels on an arm64 runner, HDMI on `vkms` at 60 Hz in an x86-64 VM. 40 s at 127.3 bpm, 83 or 84 beats. The error is the time a beat is shown minus the time it is heard; the press is a recording start until the screen shows it. Emulated wire and refresh times, no real glass; CPU and wakeups are those of the display threads.

| path | version | median error, ms | 95 % within, ms | latest, ms | beats missed | press median, ms | CPU, us per s | wakeups per s |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| HDMI | before, fbdev | 275.8 | 452.0 | 460.9 | 18 | 296.4 | 574 | 2.2 |
| HDMI | after, KMS | -0.32 | 7.8 | 8.0 | 0 | 17.1 | 3043 | 32.2 |
| Matrix Orbital, 19200 | before | 243.7 | 457.2 | 465.6 | 5 | 234.9 | 238 | 2.4 |
| Matrix Orbital, 19200 | after | 0.15 | 0.27 | 0.7 | 0 | 27.0 | 945 | 23.6 |
| Matrix Orbital, 115200 | after | 0.15 | 0.24 | 0.3 | 0 | 25.6 | 1021 | 23.7 |
| Crystalfontz | before | 224.4 | 446.2 | 465.2 | 5 | 275.5 | 255 | 6.3 |
| Crystalfontz | after | -0.44 | 0.57 | -0.3 | 0 | 34.2 | 1033 | 35.6 |
| HD44780 | before | 222.7 | 450.6 | 463.0 | 5 | 263.6 | 183 | 6.3 |
| HD44780 | after | -0.07 | 0.07 | -0.1 | 0 | 27.3 | 898 | 35.5 |
| OLED | before | 97.4 | 188.2 | 192.9 | 0 | not read | 498 | 26.6 |
| OLED | after | 0.04 | 0.44 | 14.7 | 0 | not read | 1250 | 64.6 |

<a id="silent-usb-gaps-2026-12-22"></a>
## Silent USB gaps raise the round trip on the Pi 4, 2026-12-22 (archive#silent-usb-gaps-2026-12-22)

MC-420 (AIR 192 4) at 64 x 2, kernel 6.12.121-aloop-rt, dcb00366. ALSA round trip in frames; "by sound" is note to Scarlett.

| state | xruns | ALSA round trip | by sound |
| --- | ---: | ---: | ---: |
| 20-minute jam, earlier build | 0 | 163 to 170 | |
| after boot | 0 | 168 to 173 | 8.71 ms |
| after the 20-minute jam and a trace, 40 min up | 1 | 294 to 299 | 11.32 ms |
| after 120 stops of a few microseconds, 80 min later still | 4 | 297.9 | |

Six restarts started at 164, 177, 180, 190, 190 and 233 frames. In the raised state the playback ring held 98 to 128 frames and the USB transfers 126 more. Changing the CPU clock and switching the kernel trace did not move a level that was already full. Before the fix, stops of 0.5 to 6 ms each gave a counted capture xrun, and its refill left the round trip anywhere from 121 to 234 frames.

The same 20-minute 20-loop jam on three builds, with 40 stops of a few microseconds in 4 s once a minute, and the last build without stops:

| build | start | median | 95th percentile | time above 200 | xruns | lost frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| dcb00366, no hold | 165 | 258 | 329 | 78.4 % | 11 | 2361 |
| 538dd140, first hold, 12 minutes | 118 | 174 | 233 | 11 % | 0 | 0 |
| 3de7a9af, back to the start level | 131 | 153 | 223 | 8.0 % | 28 | 3647 |
| 6183d2cf, 160-frame floor, kernel 6.12.123, prebuilt root | 163 | 174 | 231 | 9.5 % | 2 | 368 |
| 6183d2cf, no stops, 34 minutes, stopped early to pair a keyboard | 172 | 164 | 173 | 0 % | 0 | 0 |
| ca66e9d5, no stops, 55 minutes, 160-frame target | 131 | 162 | 163 | 0 % | 0 | 0 |
| 3de7a9af, no stops, 10 minutes, target 161.5 | 167 | 167 | 169 | 0 % | 0 | 0 |

The 28 xruns came from a target of 129 to 161 frames: only two reads in that hour came more than 2.6 ms after the one before, so the playback ring ran dry without a long stall. With the target set by hand, one burst and five quiet minutes (one run each): 140 and 150 frames had 2 xruns each, 160 and 172 none. Hence the 160-frame floor. In the same hour the kernel logged "Undervoltage detected!" four times: the supply of this Pi dips.

<a id="silent-gap-cause-2026-12-23"></a>
## Two silent gaps of the 2026-12-23 session, a96cc7bc on the Pi 4 (archive#silent-gap-cause-2026-12-23)

Both came to streams running below the 160 frames that ADR-155 holds as the lowest safe delay. Neither came with a take end or a journal.

| gap | delay before | frames |
| --- | ---: | ---: |
| after the restart at 11:21 | started at 86 to 115 | 56 |
| 11:28:16, 0 xruns | 118, after the one planned quiet restart of the streams | 50, then 21 more |

- Recorded time by delay, all telemetry with these fields: below 130 frames 0.6 min with one gap; 130 to 150 5.9 min, 150 and more 7.1 min, none. The jam of ca66e9d5 that began at 131 had one in 55 min, three jams that began at 167, 172 and 163 had none noted. Consistent, too few for proof.
- The planned restart after boot starts the delay anew by chance: 163 to 137 in one session, about 160 to 118 in the other.
- The take had closed about 1.4 s before the gap. The journal publishes once a second (890 publishes recorded, 12 take ends, one gap), so one always falls in the same second.
- Loop engine and journal on the desktop, thread CPU time, 64 frames, three loops playing, 3 x 40 takes: an ordinary block 3.3 us in the median, the block in which a take settles 23 us, at most 70 us of 1333.
- Open: whether the block came late or the card asked early. `round_trip_hold.last_gap` in the status answers it at the next gap: `longest_interval_us` near 1333 means the block was on time; well above it, `work_in_it_us` tells our own work from waiting.

<a id="pi4-usb-irq-and-leds-2026-12-23"></a>
## USB interrupt placement and board loads on the Pi 4, 2026-12-23 (archive#pi4-usb-irq-and-leds-2026-12-23)

- The USB interrupt cannot go to the audio core. The Pi 4's xHCI sits behind the "BRCM STB PCIe MSI" controller, which has no affinity: writing `/proc/irq/29/smp_affinity_list` answers "Operation not permitted", and all 9.4 million interrupts so far were on core 0. Only its handler thread moves (cores 0 and 2 allowed). A 4-minute 20-loop jam with the interrupt "steered" to core 1 therefore equals its control: 8424 against 8388 interrupts a second, 15106 against 15129 context switches, 59.1 against 58.8 C.
- The onboard audio is already off (no bcm2835 card). The PWR and ACT LEDs are on; their saving needs a power meter, and the PWR light is the only sign of power on a headless box, so they stay. `gpu_mem` stays at the firmware's default: 3.9 GB is free for aloop's pool, and the smaller firmware has no KMS for the HDMI screen.
- The same 20-minute jam on two builds of 2026-12-22, the afternoon one (before 30620c12, with `rcu_nocb_poll`) and dcb00366 (without it), both at 1500 MHz, 850 mV, 0 xruns: interrupts 10168 to 7594 a second, context switches 19435 to 12752, audio thread 11.2 to 6.8 % of its core, audio core busy 11.0 to 6.7 %, block compute median 14 us and longest 65 us of 1333. Temperature 59.3 C both times.

<a id="prebuilt-root-pi4-2026-12-23"></a>
## The prebuilt root and trimmed kernel on the netbooted Pi 4, 2026-12-23 (archive#prebuilt-root-pi4-2026-12-23)

Seconds from kernel start to `[boot] first audio block`, 6.12.123-aloop-rt:

| boot | first audio block |
| --- | ---: |
| prebuilt root, 6183d2cf, three boots | 16.57, 16.58, 16.58 |
| prebuilt root, ca66e9d5 | 16.50 |
| package install, no `aloop_root=` | 17.52 |
| `aloop-root.sqfs` missing on the server, falls back to the package install | 16.98 |

No failed firmware in dmesg. USB audio, USB MIDI, the access point and Bluetooth (BCM4345C0 patch) work; pairing powers the radio, it scans 30 s and powers off. The status names the served build id and commit. A status query during a 20-loop jam is answered in 0.8 ms median, 6.1 ms at most of 120. With no page open the portal does not wake once in 60 s.

<a id="pi4-session-wifi-portal-2026-12-23"></a>
## Wi-Fi, the portal page and cycles during a 55-minute session on the Pi 4, 2026-12-23 (archive#pi4-session-wifi-portal-2026-12-23)

ca66e9d5, netbooted, 64 x 2, `tools/efficiency/pi-jam.js` with up to 20 loops the whole time: 0 xruns, 0 late synth blocks, round trip 131 frames after the start, then 162 median and 175 at most, one silent gap of 70 frames taken back.

| | Wi-Fi off | Wi-Fi on, access point, nobody joined |
| --- | ---: | ---: |
| SoC, mean of the last 10 of 20 minutes | 55.2 C | 58.1 C |
| SoC, highest | 56.5 C | 59.4 C |
| ARM clock | 1500 MHz | 1500 MHz |

One run each, off first, and the second half was still warming when it ended, so the 2.9 C is probably low. Wi-Fi was off again after five idle minutes; `rc-service net-idle wake` had the access point up in 8.2 s. No undervoltage was logged.

Portal page open and visible for 9.8 minutes, in a desktop browser over the cable: aloop-portal used 0.58 % of a core and woke 93 times a second, xruns stayed flat. No page open: 0 wakeups in 60 s.

Cycles and instructions per block over 60 s, 45,000 blocks each, none lost:

| thread | cycles mean | cycles p99 | instructions mean | instructions per cycle |
| --- | ---: | ---: | ---: | ---: |
| audio, core 1 | 145,909 | 306,222 | 115,345 | 0.79 |
| synth, core 3 | 255,128 | 565,079 | 246,579 | 0.97 |

A block is 2 million cycles at 1500 MHz. These are a Cortex-A72's figures; the 0.7 behind the budget is assumed for the Cortex-A53 and still wants a Pi 3.

Control loop: on f6b2e86f `status.json` changed 20 times in 20 s, status was answered in 0.8 ms median and 6.1 ms at most of 120 during the jam, and an hour passed without a watchdog reset. With no keyboard paired the Bluetooth UART raised no interrupt in 60 s.

Loudness of that jam: 15.6 % of the master's samples above -3 dBFS, 8.9 % would have clipped without the knee (ADR-125). It stacks 20 full-level loops under eight-note chords.

<a id="smk-dee-radio-2026-12-23"></a>
## Why a quarter of SMK-dee's Bluetooth packets came late, Pi 4, 2026-12-23 (archive#smk-dee-radio-2026-12-23)

b2a88fd4, link at 7.5 ms, hold 8.5 ms, RSSI -58 to -77 dBm. Every packet was read from the kernel's monitor socket with the keyboard's stamp; "late" is more than 8.5 ms after the best packet of the surrounding seconds. The clock makes nearly all of the 50 packets a second, so the status counter `late` is almost only clock.

| stretch | channels in use | late | 99 % of packets within |
| --- | --- | ---: | ---: |
| Wi-Fi access point on, first two minutes | 24 | 29.0 % | 28.6 ms |
| Wi-Fi off | 31 at the end | 22.9 % | 19.0 ms |
| Wi-Fi on again, five minutes later | 12 (0 to 10 and 36) | 19.0 % | |
| Wi-Fi off | 20 to 21 (0 to 19, 36) | 15.1 to 15.4 % | |

- The delay comes in whole connection events. Kernel to reader took 0.09 ms median and 0.4 ms at 99 %, so interrupt and thread priority play no part. The controller was not scanning.
- The controller gave up the channels from 2448 MHz up, step by step, and lateness fell with them. The lab computer's Wi-Fi beside the Pi is on channel 11 (2452 to 2472 MHz); it was not switched off to prove it. Our own access point (channel 6) costs about 4 points once the map has settled.
- Within one map, hops onto a stand-in channel did as well as direct ones (36 to 38 against 38 to 40 arrivals per 100), so the keyboard's channel remapping is sound.
- The last 15 % is even over all channels and repeats every 188.5 ms (power 236 against about 10 for noise), so it is timing and not interference, probably the keyboard's own sending; the cause is not proven.
- Of 76 notes played, 84 % landed exactly on the 8.5 ms hold, 8 % more than 3 ms after it, the latest 7.6 ms after it. A hold of 12 ms would still leave 8 % of the played messages late, 16 ms 4 %.
- Controls seen: pad notes 44, 45 and 36 recorded loops 1, 2 and 9; knob 1 is CC 20, fader 2 CC 71, mod wheel CC 1; keys on channel 1; the switch to controller mode is four all-notes-off on channel 1. All as in `controller_tables.h`. Which row the pads with notes 36 to 43 are in is still the owner's to say.

<a id="pi4-b2a88fd4-idle-2026-12-23"></a>
## b2a88fd4 against f6b2e86f with only the KO pattern playing, Pi 4, 2026-12-23 (archive#pi4-b2a88fd4-idle-2026-12-23)

Netbooted, 64 x 2, a KO pattern on input 2, clock to the KO, no controller press, no loop, no keyboard paired; status read every 2 s. The input was silent for f6b2e86f and sounded for b2a88fd4 the whole time.

| | f6b2e86f, 32 min | b2a88fd4, 30 min |
| --- | ---: | ---: |
| round trip, median (lowest to highest), frames | 157.6 (156.6 to 159.9) | 136.9 (136.3 to 137.3) |
| xruns, skipped frames | 0, 0 | 0, 0 |
| silent gaps | 1 of 16.6 frames | 0 |

Every five-minute median of b2a88fd4 was 136.9. One stream start each: a two-period ring starts anywhere from about 130 to 160 frames, so the 21 frames are not credited to the build. First audio block 17.0 s after the kernel started, no undervoltage, no failed service. The Pi made its own remote token (mode 600) and the lab read it over SSH.

<a id="display-beat-2026-12-23"></a>
## Screens that sleep between beats, 2026-12-23 (archive#display-beat-2026-12-23)

`.github/workflows/display-beat.yml` run 51199972248 (23f1b1e5): the quarter frame rate (970a0929), the polling version (d9725199) and the event-driven one. Emulated panels on an arm64 runner with its CPUs kept from halting, HDMI on `vkms` at 60 Hz in an x86-64 VM; playing 40 s at 127.3 bpm, stopped and empty 20 s each. Each cell reads quarter rate / polling / event-driven.

| path | scene | wakeups per s | CPU, us per s | median error, ms | 95 % within, ms | beats missed | press median, ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| HDMI | playing | 2.2 / 32.2 / 5.1 | 588 / 3627 / 708 | 260 / -0.15 / -0.11 | 453 / 7.9 / 7.7 | 18 / 0 / 0 | 126 / 23.0 / 13.3 |
| HDMI | stopped | 1.0 / 32.2 / 1.4 | 180 / 2204 / 158 | | | | |
| HDMI | empty | 1.0 / 30.4 / 1.4 | 125 / 1581 / 135 | | | | |
| Matrix Orbital | playing | 2.4 / 23.7 / 5.2 | 122 / 340 / 193 | 243 / 1.05 / 0.89 | 449 / 1.95 / 3.21 | 5 / 0 / 0 | 269 / 31.7 / 5.7 |
| Matrix Orbital | stopped | 1.1 / 23.7 / 1.4 | 78 / 317 / 80 | | | | |
| Matrix Orbital | empty | 1.1 / 20.4 / 1.4 | 65 / 179 / 75 | | | | |
| Crystalfontz | playing | 6.3 / 36.1 / 13.8 | 125 / 434 / 250 | 242 / -1.44 / -1.33 | 447 / 2.35 / 2.13 | 5 / 0 / 0 | 255 / 34.9 / 2.9 |
| Crystalfontz | stopped | 2.5 / 30.2 / 1.4 | 70 / 370 / 56 | | | | |
| Crystalfontz | empty | 1.1 / 20.4 / 1.4 | 42 / 172 / 49 | | | | |
| HD44780 | playing | 6.3 / 35.6 / 13.7 | 104 / 318 / 163 | 245 / -0.08 / -0.07 | 451 / 0.08 / 0.08 | 5 / 0 / 0 | 226 / 22.8 / 1.5 |
| HD44780 | stopped | 2.5 / 30.0 / 1.4 | 78 / 278 / 85 | | | | |
| HD44780 | empty | 1.1 / 20.4 / 1.4 | 68 / 186 / 77 | | | | |
| OLED | playing | 28.8 / 66.6 / 41.2 | 214 / 742 / 356 | 99 / 0.03 / 0.04 | 183 / 0.03 / 0.06 | 0 / 0 / 0 | not read |
| OLED | stopped | 10.6 / 46.9 / 2.8 | 133 / 663 / 108 | | | | |
| OLED | empty | 3.6 / 22.2 / 2.6 | 92 / 346 / 102 | | | | |

The pty's own kernel worker shares a CPU with the spinners, which adds 1 to 3 ms to both serial panels in either version. With halting CPUs the event-driven Matrix Orbital read 0.19 ms median and 0.39 ms at 95 %. Latest OLED beat: 12.9 ms polling, 0.06 ms event-driven.

Run 51204158996 (971edbf9) repeats it: event-driven wakeups 5.1 on HDMI, 5.2 on the Matrix Orbital, 13.6 on the HD44780, 41.1 on the OLED; no beat missed. With halting CPUs a bare sleeping thread was 2.1 and 3.4 ms late at 95 %, the Matrix Orbital 2.2 ms and the HD44780 3.5 ms.

<a id="ble-pairing-after-restart-2026-12-23"></a>
## Bluetooth pairing after a restart, netbooted Pi 4, 2026-12-23 (archive#ble-pairing-after-restart-2026-12-23)

| build | pairing copies before the restart | after the restart |
| --- | --- | --- |
| pipeline 51281802804 (0307a877, aloop binary fc41b80b) | `/run/aloop` only | 0 remembered keyboards, radio off |
| pipeline 51290558502 (efc22a3b) | USB drive | `1 remembered keyboard(s) from the USB drive`, SMK-dee connected, no copy in `/run/aloop` |

The sound was back 43 s after both restarts. The keyboard needed longer: with 0307a877 and its pairing put back by hand, four listening passes of 15 to 45 s heard nothing from it and it returned about 15 minutes later; with efc22a3b it returned about two minutes after the sound, after its BT button was held twice. A third restart (09:33:10 UTC, efc22a3b, nobody at the keyboard) settled it: not connected 30 minutes later at the last look before anybody touched it, while the Pi searched for every device 1.5 s in 9 and heard a speaker, and a second listener heard the same speaker and no keyboard. The Pi cannot call back a keyboard that does not advertise.

Cause in the SMK-dee 1.6.1 source, by reading: `hw_rx_service` sets `rx_seen` before it looks at the CRC status, and `hw_event_service` also takes `EVTCOUNT == counter` for a reception; either restarts the supervision timer, so a link whose other side vanished never ends and advertising never starts (keremimo/melodee pull request 136 reports the same). Our part: `REBOOT` restarted the board without disconnecting. From 91f95c0b a planned restart and SIGTERM disconnect first; its witness on the Pi is still open, and a power cut needs the keyboard's fix. Every start of efc22a3b counted one capture xrun before the first audio block and none after (one in 3665 s): both streams were started, left unread for longer than the 128-frame ring, and started again at 17.0658 s. 64e73566 creates the stall-watcher thread before the streams start instead of after; whether that removes it is open.

Later the same day on a96cc7bc: disconnected before the restart, the keyboard was back 1.4 s after the sound. After the Pi's radio was switched off without a goodbye for 5 s it was not: silent to the Pi for over 7 minutes, through a second radio-off of 30 s and a restart of the sound, and to a second listener for the last 3 of them. Nothing a normal controller can send ends that link: the keyboard takes only packets on its old access address, channel hops and encryption counter, and those went with the radio. A shorter supervision timeout does not help, since every event may count as heard, and makes our side leave sooner. Our timeout stays 1 s: 625c7662 raised it to 3 s, which was taken back the same day (owner), because no test shows a gap that 3 s saves and 1 s loses, while a held note would hang for up to 3 s. A keyboard that lengthens it is asked back to 1 s each time (test/ble-midi, simulated controller). In 58 minutes of play the longest pause between packets was 75 ms.

The Scarlett session (clicks on erase, clear and undo, round trip by sound) stopped after 38 s, before its first erase, because real notes arrived. The radio-off takes have not run.

<a id="ko-start-three-ways-pi4-2026-12-23"></a>
## The KO starts with the first loop: three ways, netbooted Pi 4, 2026-12-23 (archive#ko-start-three-ways-pi4-2026-12-23)

Image 7aeca76a (aloop binary acc80385), EP-40 on input 2, Scarlett input 1, nine first loops of 8 beats at 104, 118 and 131 bpm, `tools/audio/ko-start-take.cjs` and `ko-start-analyze.py`. Each kick is compared with the same kick one loop later. The pattern is a kick on every beat.

| way | first kick late, ms (three takes) | kicks from the second beat, ms |
| --- | --- | --- |
| Start at the press, 24 ms made up over one beat | 39, 35, 59 | -1.9 to +2.3 |
| Start at the press, made up in four pulses | 39, 63, 28 | -1.0 to +0.6 |
| next beat, by Song Position and Continue | 37, 46, 24 | -2.1 to +2.0 |

The scatter of 1 to 2 ms is there in every beat of the loop, long after each way has caught up, so it does not tell the ways apart.

The KO stood still only before the first of the nine; in the others it was still playing from the loop before, so the first kick of those rows is partly the old pattern. 0 xruns, 0 silent gaps. `start_late_us` read 23.3 to 36.5 ms, of which 24 ms are the lead: seven Starts left within 1.1 ms of the press, two 8.7 and 12.5 ms after it, held up in the control thread (changed since, ADR-168). The 63 ms is a misreading: a kick of the old pattern hid the new one, whose second hit lies about 30 ms late. Counted from the Start the EP-40's first kick needs 28 to 59 ms, against 24 ms for every later one. The Song Position way is not proven, because every beat of the pattern sounds alike.

<a id="pi4-clicks-load-heat-2026-12-23"></a>
## Restart, clicks, load and heat, netbooted Pi 4, 2026-12-23 (archive#pi4-clicks-load-heat-2026-12-23)

Same image. Restart: telemetry back 34.9 s after the command (a96cc7bc: 42.0 s), aloop started 10.1 s after the kernel (16.4 s), first audio block at 10.8 s (16.6 s), no failed firmware.

Clicks with the synth at its defaults, loops at -20.3 dBFS RMS, silence at -62.9: 0 in 32 (8 each of erase, undo of erase, clear, undo of clear), 0 xruns.

Load and heat: four loops, six held notes, every part of BUILD and CLOUD running (levels in docs/BENCH.md), five minutes.

| read | idle median / 95th / worst | load median / 95th / worst |
| --- | --- | --- |
| core 1 busy, % | 4.0 / 4.0 / 5.0 | 8.9 / 9.9 / 10.9 |
| core 3 busy, % | 0 / 0 / 0 | 17.8 / 19.0 / 20.0 |
| temperature, C | 53.1 / 54.0 / 54.0 | 54.0 / 54.5 / 55.5 |
| ARM clock measured, MHz | 1500 | 1500 |
| late synth blocks, voices shed, xruns | 0 | 0 |
| silent USB gaps | 0 | 1 |

No throttling. The phase after the load was not measured: the put-back turned the dials of the wrong page and ended the run (fixed since).

<a id="pi4-bench-2026-12-23"></a>
## The full bench on the netbooted Pi 4, 2026-12-23 (archive#pi4-bench-2026-12-23)

Image 7aeca76a (aloop acc80385), 15:29 to 16:41 UTC, `tools/pi-window/bench.cjs` without trip-after, EP-40 stopped.

- Passed: build, USB interrupts at 90 off the audio cores, Wi-Fi rules, page server asleep with no page, ten minutes with a page (0.57 % of a core, 0 xruns), first loops within 0.86 ms of the presses, the KO's clock with Wi-Fi off, coming up (8.6 s) and dropping, a hung aloop replaced in 0.65 s, a service stop of 18 s, the restart of the board (sound after 33.8 s, first audio block 10.4 s after the kernel).
- `kill -9`: sound back after 0.36 s. One of three loops came back: the other two held only silence (ADR-150, repaired).
- Card switched off for 3 s: silent from 0.1 to 12.9 s on the Scarlett, then the loop plays on at its level, through the route for a new card and not through a stall reopen (ADR-126, repaired). 2.37 million failed reads in between.
- Level over the long play: aloop's own USB recording of 15:51 to 16:21 peaks at 0.230 to 0.245 in every full minute, -24.3 to -24.5 dBFS RMS. No growth. The one reading of 0.3524 that ended the step came at 16:38; the recording of that time was overwritten and the input was not logged, so its cause is not known. The EP-40 alone, at its level of that day, reaches 0.373 at the output.
- Cycles, four quiet loops and chords, audio core: 112,612 a block in the mean, 263,068 at the 99th percentile, of 2 million; 0.53 instructions a cycle, synth core 0.76. The 20-loop jam of ca66e9d5 had 145,909 and 0.79. The 0.7 the step asked for is the budget's assumption for the Cortex-A53 and no measure of this board; the step now judges the 99th percentile against the block.
- Silent USB gap, idle, 3445 s after a restart of aloop: `delay_before` 115.2 frames, `lowest_queue` 1, `longest_interval_us` 1577, `work_in_it_us` 71. The stream had started at 115 frames, not the 160 of ADR-155, and a block 0.24 ms late emptied it; the time was waiting, not our work. The start depth varied from 115 to 172 frames over the restarts of that day.
- Round trip by sound 19.65 ms, as in every take of the day (19.5 to 20.0), ALSA 159 frames; 11.1 to 11.6 ms of it were the lab computer's (archive#scarlett-held-back-2026-12-23).

<a id="scarlett-held-back-2026-12-23"></a>
## Why the round trip by sound read 16 to 20 ms on 2026-12-23 (archive#scarlett-held-back-2026-12-23)

The takes of 2026-12-22 recorded from the Scarlett's PipeWire node `pro-input-0` (profile pro-audio), those of 2026-12-23 from `multichannel-input`, the profile after the Scarlett was plugged in again. The takes timed the recording by the arrival of its sound. In the second profile PipeWire declares 512 frames of latency for the input and leaves 454 to 566 frames in the kernel's buffer after each read (`/proc/asound/card4/pcm0c/sub0/status`).

The same recording timed both ways on the lab computer, arrival minus the card's own counter, per 5 s after the first slot:

| `--latency` | arrival late, ms |
| --- | --- |
| default, as in every take up to trip | 11.41 11.23 11.24, again 7.43 11.51 11.59 |
| 256, as in trip-after | 8.47 11.56 11.64, again 8.21 11.42 11.67 |
| 1024 | 11.48 11.22 11.10 |
| 2048 | 11.59 11.36 11.44 |

In the first seconds the error is only 1 to 9 ms and then jumps: that is the "lost buffer" of 9 to 10 ms in every report of the day. Nothing was lost.

| take | by arrival, ms | corrected, ms | ALSA, frames |
| --- | ---: | ---: | ---: |
| 2026-12-22, pro-input-0 | 8.71, 8.8 to 9.1 | the hold-back of that profile was not measured | 148 to 170 |
| 2026-12-23 trip | 19.65 | 8.1 to 8.6 | 159 |
| 2026-12-23 trip-after | 16.66 | 5.0 to 8.5 | 113 |

The test note's attack is the same in all takes of the day: from 3 to 50 % in 0.1 ms. The recorder now takes its time from the card's counter: spread 0.13 ms over 25 s at a load of 26, and a recorder frozen for 1.5 s is reported as lost audio.

<a id="stream-start-140-2026-12-23"></a>
## How late a block may be, by the depth of the two-period ring (archive#stream-start-140-2026-12-23)

Model, not yet the Pi: `test/round-trip-hold/late-block.cpp` with the real `RoundTripHold`, 64 x 2 at 48 kHz, 6-frame USB packets. Its one constant, the part of the round trip that is not in the playback queue (102.5 frames), comes from the gap recorded on the Pi on 2026-12-23: 115.2 frames, a block 0.24 ms late, queue down to 1. Worst case: a USB packet falls due just before the late block.

```
depth at the start, frames | as started: withstands a block late by | landed at | withstands
                       115 |                                 0.13 ms |       141 | 0.68 ms
                       125 |                                 0.34 ms |       141 | 0.67 ms
                       137 |                                 0.59 ms |       141 | 0.67 ms
                       140 |                                 0.65 ms |       140 | 0.65 ms
                       150 |                                 0.86 ms |       140 | 0.65 ms
                       160 |                                 1.07 ms |       140 | 0.65 ms
                       172 |                                 1.32 ms |       140 | 0.65 ms
```

Every start from 110 to 233 frames lands within 138 to 146; over starts spread evenly from 115 to 172 the mean delay falls by 3.6 frames. Against 140 speaks the row of 2026-12-22 (archive#silent-usb-gaps-2026-12-22): with bursts of provoked stops 140 and 150 frames had 2 xruns each, 160 and 172 none.

<a id="late-reads-two-clocks-2026-12-23"></a>
## The late reads of the Pi 4 are two clocks drifting past each other (archive#late-reads-two-clocks-2026-12-23)

All `[diag-gap]` lines of the Pi's logs of 2026-12-22 and 2026-12-23, 64 x 2. The log keeps one line in ten seconds and only what is above 2.00 ms, so the counts are lower bounds.

| log | build | lines | at most 2.05 ms | above 2.2 ms |
| --- | --- | ---: | ---: | --- |
| an hour of KO and loops, 2026-12-22 | 91a593fb | 193 in 57 min | 177 | none |
| session of 2026-12-23, 13:34 | acc80385 | 8 in 12 min | 4 | 4: a stream start twice, twice the quiet restart after the synth is released |
| after 14:21 and the replug | acc80385 | 19 in 17 min | 16 | 3: a stream start, the card opened again, the quiet restart |

- The 16 reads at 2.002 to 2.008 ms of the third log are 16.083, 28.729, 79.813, 95.896 or 108.5 to 124.6 s apart, the same figures again and again to the millisecond. That is the pattern of two periods meeting, here most likely the sound card's block clock against the USB bus's transfers. Wi-Fi, a page, SSH or an interrupt would not keep such a timetable. In the hour of 2026-12-22 they came 1 to 6 times in every minute.
- 2.00 ms is a whole number of USB transfers: a block that is ready just after a transfer waits for the next one. Nothing on the computer is late, so no priority and no interrupt setting makes it rarer.
- Against the recorded gap (115.2 frames, 1577 us between two writes, queue at 1) a distance of 2.008 ms needs 135.9 frames.
- The ones above 2.2 ms that are logged are aloop's own starts of the streams. One silent gap in ten minutes of play at 158 frames (archive#pi4-bench-2026-12-23) needs a distance of about 2.5 ms and is not explained; the log had room for one line in ten seconds. `round_trip_hold.late_blocks` counts them from now on.

<a id="pi4-short-session-2026-12-24"></a>
## The short session on 3712b077, netbooted Pi 4, 2026-12-24 (archive#pi4-short-session-2026-12-24)

Image 3712b077 (run 51439745553), 22:41 to 23:04 UTC on the 23rd, output limit 0.35, EP-40 on input 2.

| read | value |
| --- | --- |
| restart: sound back after the request, first audio block after the kernel | 35.4 s, 10.38 s |
| key to sound by the Scarlett, synth | 8.1 ms, 34 of 34 probes; ALSA 142.3 frames |
| depth over five starts of aloop, landed | 140.6, 138.9, 143.4, 145.5, 142.5 frames |
| card switched off for 3 s | sound 0.2 s after it is back, 1 xrun |
| `kill -9` with three loops | sound after 0.4 s, 3 of 3 loops play |
| input 2 at -6 against -12 dB | 2.15 times as loud |
| a sender whose link is lost | let go after 2.77 s, the loop heard after 3.5 s |
| the KO's first hit after the press | 37.6, 37.3, 44.0, 29.2 ms; on the grid from beat 1 |
| the KO's Start after the press as it is heard | 4.24, 14.08, 11.29, -0.98 ms |
| late blocks in 2 min over 1600 us: nothing on, page open, SSH, Wi-Fi on | 106, 3, 98, 4; none over 1900 us, no gap, no xrun |

The Start: the top of a first loop is counted from when the press is heard, about 3 ms after the clock thread learns of it. The follower took that top for an ordinary next pulse and kept two thirds of a pulse, 13 to 16 ms, between it and the last tick. `max_late_us` stayed still, because the late time was the planned one. In the model the latest of 48 places of the last tick went from 15.72 to 0.00 ms; in the virtual jam the Start leaves up to 773 samples sooner and the sound is the same to the last bit (ba6fa397).

The gap 15 s after the kill: the one fresh start in silence after a new aloop (142 capture frames skipped) landed at 105.8 frames, queue down to 1, and 39.6 frames of silent gap followed four seconds later. A thin start is now filled within a second (9bbbdf14).

A quiet minute, no loop, EP-40 stopped, Wi-Fi off, 1500 MHz, 50.6 C, from `/proc` over 60 s:

| thread | CPU, ms per s | wakes per s |
| --- | ---: | ---: |
| USB interrupt thread (xhci), core 2 | 91.7 | 3286 |
| aloop's audio thread, core 1 | 41.9 | 774 |
| USB-C interrupt threads (dwc2), core 0, 1033 interrupts a second | 8.1 | 2068 |
| softirq threads, cores 0 and 2 | 3.7 | 584 |
| everything else in aloop together | 9.8 | 241 |

`synth.probe_p999_us` reads 5421 on this board, so ADR-128 never renders inline here and the synth stays three blocks ahead.

<a id="pi4-ko-start-2026-12-24"></a>
## The KO's Start and thin starts on b8f5c45f, netbooted Pi 4, 2026-12-24 (archive#pi4-ko-start-2026-12-24)

Image b8f5c45f (run 51464289934), 00:33 to 00:43 UTC, base state before and after.

| read | 3712b077 | b8f5c45f |
| --- | --- | --- |
| Start against the press as it is heard, four restarts of aloop, ms | 4.24, 14.08, 11.29, -0.98 | -0.98, -0.59, -1.17, -1.15 |
| the KO's first hit after the press, ms | 37.6, 37.3, 44.0, 29.2 | 22.5, 32.9 (two takes lost audio at the recorder) |
| round trip 3 s after five starts of aloop, frames | | 134, 137.1, 86, 104, 134 |
| the same once landed, frames | 140.6, 138.9, 143.4, 145.5, 142.5 | 138.6, 140.1, 141.3, 147.5, 140.9 |
| silent gaps and xruns over the session | 1, 1 (the card switched off) | 0, 0 |
| sound back after `kill -9`, loops | 0.4 s, 3 of 3 | 0.36 s, 3 of 3 |

Two of the five starts landed thin, at 86 and 104 frames; both were filled and no gap followed. The round trip by sound was not measured: the recording computer was overloaded (load 45 to 60 on 16 cores) and lost audio.

The whole KO step again on the same image, 01:39 to 01:43 UTC, with a round played again when the recorder lost audio (b5bf7104): PASS, 4 of 4 takes, one of them played twice. Start -1.39, -1.20, -0.24 and -0.49 ms, first hit 22, 36.2, 26.6 and 29.1 ms after the press, on the grid from beat 1 in all four. The computer had its usual load; no quiet window was needed.

<a id="surge-press-cost-2026-12-24"></a>
## What a press costs the synth (archive#surge-press-cost-2026-12-24)

`surge_bench 8 64 48000 16 0 -1` on core 3 of the Pi 4, before the patch: the slowest block of the 50 ms after a press is 0.51 to 0.86 ms for one note and 2.3 to 3.5 ms for eight, warm or cold, against 0.10 to 0.29 ms for the held chord. The start-up probe of ADR-128 reads that press (5.4 ms with cold memory), so the synth never renders inline on this board.

Shares of an eight-note press, host, from a sampling run: the oscillator running one to two cycles whose sound is thrown away; 256 KiB of resampler memory cleared for every note; a second oscillator built and run for every note though it is muted; 16 engines started for the one that plays; five LFOs that nothing listens to. `twist-short-start.patch` leaves these out. Host, the old and the new build in turn, the lowest of six runs: one note costs 0.58 and eight notes 0.40 of what they did, summed over the 16 engines. For the six engines that run forward faster eight notes cost 0.21 to 0.34, for the others 0.30 to 0.82. The Pi (archive#synth-two-blocks-2026-12-24): one note 0.85 to 0.58 ms, eight notes 3.4 to 3.7 down to 1.74 ms, and the new build plays all eight voices where the old one had already dropped some.

The run forward is two octaves faster, with a quarter of the samples, for engines 0, 1, 2, 4, 13 and 14 only. Over 60 presses at each of four notes their level in the windows 2.7 to 200 ms after the press stays within 0.2 dB and 2.5 standard errors of the full run (engine 4 at 0.09 dB, 3.5 errors), and in the first 2.7 ms within 0.7 dB. Engines 6, 7, 8, 9 and 12 differ by 2 to 10 dB there and keep the full run, as do 3, 5, 10, 11 and 15.

<a id="pi4-c614657c-2026-12-24"></a>
## Image c614657c on the netbooted Pi 4, 2026-12-24 (archive#pi4-c614657c-2026-12-24)

05:13 to 05:53 UTC, output limit 0.35, EP-40 on input 2 at a quarter of its level.

| read | value |
| --- | --- |
| restart: sound back after the request, first audio block after the kernel | 33.8 s, 10.9 s |
| from a synth key to its sound, by the Scarlett | 6.46 ms, 34 of 34 probes; 8.1 on 3712b077 with the synth three blocks ahead |
| EP-40 at the press that ends a first loop, four takes | Start at -1.22, -1.32, -0.79, -0.55 ms; first hit after 27.7, 23.1, 35.2, 30.4 ms |
| EP-40 against the loop, eight loops under one volume effect each | 0.02 ms of drift over 593 s, 1168 of 1168 beats read, the furthest 2.1 ms from the middle |
| twenty loops under volume effects, every station part up, eight-note chords, ten minutes | 0 xruns, 0 late synth blocks, 0 silent gaps; the synth keeps 1.31 ms |
| the same | core 1 11 % (13 at worst), core 3 22 % (23), 51.6 C (53.6) |
| CLEAR ALL of those twenty loops | empties all; its sharpest bend is 0.9 dB below the sharpest of the 3 s before |

The EP-40 places its hits up to 3 ms apart from beat to beat, in a pattern that repeats after 23 beats: steps of about 2.67 ms, which would be blocks of 128 samples of its own. The loop's mark in the same recording returns within 0.19 ms. `ko-sync-analyze.py` therefore reads beat by beat; whole passes of eight beats were too unlike each other. Drifts of 4.38 and -1.5 ms planted into this recording read as 4.36 and -1.46.

The dearest patch beside all of it: aloop with the twenty loops, effects and stations as above and its own synth silent, `surge_bench 8 64 48000 16 <depth> -3 90 2 3 8 1` on the synth's core.

| blocks ahead | late in 937 chords | least time to spare, us |
| --- | --- | --- |
| 2 | 0, 0, 0 | 20, 215, 146 |
| 3 | 0 | 685 |

20 us is no room, although the reader waits 0.2 ms more. A sound with a block that keeps less than 0.3 of a block (0.4 ms) therefore gets its third block at the next silence, before anything is late, and another sound starts with two again. Ordinary sounds stay at two.

<a id="surge-voice-start-2026-12-24"></a>
## A press without a disk access and without clearing 65 KB (archive#surge-voice-start-2026-12-24)

Surge asked the file system for its settings file at every key press, because a file that is not there is never marked as read, and it cleared the comb filter's 65 KB in every new voice although no other filter reads them. `voice-start-memory.patch` leaves both out; the comb's memory is cleared when a comb filter is chosen. The sound is the same to the last bit over all eight filters, plain and with three parts up, also with the filter changed under sounding notes. Host, first block of an eight-note chord, summed over 16 engines: 4468 to 3762 us.

Pi 4, idle c614657c, old and new build in turn:

| read | before | after |
| --- | --- | --- |
| dearest chord, every part up, until its slowest block is done | 2.87, 2.61 ms | 2.40, 2.44 ms |
| slowest block of a press, plain engines, one note and eight | 0.46, 1.60 ms | 0.42, 1.50 ms |
| least time to spare, dearest chords in real time, two ahead, 937 a run, none late | 0.15 ms | 0.62, 0.42 ms |
| one ahead, eight-note chords on plain engines, late of 625 | 23, 0.35 ms over at worst | 0, 0.08 ms over at worst |

One block ahead is still refused: it lives off the 0.2 ms the reader waits.

<a id="pi4-clock-heat-2026-12-24"></a>
## What the pinned clock and the audio thread cost at rest, Pi 4, 2026-12-24 (archive#pi4-clock-heat-2026-12-24)

b8f5c45f with nobody playing and no loop, 03:56 to 04:21 UTC: twelve minutes with all four cores held at 600 MHz, then twelve at the usual 1500. The temperature settles at 48.2 C and at 50.6 C (50.6 before). No xrun and no silent gap in either; 277 of about a million blocks took over 1.6 ms and none over 1.9. The board has no meter, so watts stay unknown.

The audio thread over 60 s at 1500 MHz, from `/proc/<tid>/stat` and `schedstat`: 39.4 ms a second, 1.40 s of it in our own code and 0.97 s in the kernel, over 45021 wakes: 31 and 22 us a block.

<a id="synth-two-blocks-2026-12-24"></a>
## The synth two blocks ahead, Pi 4, 2026-12-24 (archive#synth-two-blocks-2026-12-24)

What an eight-note chord struck again 16 ms after its release needs until its slowest block is done, with every voice kept, `surge_bench 8 64 48000 16 0 -2` on core 3 of the idle Pi 4 (b8f5c45f running silent). Two blocks are 2.67 ms, three are 4.0.

| build | dearest plain engine, ms | every part turned up, ms |
| --- | --- | --- |
| `twist-short-start.patch` | 2.26 | 3.29 to 3.39 |
| and `twist-modal-and-strings.patch` | 1.79 | 2.72 to 2.87 |
| and `sine-plain-voice.patch` | 1.73 (engines 14 and 15; the last run printed only these) | 2.66 |

`twist-modal-and-strings.patch` runs three batches of four modes at once and leaves out strings nobody has struck; the largest difference is -94.7 dBFS peak, -123.3 dBFS RMS over seven engines, plain and with every part up. `sine-plain-voice.patch` runs a plain sine four samples at a time and is the same to the last bit.

The same chord in real time, `surge_bench 8 64 48000 16 <depth> -3 90 2 3`: the audio loop on core 2, the synth on core 3, every part up, by hand and by the sequencer in turn, 937 chords a run.

| build | runs | late blocks | least time to spare, ms | notes that waited a block |
| --- | --- | --- | --- | --- |
| three ahead | 2 | 0 | 0.94, 0.97 | 0 |
| two ahead, notes held back on a first estimate (60 s runs) | 2 | 1, 1 | | 146, 144 |
| and a block with sequenced notes ordered one block early | 3 | 0 | 0.04, 0.16, 0.18 | 219 to 230 |
| and the estimate counts a new voice's first block | 3 | 0 | 0.17, 0.27, 0.28 | 469 |

The reader waits up to 0.2 ms more before it calls a block late. With the shipped margin of half a block instead of 0.35 the dearest patch keeps 0.15 ms again (937 chords, none late): the block that carries the held-back notes is the tight one, and it is as tight for any margin. Eight-note chords on the 16 plain engines keep 1.32 ms (625 chords, none late).

One block ahead is refused. Notes that do not fit waited up to two blocks more there, and still 23 of 625 chords on plain engines and 410 of 937 on the dearest patch came late. Single notes on plain engines were never late (0.59 ms to spare), but 377 of 625 waited anyway. Not measured here: loops and effects on the other cores at the same time.

<a id="load-heat-three-builds-2026-12-24"></a>
## Load and heat of three builds on one day (archive#load-heat-three-builds-2026-12-24)

Pi 4, each build from its own full image, five minutes after its start, the `load-heat` step of that build's own tools: every part of BUILD and CLOUD, six synth voices, five minutes. No xrun, no late synth block and no shed voice in any of them.

| build | core 1 busy, %, median / 95th / worst | core 3 busy, % | temperature under load, C | at rest before, C |
| --- | --- | --- | --- | --- |
| c614657c | 9.0 / 10.9 / 11.0 | 17.8 / 19.0 / 20.0 | 51.1 / 51.6 / 52.1 | 50.1 |
| b8f5c45f | 9.0 / 10.9 / 12.0 | 17.0 / 19.0 / 20.0 | 51.1 / 52.1 / 52.6 | 50.1 |
| 112826b7 | 9.0 / 10.9 / 11.9 | 17.8 / 19.8 / 20.0 | 52.1 / 53.1 / 53.6 | 51.1 |

The last build ran 1 C warmer at rest too: these runs show no difference in load or heat between the three.

The dearest synth patch (`surge_bench 8 64 48000 16 <depth> -3 90 2 3 8 1 2`) on 112826b7 with 20 loops under volume effects and every station part up, 937 chords a run: none late and no xrun; least time to spare 0.33, 0.51 and 0.62 ms two blocks ahead, 1.35 ms three ahead. The same before `voice-start-memory.patch`: 0.02, 0.15, 0.22 and 0.68 ms.

## coded-kits-cost-2026-12-25

`sampler-bench coded 1500 <kit>` under callgrind on x86-64 (`g++ -O3`), instructions per 64-frame block, one 16-step pattern. The budget counted the first passed kit of the shelf; when DRY passed it became that kit and the count fell by half with the code unchanged. It now counts kit 13, as before, and the dearest beside it. Count again when a kit passes or changes.

| kit | instructions |
| --- | ---: |
| 7 DRY | 10,992 |
| 11 SWUNG | 19,661 |
| 12 TRIPLETS | 18,010 |
| 13 HALF TIME | 21,929 |
| 14 DUB FLOOR | 21,678 |
| 15 ONE DROP | 32,710 |
| 16 STEPPERS | 25,220 |
| 17 SMALL BOX | 24,644 |
| 18 WORN TAPE | 25,535 |
| 19 WARM CLUB | 30,271 |
| 20 SKIN | 31,147 |
| 21 WOOD BLOCK | 25,725 |
| 22 SPARSE | 30,604 |

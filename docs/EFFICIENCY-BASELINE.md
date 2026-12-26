# Efficiency baseline

The standard for every stage since 2026-12-22 (ADR-111): nothing audible at loud playback, with the measured difference stated. Earlier stages below were held to an exact match; where one reports "bit-identical" or "the same to the last bit", that is what it measured, not what the next change must reach.

## Instructions per 64-frame block on aarch64 (budget.yml)

`.github/workflows/budget.yml` counts every audio stage the device runs on an `ubuntu-24.04-arm` runner, inside the Alpine CI image, under `valgrind --tool=callgrind`. Each harness is compiled with the flags the `aloop` target compiles `src/dsp/audio_thread.cpp` with, read from CMake's `compile_commands.json` (profile flags left out), so the counts are the device's ARM instruction stream, not a host proxy, and a change to those flags shows up in them. They are instructions, not time.

`tools/efficiency/budget.json` holds each stage's budget. The job fails when a stage measures more than 1 % over what is allowed: its budget, times every `Budget: <stage> <+x %>` line in the commit messages since `budget.json` last changed. A stage name covers every row under it (`Budget: pre +3 %` covers `pre/idle` to `pre/controls`). A new stage, or a budgeted stage no longer measured, also fails. The job summary prints every delta, a ready `Budget:` line for each stage over, the self cost per block of its hottest functions, and a proposed budget for each stage more than 1 % under what is allowed. `budget-proposed.json` in the job's `budget` artifact is `budget.json` with those proposals, ready to commit.

Reproduce: run the workflow by hand with `artifact-run` set to a run that has the `surge-bench-aarch64-musl` artifact, or, inside the Alpine CI image with it unpacked under `<inputs>/surge`, `python3 tools/efficiency/budget.py count <inputs> <out>`, then `python3 tools/efficiency/budget.py check <out>/measured.tsv <summary.md> <proposed.json>`.

Seeded from run 51116155328 (main 5789d6df). Share is of the 1.3 M instructions a 1.4 GHz Cortex-A53 core has per block at an assumed 0.7 instructions per cycle (see stage 6 below).

| stage | workload | instructions per block | share of 1.3 M |
| --- | --- | ---: | ---: |
| `build/controls` | `BuildStation`, saw plus noise, every effect up | 35.1 k | 3 % |
| `build/idle`, `build/sound` | `BuildStation` at rest | 0.04 k | < 1 % |
| `cloud/controls` | `CloudStation`, saw plus noise, every dial up, 16 grains | 28.4 k | 2 % |
| `cloud/idle`, `cloud/sound` | `CloudStation` at rest: it keeps the last 2.7 s | 1.0 k | < 1 % |
| `cut/controls` | `SourceCut` held, and the post stage shaping what it takes out beside the main signal, every control changing | 17.1 k | 1 % |
| `cut/idle` | `SourceCut` at rest, and the post stage | 2.6 k | < 1 % |
| `loops/busy` | twenty loops with mutes, erases, re-records, tempo and speed changes | 79.3 k | 6 % |
| `loops/shaped` | twenty loops, all eight volume effects on each | 137.8 k | 11 % |
| `loops/shaping` | the same, all 160 amounts moving | 145.8 k | 11 % |
| `loops/shuffle` | twenty loops with shuffle | 67.4 k | 5 % |
| `loops/steady` | twenty loops playing | 63.2 k | 5 % |
| `loops/top` | twenty loops, all sent back to the top every eighth block | 71.2 k | 5 % |
| `post/controls` | `PostStage`, input, voices and every control changing | 9.0 k | < 1 % |
| `post/idle` | `PostStage`, silent input | 2.5 k | < 1 % |
| `post/sound` | `PostStage`, saw plus noise on the dry input, sine plus noise on the loop input | 2.5 k | < 1 % |
| `post/voices` | `PostStage`, that input and six gated voices | 2.5 k | < 1 % |
| `pre/controls` | `PreStage`, input, voices and every control changing | 451.2 k | 35 % |
| `pre/idle` | `PreStage`, silent input | 3.0 k | < 1 % |
| `pre/sound` | `PreStage`, saw plus noise on the dry input, sine plus noise on the loop input | 3.0 k | < 1 % |
| `pre/turning` | `PreStage`, that input and DUB's PITCH turning without a pause | 79.0 k | 6 % |
| `pre/voices` | `PreStage`, that input and six gated voices | 210.2 k | 16 % |
| `punch/controls` | `MixPunch`, the filter turned back, then low cut, sweep and tape stop held in turn | 4.0 k | < 1 % |
| `punch/idle` | `MixPunch` at rest | 0.06 k | < 1 % |
| `sampler/coded` | kit 13 HALF TIME played from its code, a 16-step pattern | 18.4 k | 1 % |
| `sampler/coded-dearest` | kit 15 ONE DROP, the dearest of the thirteen, the same pattern | 27.0 k | 2 % |
| `sampler/drums` | 25 drum clips, a 16-step pattern with hat choke | 1.2 k | < 1 % |
| `sampler/grains` | the granulator on the live input, 3-note chords every 0.5 s | 59.0 k | 5 % |
| `sampler/keys` | a chromatic clip, 8-note chords every 0.25 s | 49.0 k | 4 % |
| `space/controls` | `DubSpace`, delay, reverb, both throws, tone, warble and feedback up | 37.3 k | 3 % |
| `space/idle`, `space/sound` | `DubSpace` at rest: the delay keeps the last 1.4 s | 1.6 k | < 1 % |
| `surge/engine-00` | engine 0: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 193.9 k | 15 % |
| `surge/engine-01` | engine 1: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 166.7 k | 13 % |
| `surge/engine-02` | engine 2: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 181.5 k | 14 % |
| `surge/engine-03` | engine 3: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 188.4 k | 14 % |
| `surge/engine-04` | engine 4: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 209.9 k | 16 % |
| `surge/engine-05` | engine 5: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 185.1 k | 14 % |
| `surge/engine-06` | engine 6: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 215.7 k | 17 % |
| `surge/engine-07` | engine 7: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 140.5 k | 11 % |
| `surge/engine-08` | engine 8: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 181.6 k | 14 % |
| `surge/engine-09` | engine 9: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 172.8 k | 13 % |
| `surge/engine-10` | engine 10: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 206.3 k | 16 % |
| `surge/engine-11` | engine 11: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 239.5 k | 18 % |
| `surge/engine-12` | engine 12: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 253.6 k | 20 % |
| `surge/engine-13` | engine 13: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 154.2 k | 12 % |
| `surge/engine-14` | engine 14: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 190.1 k | 15 % |
| `surge/engine-15` | engine 15: 0.25 s silent, a four-note chord for 1.1 s, 1 s of release | 205.3 k | 16 % |
| `surge/patched` | engine 12 with width, motion, bite, sub, interval, both sends and every target up, the same notes | 498.4 k | 38 % |
| `swirl/controls` | `Swirl`, half phaser, half flanger | 2.5 k | < 1 % |
| `swirl/idle` | `Swirl` at rest | 0.04 k | < 1 % |

How each row is counted:

- `BuildStation`, `CloudStation`, `PreStage`, `Swirl`, `DubSpace`, `PostStage` and `MixPunch` (`src/dsp/build_station.h`, `cloud_station.h`, `pre_stage.h`, `swirl.h`, `dub_space.h`, `post_stage.h`, `mix_punch.h`): `tools/efficiency/stages-bench.cpp` chains them per block as `audio_thread.cpp` does (CLOUD on the dry input, the pre stage, the delay and reverb, the post stage fed from the pre stage's outputs, beat gate phases every block), 750 blocks, each stage collected between callgrind client requests around its own call. The output column holds a hash of every output sample of all three. The pre stage holds the pitch tracker, the SOLAD shifter, the formant shifter and the voices.
- Cut: the `cut` rows hold the whole post stage, because a held cut makes it shape a second signal. What the cut itself costs is the row minus the `post` row with the same workload: 0.06 k at rest, 8.1 k held.
- Loop engine: `tools/efficiency/loops-bench.cpp` with twenty loops; the count of 3000 blocks minus the count of 1000, so start-up and the first recordings fall out. The output column is the bench's hash of every output sample, solo and meter.
- Sampler: `tools/efficiency/sampler-bench.cpp`, 1500 blocks after 200 warm-up blocks, collected between client requests around `Sampler::renderInto`.
- Surge: the shipped `surge_bench 4 64 48000 16 0`, split into one callgrind dump per engine at the bench's `chooseEngine` (it must return by itself: callgrind counts a function that ends in a jump as still running, and dumps only once), 1762 blocks each, without the bench's own functions; the engine switch and the note events stay in. `tools/efficiency/stepped-clock.c` is preloaded and advances the clock by 1 us per read: under valgrind every block looks 50 times too slow, and without it the synth's load governor sheds voices (the first runs counted 91 to 120 k per block where four voices cost 141 to 254 k).

Run to run: three runs of the same commit and inputs on three runners (two in run 51116155328, one in run 51124137894) give the same count for every row of the stages and the sampler; the loop rows, counted as the difference of two runs, agree within 2.5 ppm, and Surge within 3.4 ppm, except three engines of one run at up to 14.2 ppm, about two instructions per block.

Red check: the same commit with `-fno-tree-vectorize` added to the aloop flags in `src/CMakeLists.txt` measures loops +54 to +72 %, sampler drums +77 %, grains +7.7 %, pre controls +21.8 %, pre voices +3.2 %, and the job fails on eight stages.

Not in the table: the whole binary's audio thread over the seeded virtual KO jam, added once `tools/ko-sync` runs a jam with `KO_VIRTUAL=1` on main; and the device's `core_busy` and xruns on a Pi, which wait for hardware time.

## Stage 1, x86 host

The first baseline counted whole runs on the x86 host with callgrind, setup and bench code included. Its rows (pitch tracker, SOLAD shifter, loop engine with two loopers, granulator) are replaced by the aarch64 rows above, where the tracker and the shifter are inside the pre stage. What it found about harness cost, and the state of stages 2 to 4, stays below.

## Correction (stage 2 start): harness cost removed from the loop-engine row

Profiling the stage 1 workloads showed that much of each row was bench code, not the product stage:

- Loop engine: parity.cpp called `std::getenv("PARITY_TRACE")` on every sample of its comparison loop. That is 611 M of the 3,077,762,988 instructions (getenv alone was 20% of the run). The check now runs only when a difference exceeds the threshold, which leaves the output unchanged. The parity run still prints `loop engine parity: PASS`. After the change the same workload counts 2,126,728,577 instructions (-30.9%).
- Shifter: the bench's `harmonicNoiseDb` analysis is 25.9% of the run, and the legacy engine is 15.3%. Neither is product code.
- Pitch tracker: the bench's `main` includes its own analysis and the legacy tracker (`detectPitchStep`, 21%).

Production-only breakdown from callgrind self cost (per callgrind_annotate on the same workloads):

| stage | production function | instructions | per audio second |
| --- | --- | ---: | ---: |
| loop engine | `LoopEngine::runLooper` + `PoolTrack::read4` + `LoopEngine::compute` | 333 M + 41 M + 21 M = 395 M | 23.7 M (16.7 s) |
| SOLAD shifter, new engine | `SnacFft::autocorr` 11.88 G, `EngineSoladSnac::processBlock` 4.55 G, `SnacPeriodTracker::analyze` 1.65 G, `triggerSpliceByPeriod` 0.88 G | about 18.96 G | about 45 M (420 s of audio) |

Ranking by production cost per audio second: shifter (about 45 M), then loop engine (about 24 M). The pitch tracker's production cost was not separated from its bench in this profile, so it stays unranked until it is.

The shifter's FFT (`SnacFft::autocorr`) is already a real transform with precomputed twiddles, so stage 2 has no simple bit-exact change there. The remaining shifter cost is the per-sample sinc read and the splice logic in `processBlock`, where a cheaper read changes the output and needs the corpus gate with a stated tolerance.


## Status of stages 2 to 4 (2026-12-12)

- Stage 2 (math): landed the bit-exact loop-engine hoists (6cd7861d, 2,126,728,577 to 2,094,957,915 instructions, -1.5%; engine output bit-identical). No other bit-exact change was found: the SOLAD FFT already uses precomputed twiddles and real-data packing, and the sinc read is already a 4-wide SIMD dot product. A cheaper sinc read changes output, and no variant stayed inside the -80 dBFS null residual, so none landed.
- Stage 3 (structure): not started. The loop engine's audio path has no allocation to remove (its buffers are pre-sized); a struct-of-arrays change would alter the runLooper state layout, which the parity check covers but which has not been measured as a gain.
- Stage 4 (logic): not started. Silent-voice early exits in the tracker are already present (the detect path returns early below the absolute and relative gates).
- Stage 5: deferred to hardware time.


## Stages 3 and 4: evidence that nothing is left in scope (2026-12-12)

- Stage 3, allocation on the real-time path: `src/dsp/loop_engine.cpp` has no `new`, `std::vector`, `push_back` or string work on its per-block path (grep, same file set). The sample pool allocates in `samplePoolConfigure`, before audio starts. The only string work in `sample_pool.cpp` is `samplePoolDefaultBytes`, which reads `/proc/meminfo` once at start-up. No allocation is left to remove from the loop engine's audio path.
- Stage 4, logic: `LoopEngine::compute` already skips idle loopers through `dormant(L)`. A dormant looper updates its level and state fields and does no per-sample work, and it zeroes its solo buffer only when that buffer is not already silent. The SOLAD tracker returns early below its absolute and relative gates in `detect()`, before the FFT.
- Both stages are therefore already in place in the code. Any further gain would change output, which the -80 dBFS and 1-cent gate did not permit for the shifter, so no change was made.


## Stage 6: a Pi 3 class budget (2026-12-22)

One 1.4 GHz Cortex-A53 core has 1.87 M cycles per 64-sample block (1.333 ms). At an assumed 0.7 instructions per cycle that is about 1.3 M instructions; the ratio is an estimate until `core_busy` is read on a Pi. The counts per block are in the aarch64 table at the top.

The loop rows were read with two loops before, which hid the largest cost of a full jam: 18 % of a core for twenty loops. A block in which a loop only plays (no arm, finish, erase, fade, varispeed, wrap or seam in it) now takes one check instead of the same branches and three divisions per sample. On the host that took twenty playing loops from 234.6 k to 78.6 k instructions per block, with shuffle from 235.8 k to 80.4 k, and the busy scene from 221.3 k to 110.1 k; the bench's hash of every output sample, solo and meter is the same before and after. In the same stage the Faust pre and post stages together went from 121.6 k to 105.9 k host instructions per block idle and from 172.4 k to 157.2 k with noise input.

The synth has its own core and was read on a Pi 3B: 43 to 47 % of that core with an 8-note chord held (archive#pi3-surge-efficiency-2026-12-04).

Share of the whole audio thread, sampled in the real process with one loop playing and no APC traffic (`KO_PROFILE`, before this change; libc and libm names are approximate and the shim's own cost is included): Faust pre stage 24.5 %, `worker()` itself 17.9 %, shared pitch tracker and shifter entry 9.5 %, Faust post stage 3.8 %, loop engine 3.8 %. No single line is above 3 %.

Control threads, share of one host core, before and now: MIDI clock 1.10 to 0.20 %, MIDI input 1.13 to 0.20 % quiet and 3.87 to 2.43 % at 1000 messages a second (ADR-091, ADR-092).

Memory that `mlockall` pins, besides the sample pool:

| what | before | now | how it was read |
| --- | ---: | ---: | --- |
| waveshaper and sinc tables in the binary's `.bss` | 17.0 MB | 2.9 MB | `size` on the shipped aarch64 binaries before and after c7f44b3a |
| audio thread stack | 16 MB | 1 MB | the deepest thread of five long jams touched 44 KB; no shipped ARM function has a 4 KB frame |
| synth note arena (8 MB on the Orange Pi already) | 16 MB | 8 MB | CI's ARM bench holds 8 voices on every engine in 4 MB and fails on one fallback |
| aloop's own heap | 1.6 MB | 1.6 MB | massif, no synth in that build |

Overlay: fifteen files, the aloop binary among them, were packed twice, the second time only for the executable bit. `image/pack-apkovl.sh` packs each file once: 9.15 to 5.41 MB to fetch and 23.8 to 14.5 MB to unpack at every boot, with the same tree and the same executable files. Both validators now fail on a file packed twice.

Boot: aloop no longer waits for DHCP or sshd's host key (ADR-095). Without a DHCP server that was about 18 s.

Audio thread of a real 200 s jam that fills up to 19 loops (`KO_PROFILE`, share of its CPU time): the loop engine went from 20.5 % to 10.2 % with the steady path. What is left: Faust pre stage 18.9 %, pitch tracker `tick` 10.3 % and `autocorr` 10.2 %, `worker()` 9.8 %.

Pitch tracker, `tick` and `autocorr` together (they were 20.5 % of that thread): 453.8 M to 264.3 M host instructions over the same 14 s of music, 42 % less. The running sums of up to 33 lags are brought up to date once per 64 samples, which is when they are read; the FFT runs its passes in pairs; and the spectrum loops are vectors. Period, continuity, confidence and validity are the same to the last bit over 263 s (35 corpus files, noise and a 40 Hz to 2.5 kHz sweep), and the tracker and shifter gates pass.

Left alone, with the reason:

- Image services: the only loop is `autoap`, five or six short processes every 15 s (60 s on the Orange Pi). sshd, dnsmasq and hostapd sleep on their sockets.

Open: the ratio of 0.7 instructions per cycle and the boot order still need one reading on a board.

## Stage 6, the synth on a device without a core for it (2026-12-22)

One held voice of the default patch costs 169.3 k ARM instructions per 64-sample block (`surge_bench` of 048abf74 under `qemu-aarch64`): reverb 35.4 k, ladder filter 20.5 k, the engine's `process()` 19.1 k, the oscillator 18.2 k, delay 13.2 k (gated off 12 s after SPACE drops to half or below), the oscillator's resampler 12.7 k.

Three of these did work whose result is thrown away or known in advance. `tools/surge/patches` removes it:

| patch | what it does | host time, before and now |
| --- | --- | ---: |
| `reverb2-by-block` | every delay line of the reverb is longer than a block, so its loop runs line by line over whole blocks instead of sample by sample | 2.08 to 1.07 us per 32 samples |
| `lanczos-two-kernels` | the oscillator goes from 48 to 96 kHz, a step of exactly one half, so two filter kernels serve the whole block instead of one computed per sample | 703 to 166 ns per 64 samples and voice |
| `halfband-kept-half` | the 96 to 48 kHz filter no longer computes the half of its output that it drops | 578 to 253 ns per 64 samples |

The output is the same to the last bit: 70 s of all sixteen engines with four voices and every dial swept have one SHA-256 before and after (`surge_bench 4 64 48000 16 0 0 <file>` writes the render). Four voices cost 9 to 19 % less on the host, by engine.

ARM instructions for one held voice of the default patch, 64-sample block, before (048abf74) and with the four patches (80a82b01):

| part | before | now |
| --- | ---: | ---: |
| reverb | 35.4 k | 14.0 k |
| engine `process()` with the halfband filters | 19.1 k | 14.1 k |
| oscillator resampler | 12.7 k | 7.2 k |
| ladder filter | 20.5 k | 20.5 k |
| oscillator | 18.2 k | 18.2 k |
| whole synth | 169.3 k | 137.2 k |

Averaged over the sixteen engines on the host, 64-sample block: one voice 28.9 to 24.0 us, four 59.0 to 47.8 us, eight 82.0 to 64.0 us.

A fourth patch, `twist-longer-chunks`, renders engines 1 to 5, 7, 8 and 13 in chunks of 8 samples instead of 4 (the voice was written for 12). That is not bit-identical. Over six random seeds the level of those engines moves by at most 0.10 dB, and the largest change in any third-octave band is 0.65 dB (engine 8, 159 Hz). Additive goes from 71.7 to 55.9 us and swarm from 69.8 to 52.1 us per block with four voices; they were the two dearest engines, so the worst engine goes from 70 to 59 us. The other engines stay at 4: the default one gained 3.7 dB at 8 kHz, and engines 10 and 12 moved by 2 to 3 dB in one band.

## What still costs latency, battery or heat on the Pi 4 (2026-12-24)

Measured on the netbooted Pi 4 with 3712b077 and b8f5c45f: a quiet minute, no loop, Wi-Fi off, 1500 MHz, 50.6 C (archive#pi4-short-session-2026-12-24, archive#surge-press-cost-2026-12-24). "ms a second" is CPU time on one core. Watts are unknown: the board has no meter.

| rank | what | costs | what can be done |
| --- | --- | --- | --- |
| 1 | A synth key sounds two blocks later than it would without looking ahead, three on a Pi 3 | 2.7 of the 6.5 ms from key to sound; 4.0 of 8.1 before | The press is the slow block. Four patches take the dearest eight-note chord from over 3.4 to 2.4 ms on the Pi (archive#synth-two-blocks-2026-12-24, archive#surge-voice-start-2026-12-24); a note that would not fit waits one block and then sounds when it did before. A sound that keeps under 0.4 ms to spare takes three; the dearest patch keeps 0.42. One block ahead is 0.08 ms short for eight notes on plain engines, so it needs a press about 0.5 ms cheaper |
| 2 | The USB interrupt thread | 91.7 ms a second, 3286 wakes, 9 % of core 2: more than all of aloop | The AIR 192 sends its sound in 125 us packets; four to a transfer in, six out, one for the pace. Longer transfers cost latency, so this stays unless the pace transfer can ride with the others |
| 3 | The audio thread with nothing playing | 39.4 ms a second, 4 % of core 1 | 750 blocks a second: 31 us each in our own code, 22 us in the kernel for two waits and two copies (archive#pi4-clock-heat-2026-12-24) |
| 4 | The clock pinned at 1500 MHz | 2.4 C at rest: 50.6 against 48.2 at 600 MHz (archive#pi4-clock-heat-2026-12-24) | About a tenth of the warmth above the room. A jump to full clock on the first sound could cost a late block, so it is not worth it while the ones above are open |
| 5 | The USB-C port into a computer | 8.1 ms a second, 1033 interrupts, on core 0 | Only while a computer is connected; nothing on a power bank |
| 6 | A browser page open | 5.7 ms a second, 93 wakes | Only while a page is visible |
| 7 | Eight held synth notes | 0.10 to 0.29 ms of each 1.33 ms block on core 3 | `surge/patched` 498 k instructions a block is the dearest stage |
| 8 | Six pitched voices | `pre/voices` 210 k, with every control moving 451 k instructions a block | The next stage after the synth |

Not on the list, because they are not ours to shorten: the EP-40 answers a Start 24 ms late, and a first loop's end is not known before it is pressed.

For the next session on the Pi, in one step of about five minutes: `surge_bench 8 64 48000 16 0 -1` on core 3 with the new build; `synth.probe_p999_us` after a start; the round trip by sound while the recording computer is quiet; ten seconds of `perf`-free `/proc/<tid>/schedstat` with the audio thread's kernel and user time apart, for rank 3.

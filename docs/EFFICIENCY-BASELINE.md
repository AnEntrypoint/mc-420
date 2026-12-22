# Efficiency baseline (stage 1)

The standard for every stage since 2026-12-22 (ADR-111): nothing audible at loud playback, with the measured difference stated. Earlier stages below were held to an exact match; where one reports "bit-identical" or "the same to the last bit", that is what it measured, not what the next change must reach.

Measured on the host (x86_64, 16 cores) with callgrind instruction counts (`valgrind --tool=callgrind`, the `I refs` total). Reproduce with:

```
VALGRIND=valgrind FAUST=faust sh tools/efficiency/measure-stages.sh
```

The script builds each stage the way CI does, runs it under callgrind and prints `stage<TAB>instructions<TAB>audio_seconds`. Its outputs go under `build/efficiency`. Host instruction counts are the portable proxy for the Pi until the device witness (core_busy and xruns) runs, which is deferred to hardware time.

## Table

| stage | workload | instructions | audio seconds | instructions per audio second |
| --- | --- | ---: | ---: | ---: |
| pitch tracker (`snacPeriodTracker.h` via `bench`) | `piano_mid_C4`, normalised, one file | 1,156,037,397 | 8.000 | 144.5 M |
| SOLAD shifter (`soladSnacOctaver.h` via `shift`) | 84 renders of 2.5 s through both engines, plus the bench's analysis | 38,814,023,595 | 420 (84 x 2.5 s, both engines) | 92.4 M per engine-second, about 184.8 M counting both engines |
| loop engine and sample pool (`loop_engine.cpp` via `parity`) | the loop.dsp parity run, 800,000 samples, two loopers | 3,077,762,988 | 16.667 | 184.7 M |
| granulator (`Sampler` via `render_playability`) | the fixed playability cases | 215,625,307 | not reported by the harness | not computed |

## Ranking by share of the block budget

1. Loop engine and sample pool, 184.7 M per audio second, measured over 16.7 s of two loopers.
2. SOLAD shifter, about 184.8 M per audio second across both engines (92.4 M per engine), including the bench's analysis, so its engine share is an upper bound.
3. Pitch tracker, 144.5 M per audio second on one 8 s file.
4. Granulator, 0.22 G instructions for its fixed case set. Its audio duration is not reported by the harness, so it is not ranked per second.

## Stages not in the table

- Faust home effects chain (`effects_runtime.dsp` and the home FX bundles): no fixed-input renderer for the chain exists in this repo, so it has no cost row. Open: a renderer is needed before it can be ranked.
- Surge synth (`surge_synth.cpp` and `tools/surge-bench`): needs `tools/surge/fetch-surge.sh`, a git fetch of the Surge tree and its submodules, plus a Surge build. Not fetched on this host, so no row. Open.
- Device core_busy and xruns on the Pi rig: deferred to hardware time and does not block done.

## Method notes

- callgrind reports the total instructions of each run, including process setup, so the tracker and shifter rows include their file reads and trace writes.
- The shifter's per-engine split is approximate: the bench runs the legacy and new engines and the analysis in one process, and the callgrind total does not separate them.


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

One 1.4 GHz Cortex-A53 core has 1.87 M cycles per 64-sample block (1.333 ms). At an assumed 0.7 instructions per cycle that is about 1.3 M instructions; the ratio is an estimate until `core_busy` is read on a Pi. Host counts per block:

| stage | before | now | share of 1.3 M |
| --- | ---: | ---: | ---: |
| Faust home stage, pre and post, idle | 121.6 k | 105.9 k | 8 % |
| Faust home stage, pre and post, noise input | 172.4 k | 157.2 k | 12 % |
| loop engine, all twenty loops playing | 234.6 k | 78.6 k | 6 % |
| loop engine, twenty loops with shuffle | 235.8 k | 80.4 k | 6 % |
| loop engine, twenty loops, mutes, erases, re-records, tempo and speed changes | 221.3 k | 110.1 k | 8 % |
| pitch shifter, one engine | about 60 k | about 60 k | 5 % |
| `guitar_lofi_fx.lv2`, idle / noise / all ten effects on | 26.7 k / 34.1 k / 35.5 k | unchanged | 2 to 3 % |
| `delayverb.lv2`, one instance, idle / both effects on (two instances run, and only while it is engaged) | 14.6 k / 14.6 k | unchanged | 1 % each |

The loop rows were read with two loops before, which hid the largest cost of a full jam: 18 % of a core for twenty loops. A block in which a loop only plays (no arm, finish, erase, fade, varispeed, wrap or seam in it) now takes one check instead of the same branches and three divisions per sample. `tools/efficiency/loops-bench.sh` prints the counts and a hash of every output sample, solo and meter; all three hashes are the same before and after.

The LV2 rows are ARM instructions of the shipped CI bundles, not host counts: `tools/efficiency/arm/count.sh` traces them under `qemu-aarch64` with `lv2-run.c` as the host. They are 1 to 3 % each, so no change to them is worth its risk. The synth has its own core and was read on a Pi 3B: 43 to 47 % of that core with an 8-note chord held (archive#pi3-surge-efficiency-2026-12-04).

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

- Skipping `guitar_lofi_fx.lv2` while every effect is off: its output then equals its input except for 24-bit rounding, so 26.7 k instructions could go. The budget is set by the worst case, 35.5 k with all ten effects on, which stays. Waking it again after a pause would replay up to 8 ms of old delay memory or leave a gap of that length.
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

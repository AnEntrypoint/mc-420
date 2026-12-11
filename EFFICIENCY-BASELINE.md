# Efficiency baseline (stage 1)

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

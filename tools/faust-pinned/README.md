# Pinned Faust compile recipe

Single source of the compile flags for every Faust-to-LV2 build in this repo. `bundles.json` lists the bundles (class, source, Faust mode, shipped or not, runner) and `build-bundle.sh` builds one of them (`generate` runs Faust, `compile` the C++, `all` both); the `lv2` and `lv2-dev` jobs of `.github/workflows/pipeline.yml` generate in the ubuntu CI image (apt faust 2.70.3, the only Faust codegen CI uses) and compile in the alpine image on `ubuntu-24.04-arm` (aarch64, `-mcpu=cortex-a53`) and `ubuntu-24.04` (`home-fx-lv2-x64`, `-march=x86-64-v2`).

## Flags

- Faust step: `faust` mode `-vec -fun -dfs -vs 32 -nvi -ct 0`; `faust-scalar` mode (delayverb) `-scal -mcd 0 -nvi -ct 0`
- C++ step: `-std=c++11 -fvisibility=hidden -O3 -fPIC`
- Not used, on purpose: `-mapp` (aarch64 SIGSEGV), `-Ofast`, `-march=native`, fast-math, `-mem`, `-vs 16`, `-omp`, `-sch`.

## Exact command (pitchtracker example)

```
FAUSTLIB=$(dirname "$(ls -f /usr/share/faust/lv2ui.cpp /usr/local/share/faust/lv2ui.cpp | tail -1)")
sh tools/faust-pinned/compile.sh faust -i -a "$FAUSTLIB/lv2.cpp" -cn pitchtracker -o pitchtracker.cpp effects/pitchtracker-src/pitchtracker_ac.dsp
sh tools/faust-pinned/compile.sh cxx -shared -DDLLEXT='".so"' -DPLUGIN_URI='"https://faustlv2.bitbucket.io/pitchtracker"' -DFAUST_META=1 -DFAUST_MIDICC=1 -DFAUST_MTS=1 -DFAUST_UI=0 -DVOICE_CTRLS=1 -DNVOICES=-1 -I. pitchtracker.cpp -o pitchtracker.so
```

`build-bundle.sh` holds the full CPPFLAGS, the per-architecture CPU flag, the meta binary that writes the .ttl, the manifest and the checks (target machine, exported `lv2_descriptor`, a described plugin).

## Local measurement shim (noalarm)

`tools/faust-pinned/noalarm.c` stubs `alarm()` so Faust's 120 s SIGALRM watchdog cannot abort a long codegen (exit 142 on `pitchtracker_ac.dsp`). Build and use it for local measurement only:

```
cc -shared -fPIC -o noalarm.so tools/faust-pinned/noalarm.c
LD_PRELOAD=$PWD/noalarm.so sh tools/faust-pinned/compile.sh faust -i -a "$FAUSTLIB/lv2.cpp" -cn pitchtracker -o pitchtracker.cpp effects/pitchtracker-src/pitchtracker_ac.dsp
```

The shim is for local measurement only. CI builds the real .lv2 without it, and a bundle produced with the shim is not a release artifact.

The witness record `docs/witness/pitch-2093-raw/tools/compile.sh` loads `../noalarm.so` built from this source.

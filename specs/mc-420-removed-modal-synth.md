# Removed: the modal-resonator synth (owner request 2026-11-28)

Every path deleted or edited by that removal, from `git diff --cached` at the S2 commit. Every removal is recoverable from git history before this commit.

## Deleted paths (11)

- .github/workflows/faust-codegen-probe.yml
- docs/witness/resonode-before.js
- effects/home/faust/resonode_synth.dsp
- test/resonode-sweetspot/.gitignore
- test/resonode-sweetspot/harness.py
- test/resonode-sweetspot/select_patches.py
- test/resonode-sweetspot/sweep.py
- test/resonode-sweetspot/verify_musical_controls.py
- tools/resonode-lab/gen.sh
- tools/resonode-lab/render.cpp
- tools/resonode-lab/run.sh

## Edited paths (44)

- M .github/workflows/README.md
- M .github/workflows/build-image.yml
- M .github/workflows/build-lv2.yml
- M AGENTS.md
- M README.md
- M config/aloop.conf
- M docs/ARCHITECTURE.md
- M docs/COMMAND-SURFACE.md
- M docs/CONTROLS.md
- M docs/DECISIONS.md
- M docs/MIGRATION-MAP.md
- M docs/PLAN.md
- M docs/demo/faust-engine.js
- M docs/demo/faust/control-processor.js
- M docs/demo/index.html
- M docs/manual.html
- M docs/measurements-archive.md
- M docs/plans.md
- M docs/witness/loopback-witness.js
- M dsp/aloop.dsp
- M dsp/aloop_pre.dsp
- M dsp/effects_runtime.dsp
- M dsp/effects_runtime_post.dsp
- M dsp/effects_runtime_pre.dsp
- M image/lib-boot-tree.sh
- M image/serve-netboot-win.js
- M image/validate-image.sh
- M image/validate-netboot.sh
- M src/control/apc_grid.cpp
- M src/control/apc_grid.h
- M src/control/apc_leds.h
- M src/control/midi.cpp
- M src/control/telemetry.cpp
- M src/dsp/audio_thread.cpp
- M src/dsp/audio_thread.h
- M src/main.cpp
- M tools/chain-render/aloop_pre_bypass.dsp
- M tools/chain-render/aloop_pre_clean.dsp
- M tools/faust-pinned/README.md
- M tools/host-build/build-device.sh
- M tools/loop-quantization-sim/clear-reset-defaults.js
- M tools/loop-quantization-sim/world.js
- M tools/netboot/check-refresh-pinning.cjs
- M tools/netboot/refresh-apkovl.sh

## Removed text inside edited files

- docs/DECISIONS.md: ADR-016, ADR-018, ADR-022, ADR-024, ADR-025 and the first ADR-026 deleted; ADR-023 and ADR-028 reworded; ADR-038 added.
- docs/measurements-archive.md: sections Per-partial decay and impact, collisionDrive normalisation and Waveguide Object stage deleted.
- AGENTS.md: the synth rules and their archive anchors deleted; the Faust codegen cliff rule and the LV2 host rule reworded.
- docs/plans.md: ranked row 9 (the synth envelope-follow row) deleted and later ranks renumbered; the open row .gm/prd/resonode-m1-envelope-follow-target-0-30.yml is removed from the gm row store.
- dsp/*.dsp: the 23rd engine input (the synth output) and the engage crossfade removed; the pre-chain is pitchStage(dry)*dryGate + dryWet.
- src: zones, voice allocator, patch tables, knob handlers, telemetry fields stage_peak.resonode and flags.resonode_engaged, config key resonode_dir removed; onLofiFxPress loses its AudioThread argument.

# Pi lane

The Pi lane measures each build the netboot server serves on the Pi it boots, and posts the result as a commit status `pi-lane/<board>` on AnEntrypoint/mc-420. It runs on the netboot host beside the server and costs no Actions minutes.

## What a run does

1. `watch` polls the served root every `pollSeconds`. A served build is named by, in order:
   - `.netboot-update-sha` (`.built` when pinned), written by `image/serve-netboot-win.js`;
   - `aloop.served` (`{"commit":"<sha>"}`) in the served root or beside it;
   - `opt/aloop/aloop.build` inside the served `aloop.apkovl.tar.gz`;
   - `once --sha=<commit>`, given by hand.

   A build that nothing names is reported once and never measured.
2. The build must stay served for `settleSeconds`. A build that is replaced sooner is never measured, so only the newest commit of a burst is measured. For the sha-file server, which follows green main, a build is also skipped when a newer green run on main exists.
3. The lane takes the Pi lock (below). While anyone else holds it, the run is deferred.
4. The lane waits for the Pi to run the served build. It knows the build is running when telemetry `build` names the commit, or when the ssh sha256 of `/opt/aloop/aloop` matches the binary inside the served apkovl.
   - If the Pi runs another binary for `rebootAfterSeconds` and is idle, the lane sends `REBOOT:<token>` once.
   - If the Pi answers neither ssh nor telemetry, the run is deferred.
   - If the Pi runs the served binary but aloop never answers telemetry, the status is `failure`.
5. The Pi must be idle for `idleSeconds`: no MIDI events and no loop with content. Otherwise the run is deferred.
6. The helpers are installed to `/tmp/pi-lane` by sftp. They come from `helpersDir`, or from the `pi-lane-helpers` artifact of the served commit's green run or of the newest green run on main.
7. These run together for `minutes`:
   - `power-sampler --json`, every second: temperature, ARM clock, core voltage, `get_throttled`, and on a Pi 5 the EXT5V supply voltage from `pmic_read_adc`.
   - `pmu-blocks` on the audio thread (`home_fx` core) and on the Surge worker (`user_fx` core): p50/p99/max cycles, instructions and L2 refills per 64-frame block, plus blocks and cycles per second, read through `perf_event_open` from outside aloop.
   - `tools/efficiency/pi-jam.js` with the fixed `seed`.

   The lane reads no watts: there is no inline power meter.
8. Every 5 s the lane compares the MIDI events counted by telemetry with the messages the jam injected. If someone plays the Pi, a performance preempts the lane, or a new build is served, the jam stops, held notes are released, and the status is `error`. A run that a player or preemption stopped is repeated later, at most `maxRetries` times.
9. If configured, a Scarlett probe reads the round trip on channel 1 (`tools/audio/scarlett-session.cjs` then `scarlett-analyze.py`). Otherwise the round trip is ALSA's `alsa_roundtrip_samples` p50 from telemetry.
10. The governor is restored. The status is:
    - `failure` on xruns above `thresholds.xruns`, a current throttle or under-voltage bit (`get_throttled` & 0xf), aloop restarting mid-run, or aloop never answering telemetry;
    - `error` when the run could not finish;
    - `success` otherwise.

    The description reads `18.2k cyc/blk p99, 1800 MHz, 0.88 V core, 52.0 C max, 0 xruns, rt 320 fr alsa p50`. Anything the board cannot give reads `NOT_MEASURED`, for example `MHz NOT_MEASURED`.
11. Every run is saved to `<work>/runs/<sha12>-<time>/result.json` with `telemetry.jsonl`. `history.jsonl` and `state.json` sit beside `runs/`. `--print` adds the governor, mean ARM MHz, mean core voltage, minimum EXT5V, maximum temperature, and the audio thread's blocks per second, cycles per second, and per-block cycles, instructions and L2 refills.

## Governor red check

`kernel/rt-tune.sh` pins the governor to `performance` at boot. `once --print --governor=powersave` must read a lower `arm_mhz_mean` than a default `once --print` run, and fewer `audio_cycles_per_s` at the same `audio_blocks_per_s`.

## The Pi lock

`.gm/locks/mc-420-pi.lock` (`node tools/pi-lane/lock.js`) holds `{holder, pid, host, since, until}`. The file is created with O_EXCL, so only one holder can take it.

- A lock is stale once `until` has passed, or once its pid is dead on the same host.
- A live performance takes it before playing: `node tools/pi-lane/lock.js take performance 240`. It releases it afterwards: `node tools/pi-lane/lock.js release performance`.
- `node tools/pi-lane/lock.js preempt performance 240` writes `mc-420-pi.lock.preempt`. A running lane stops within 5 s, restores the Pi and hands over the lock.

## Config

`<work>/config.json` (default `.gm/pi-lane/config.json`, or `--config=`) overrides the defaults in `lane.js`. `lane.example.json` shows the usual keys.

The GitHub token comes from `PI_LANE_TOKEN`, `GITHUB_TOKEN` or `ALOOP_GITHUB_TOKEN`, or from `tokenFile`, which must be mode 600. The token is never taken from argv. The ssh password comes from `ALOOP_PI_PASSWORD_FILE`, which must also be mode 600; when the device refuses it, mc420 is tried, the password every device comes with. The device's remote token comes from `rebootTokenFile`, else `PI_TOKEN`, else over ssh from the device itself, which makes its own; `node tools/pi-lane/device-token.js --host=<ip> -- <command>` runs any other tool with it as `PI_TOKEN`.

## Commands

| command | what it does |
|---|---|
| `node tools/pi-lane/lane.js dry-run` | runs every scenario against a fake Pi, a fake GitHub and, when `npm ci` has run, a fake ssh server; ends with `PI_LANE_DRY_RUN PASS` |
| `tools/pi-lane/check-helpers.sh <scratch>` | builds both helpers for the host, checks the EXT5V reading against `fixtures/pi5-pmic-read-adc.txt`, and checks `pmu-blocks` on a synthetic block thread when root or passwordless sudo is available |
| `tools/pi-lane/build-helpers.sh <out>` | builds static `power-sampler` and `pmu-blocks` for the `pi-lane-helpers` artifact |
| `node tools/pi-lane/lane.js once --print [--sha=<commit>] [--governor=powersave] [--minutes=N]` | measures the served build now and prints the status without posting it |
| `node tools/pi-lane/lane.js watch` | the lane itself |

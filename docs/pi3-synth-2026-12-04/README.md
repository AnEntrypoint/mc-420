# Pi 3B synth evidence, 2026-12-04

`*.log` here are the status rows and device lines copied out of the session that measured them; the `captured` line is the host time of the copy. `scripts/` holds the device-side load, collect and witness scripts that produced them, one file per version, prefixed with the time it was written. The raw device logs lived in the Pi's `/tmp` and did not survive its reboot.

Tools that drive the Pi from the dispatcher host: `tools/pi-window/` (`window.sh` joins the Pi's AP on a temporary interface and runs one remote script, `deploy.sh` emits a hot-deploy script for a binary, `synth-notes.sh` plays the fixed note sequence on the device, `capture.sh` records Focusrite input 1, `score.js` slices a capture and scores it).

Numbers and commands are in `docs/measurements-archive.md`.

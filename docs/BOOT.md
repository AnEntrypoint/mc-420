# Boot sequence — from power-on to making sound

The whole runtime, in order, so the device is legible. Configured by
`config/aloop.conf` and the overlay laid down by the image jobs of `.github/workflows/pipeline.yml`.

## When CI rebuilds the image

`pipeline.yml` runs on every push to `main`; its image jobs build from the aloop binary and LV2 bundles of the same run, and only when the image key (the image scripts, `kernel/`, the payload and the CI image, `tools/ci/plan.cjs`) has not been released yet. Docs (`docs/**`, `*.md`) and witness directories (`**/witness/**`) are excluded from the push trigger, so a docs-only push starts no run. A newer push cancels an older run's image job for the same board.

## Board support matrix

The `image` job of `pipeline.yml` builds one image per board via `image/build-image.sh BOARD=<x>`
(see `image/lib-boot-tree.sh`'s `board_supports_usb_gadget`/`board_wifi_irq_name`
for the authoritative capability table):

| Board | Boot chain | USB-audio gadget (step 3 below) | WiFi |
|-------|-----------|----------------------------------|------|
| pi4 (+ CM4) | Pi firmware (FAT partition) | dwc2 peripheral mode — real UAC2 gadget | Broadcom brcmfmac |
| pi-zero2 (Zero 2 W with the Codec Zero HAT) | Pi firmware (FAT partition: `bootcode.bin`, `start.elf`, `bcm2710-rpi-zero-2-w.dtb`); its own image, not a pi4 variant | dwc2 peripheral mode — real UAC2 gadget | Broadcom brcmfmac |
| pi3 | Pi firmware (FAT partition) | none — Pi 3 has no OTG-capable controller | Broadcom brcmfmac |
| pi5 | Pi firmware (FAT partition); the bcm2712 kernel `kernel_2712.img` (16K pages) with its own initramfs and modloop, picked by the `[pi5]` block in `usercfg.txt` | none — RP1 southbridge USB is host-only | Broadcom brcmfmac |
| opi-prime (Orange Pi Prime, Allwinner H5) | Armbian-sourced U-Boot (raw SD sectors) + an ext4 boot partition holding the base kernel (mainline 6.18.64 with the Armbian config, plus Wi-Fi from the Armbian module), the Armbian DTB and a modloop, the Alpine 3.20 initramfs and apks repo, and `boot.scr` (no extlinux) | unproven (MUSB dual-role controller exists on the micro-USB OTG port; no confirmed f_uac2 report for this SoC) | Realtek RTL8723BS |

Every Pi image boots the pinned PREEMPT_RT kernel from its release
(`image/fetch-rt-boot.sh`, ADR-121); there is no stock-kernel image.

## Sound card: the audio setup

One table, `config/audio-setups.conf`, lists every supported sound card as a row:
board list, device-tree overlay, `dtparam`s, the ALSA card name, capture and playback
channels, formats, rates, the mixer settings it needs at boot and the kernel options
behind it. The image, the kernel build and aloop all read it (ADR-122).

- `audio-setup.txt` on the boot partition names the row (`usb`, `codec-zero`,
  `pcm5102`, `hifiberry-dacplus`, `wm8960`, `i2s-mic`, `onboard-jack`, ...).
  The pi-zero2 image ships `codec-zero`; the others ship `usb`.
- The `audio-setup` service (before aloop) writes the row's overlays to `audio.txt`,
  which `usercfg.txt` includes. If they changed, it rewrites the file and reboots once
  so the firmware loads them.
- It points aloop at the row's card (`instrument_device_match`), except for `usb`,
  where aloop's own choice and the KO2 rule decide.
- Once the card appears it sets the row's mixer (the Codec Zero's AUX-in to ADC and
  DAC to headphone route at 48 kHz, a DAC+'s volume, the WM8960's input boost).
  `/run/aloop/audio-setup` shows the chosen row; `/var/log/audio-setup.log` shows
  each control set or refused.
- Output-only rows (PCM5102, DAC+, MAX98357A, HiFiBerry Digi, HDMI, the onboard jack)
  have 0 capture channels; aloop then runs playback-only.

The Zero 2 W's sound is the IQaudio / Raspberry Pi Codec Zero (DA7213) on I2S, loaded with
`dtoverlay=rpi-codeczero`. Its USB stays a peripheral (the UAC2 gadget), never a host.

Boards without a working USB-audio gadget still run the full aloop DSP/effects
stack and Ableton Link — they just cannot present themselves as a USB soundcard
to a host computer the way pi4 does; see `docs/CLONE-PARITY.md`/AGENTS.md for the
audio-I/O implications on those boards.

```
power on
  │
  ├─ 1. Alpine boots diskless (OpenRC) from a prebuilt root (ADR-148)
  │      · the initramfs mounts `aloop-root.sqfs` (read-only squashfs, zstd) from the
  │        boot medium, or over HTTP when netbooted, under a tmpfs overlay; no package
  │        is installed at boot
  │      · the root already holds `aloop.apkovl.tar.gz`; a different overlay (an
  │        `lbu commit`, a hot deploy) is unpacked on top of it
  │      · a missing, unreadable or unmountable root falls back to Alpine's package
  │        install, as before; `/etc/aloop-boot-root` says which one booted
  │      WHY: no disk writes, no background daemons — near-bare-metal determinism.
  │
  ├─ 2. RT tuning applied  (service sound-prep, boot runlevel → kernel/rt-tune.sh)
  │      · governor=performance, deep C-states off on the audio cores
  │      · USB host IRQs on the control core (Core 2), their threads at FIFO 90;
  │        Wi-Fi, Ethernet and SD IRQs on core 0 (ADR-120)
  │      · the governor pin runs in the background (up to 5 s for cpufreq to appear),
  │        so aloop never waits on it
  │      · (isolcpus/nohz_full/rcu_nocbs already set by kernel/cmdline.txt)
  │      WHY: so the audio cores meet the 1.333 ms deadline regardless of load.
  │
  ├─ 3. USB gadget up  (service sound-prep; libcomposite + configfs f_uac2 on dwc2)
  │      The Pi now presents itself to a host as a UAC2 soundcard (mono/48k).
  │      WHY: replaces looper's hand-rolled UAC2 — the kernel does microframes right.
  │
  ├─ 3b. audio-setup: the sound card row's overlays, card match and mixer (above)
  │
  ├─ 4. aloop process starts under supervise-daemon (ADR-116), in the boot runlevel,
  │      before the USB drive, syslog and local.d (docs/BOOT-TIME.md)
  │      (/opt/aloop/aloop --config /etc/aloop.conf, ALOOP_SHARED_POOL=/dev/shm/aloop-pool)
  │      · a crash is restarted at once and keeps its sample pool; an audio loop
  │        stuck for 2 s ends the process so it restarts; a stopped process or a
  │        status.json older than 10 s fails the health check (every 3 s)
  │      · reads aloop.conf (cores, RT priority, effect dirs, topology)
  │      · mlockall(); the sample pool is mapped lock-on-fault (a short MCL_ONFAULT
  │        window around its mmap) and locked on a background thread
  │      · spawns the audio threads SCHED_FIFO, pinned:
  │           Core 1 → home-FX,  Core 3 → user-FX,  Core 2 → control
  │      · the home Faust stack (dsp/aloop.dsp) compiles INTO this binary —
  │        no graph — and runs on Core 1
  │      · opens the instrument ALSA PCM and starts the audio loop at once
  │        (2-period buffer; 3 on a full-speed USB 1.1 interface such as the UCA222,
  │        4 only if a device refuses fewer)
  │      · the LV2 effects load on a background thread: /effects/home (guitar/lofi-fx),
  │        /effects/user and the two delayverb instances; they join the chain when loaded,
  │        and the signal passes dry until then
  │      · stderr `[boot]` lines give uptime seconds: process start, instrument open,
  │        sample pool locked, effects loaded, control ready, first audio block
  │
  ├─ 5. Control plane comes up on Core 2
  │      · the local session (clock, tempo, phase) starts at once; Ableton Link joins the
  │        network over UDP multicast when wlan0 has an address, without moving it (ADR-041)
  │      · MIDI (ALSA rawmidi) — the APC / controller knobs → the param snapshot
  │      · telemetry socket (core load, xruns, Link sync, AP/STA state)
  │
  ├─ 6. WiFi / autoAP  (/opt/aloop/autoap.sh, supervised OpenRC service)
  │      · try to join a known network (STA)
  │      · if none: host the 'ticker' AP so peers can Link (ap_isolate=0)
  │      · stage-firewall: on wlan0 no SSH and no udp/4446 (ADR-117)
  │      · net-idle: no Link peer and no station for 300 s turns the radio off;
  │        the wake gesture turns it on; an SD-booted Pi with no cable powers its
  │        Ethernet PHY down after 30 s (ADR-118)
  │
  └─ READY: audio flows USB-in → home-FX (Core 1) → user-FX (Core 3) → USB-out,
            synced to Link, tunable from MIDI, no added latency vs bare metal.
```

## What can go wrong, and what happens (degraded modes)

None of these crash the device — every failure path is explicit (see
`docs/DEGRADED-MODES.md`):

| Situation | Behavior |
|-----------|----------|
| aloop crashes or its audio loop stops for 2 s | supervise-daemon starts it again at once; the sample pool survives in /dev/shm (ADR-116). |
| Wi-Fi unused for 5 minutes | Radio off until the wake gesture (ADR-118). |
| No user LV2 present | Home-FX only. Normal. |
| A user LV2 crashes/hangs | Watchdog disables it; home chain + audio continue (ADR-002). |
| No external WiFi network | Host the AP; peers still Link. |
| No Link peers | Free-run the internal tempo. |
| USB host disconnects | Output silence; loops keep their state; resume on reconnect. |
| An RT xrun occurs under extreme load | Logged in telemetry; audio recovers next block (the tuning exists to make this rare). |

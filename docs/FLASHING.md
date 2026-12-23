# Flashing aloop to an SD card and testing from it

> **Testing before you commit to a card?** Pi boards can boot the served netboot
> root over the network (DHCP + TFTP + HTTP :8080) with zero reflashing — see
> **[docs/NETBOOT.md](NETBOOT.md)**. That's the fastest way to shake out boot
> issues on a Pi; come back here to burn a card. The served apkovl is PINNED to
> a build (`tools/netboot/refresh-apkovl.sh`, `NETBOOT_PIN`) and can be STALE —
> check its mtime/md5 against the latest CI build before trusting a boot.
> Orange Pi Prime has no netboot
> path (see `docs/BOOT.md`'s board matrix) — it's SD-card-flash-only.

There are two routes to a bootable card. They produce the same appliance: the
board boots Alpine diskless into RAM, restores the `aloop.apkovl.tar.gz` overlay,
and starts the `aloop` + `autoap` OpenRC services.

- **Route A — from a release:** download a prebuilt image, write it.
- **Route B — from a build:** build the image in CI or on your host, then write it.

The worked steps below use the Pi 4 (the best-supported, gadget-capable board);
the same steps apply to pi3/pi5/opi-prime with the board's own image filename
substituted. See `docs/BOOT.md`'s board matrix for what differs per board
(USB-audio gadget availability, WiFi chip). The `image` job of the CI `pipeline` workflow
builds `[pi3, pi4, pi5, pi-zero2]` and uploads one `aloop-<board>-image` artifact per board;
its `opi-prime-image` job builds `aloop-opi-prime.img.gz` in the same run from the Armbian
base `kernel/opi.pin` names (sha256 checked, taken from the repository's mirror release).

## Route A — from a release (no build)

1. Open the **[latest release](https://github.com/AnEntrypoint/mc-420/releases/tag/latest)**.
   It is rebuilt automatically on every green push to `main`.
2. Download the asset matching your board:

   | Board | Raw image (write with a flasher) | SD-card zip (format + extract) |
   |-------|----------------------------------|--------------------------------|
   | **pi4** (also CM4) | `aloop-pi4.img.gz` | `aloop-pi4-sdcard.zip` |
   | **pi-zero2** (Zero 2 W + Codec Zero HAT) | `aloop-pi-zero2.img.gz` | `aloop-pi-zero2-sdcard.zip` |
   | **pi3** | `aloop-pi3.img.gz` | `aloop-pi3-sdcard.zip` |
   | **pi5** | `aloop-pi5.img.gz` | `aloop-pi5-sdcard.zip` |
   | **opi-prime** | `aloop-opi-prime.img.gz` | — (raw image only) |

3. Write the raw image (next section) or extract the SD-card zip. Either one
   boots the same appliance.

The Orange Pi Prime image is raw-only and is not rebuilt by the pi3/pi4/pi5
matrix on every run: check the `aloop-opi-prime.img.gz` asset's date, or take
`armbian-opi-prime-pre618-image` from the separate `build-opi-armbian-source`
workflow for the current build.

## Route B — from a build (CI or local)

**From CI:** open the latest green
[`pipeline`](https://github.com/AnEntrypoint/mc-420/actions/workflows/pipeline.yml)
run and download the **`aloop-<board>-image`** artifact for your board (e.g.
`aloop-pi4-image` contains `aloop-pi4.img.gz`).

**Locally** (on a Linux/Alpine host with `mtools dosfstools fdisk curl`; Orange Pi
Prime additionally needs `e2fsprogs xz-utils util-linux` and real root for
`losetup`/`mount`):

```sh
ALOOP_BIN=build/aloop LV2_DIR=effects/home BOARD=pi4 image/build-image.sh   # -> aloop-pi4.img
BOARD=pi4 image/validate-image.sh aloop-pi4.img                            # must print "IMAGE VALID"
```

Orange Pi Prime builds need the Armbian image for its U-Boot and kernel, passed as
`ARMBIAN_IMAGE` (a local `.img.xz`), plus `OUT`, and optionally
`OPI_TEST_AUTHORIZED_KEYS` (a public key for root SSH on a test board):

```sh
BOARD=opi-prime ARMBIAN_IMAGE=opi.img.xz ALOOP_BIN=build/aloop LV2_DIR=effects/home \
  OUT=aloop-opi-prime.img image/build-image.sh
BOARD=opi-prime image/validate-image.sh aloop-opi-prime.img
```

(`BOARD` defaults to `pi4` if omitted — set it explicitly for any other board.)
Then write it exactly as in "Flash a raw image".

## Flash a raw image

Unpack and, if you built or downloaded it, verify the structure:

```sh
gunzip -k aloop-pi4.img.gz
BOARD=pi4 image/validate-image.sh aloop-pi4.img     # must print "IMAGE VALID"
```

Pick one way to write it to the card:

- **Raspberry Pi Imager** → "Use custom image" → `aloop-pi4.img` → your SD card.
- **balenaEtcher** → select the image → the card → Flash.
- **`dd`** (find the card first with `lsblk`/`diskutil list`; double-check the
  device — this erases it):
  ```sh
  sudo dd if=aloop-pi4.img of=/dev/sdX bs=4M conv=fsync
  sync
  ```
  `status=progress` is GNU `dd`-only; macOS `dd` rejects it. The CI
  instructions use the portable `bs=4M conv=fsync` form.

## Pick the sound card

Open `audio-setup.txt` on the card's boot partition (FAT, readable on any computer)
and write one row name from `config/audio-setups.conf` on its first line:

| You have | Write |
|----------|-------|
| a USB class-compliant interface (default on pi3/pi4/pi5) | `usb` |
| Raspberry Pi / IQaudio Codec Zero (default on pi-zero2) | `codec-zero` |
| a PCM5102A DAC board, pHAT DAC or HiFiBerry DAC (output only) | `pcm5102` |
| HiFiBerry DAC+ / Amp2 / Amp4, or DAC+ Pro / DAC2 Pro | `hifiberry-dacplus`, `hifiberry-amp`, `hifiberry-dacpro` |
| Raspberry Pi DAC+, DAC Pro, DigiAMP+ | `rpi-dacplus`, `rpi-dacpro`, `rpi-digiampplus` |
| MAX98357A amplifier board | `max98357a` |
| HiFiBerry DAC+ ADC / DAC+ ADC Pro | `hifiberry-dacplusadc`, `hifiberry-dacplusadcpro` |
| a WM8960 HAT (Waveshare WM8960 Audio HAT), Fe-Pi | `wm8960`, `fe-pi` |
| Audio Injector stereo / Octo, Pisound | `audioinjector-stereo`, `audioinjector-octo`, `pisound` |
| an INMP441 / SPH0645 I2S microphone (input only) | `i2s-mic` |
| HiFiBerry Digi (S/PDIF out), HDMI, the Pi 3/4 headphone jack | `hifiberry-digi`, `hdmi`, `onboard-jack` |

The first boot after a change writes the row's overlays to `audio.txt` and reboots once;
`/run/aloop/audio-setup` on the device shows the row it chose and `/var/log/audio-setup.log`
the mixer settings. A name the table does not have, or one not made for the board, falls
back to `usb`. Output-only rows run aloop playback-only (no inputs to loop).

## Use the SD-card zip instead (pi3 / pi4 / pi5 / pi-zero2)

The zip holds the complete FAT boot partition — firmware, kernel, DTBs,
`aloop.apkovl.tar.gz` and config — so there is no image to write:

1. Format the card **FAT32** (any label).
2. Extract the zip's contents into the card's root.
3. Eject, insert, boot.

Orange Pi Prime has no SD-card zip: its boot layout is raw U-Boot sectors plus one
ext4 partition (`aloopboot`) holding the Alpine diskless boot media, not one FAT
partition, so it is raw-image-only. The partition has the Armbian kernel, DTB and
modloop, the Alpine initramfs and apks, `boot.scr`, and the apkovl. The apkovl adds
DHCP on eth0, the AIR 192 instrument, the RTL8723BS firmware and
regdb. sshd makes its host key on the device at boot; the image holds none.

## Wire it up

- **SD card** → the board's SD slot.
- **USB audio to the host (pi4/CM4/pi-zero2 only — see `docs/BOOT.md`'s board
  matrix):** connect the Pi 4's **USB-C power/OTG port** to the computer you want
  it to be a soundcard for. The port is in peripheral mode
  (`dtoverlay=dwc2,dr_mode=peripheral`), so the host sees a **UAC2 mono 48 kHz
  soundcard** named `aloop`. (Power the Pi from the 5 V GPIO pins or a powered hub
  if the OTG port is busy being the gadget.) pi3/pi5/opi-prime have no working
  USB-audio gadget path — they run the full DSP/Link stack but do not present as
  a USB soundcard to a host computer.
- **MIDI controller** (optional): a class-compliant USB MIDI controller on a
  USB-A port drives the loopers/effects per `config/controls.conf` (remappable).
- **Serial console (recommended for the first boot):** a 3.3 V USB-UART on the
  GPIO header lets you watch boot without a display —
  - GND → pin 6, **Pi TX GPIO14 → adapter RX** (pin 8), **Pi RX GPIO15 → adapter TX**
    (pin 10), **115200 8N1** (`enable_uart=1` is set).
  - `screen /dev/ttyUSB0 115200` (or PuTTY) to watch it come up.

## First boot — what to expect

- Alpine boots diskless into RAM and restores the `aloop.apkovl.tar.gz` overlay.
- `sound-prep` tunes the interrupts (isolcpus already applied via cmdline) and brings up
  the `f_uac2` USB-audio gadget, then **aloop** starts; after it `/etc/local.d/*.start`
  (**25** mounts the USB drive) and **autoap**. How long it takes: [BOOT-TIME.md](BOOT-TIME.md). The
  services are supervised (they respawn on crash; logs in `/var/log/aloop.log`).
- The host should enumerate the `aloop` USB soundcard within a few seconds of the
  OTG cable being connected.
- **WiFi / Ableton Link:** `autoap` elects one host for the single `ticker` SSID
  first come (joins any visible host; AP only when none is seen, lowest MAC
  first when two boot together; `ap_isolate=0`), and installs the `224.0.0.0/4 dev wlan0` route Link multicast
  needs. Put a Link-enabled app on the same network and it should sync tempo;
  transport is never shared.
- **Wi-Fi switches itself off** when no Link peer and no station has used it for
  5 minutes (`radio_idle_seconds` under `[wifi]` in `aloop.conf`; 0 keeps it on). The
  controller's wake gesture, or `rc-service net-idle wake` over the wire, brings it back.
- **SSH and the reboot port answer only over Ethernet**: on Wi-Fi the stage firewall
  drops them (`wifi_control_ports = open` under `[wifi]` reopens them); `tcp/9401`
  asks a Wi-Fi client for the remote token, which each device makes itself and the portal's Access
  page shows.

## Optional: the boot watchdog on a Pi 4 or Pi 5

The board's own bootloader can reset a boot that hangs before Linux starts. That setting lives in
the board's EEPROM, so the image never writes it by itself. On a board booted from the SD card:

```
/opt/aloop/bootloader-update.sh status
/opt/aloop/bootloader-update.sh stage
reboot
```

`stage` refuses a newer bootloader, another board, and settings of your own that it would replace
(`stage --replace-config` accepts losing them). Keep the power on until the board is up again: a
power cut while it writes needs a bootloader rescue card made with Raspberry Pi Imager. The setting
stays in the board, also with another card. `unstage` takes it back before the reboot.

## Verify it's alive

Over the serial console or (if networked) from another machine:
```sh
# status file on the device:
cat /run/aloop/status.json
# or query the telemetry UDP responder (port 4445) from a peer:
echo status | nc -u -w1 <pi-ip> 4445
```
You get JSON: `core_busy` (per-core %), `xruns`, `link` (synced/bpm), `wifi`, and
`loopers` (rec/play bitmaps + vols) — the live device state.

## Run the hardware measurements

The build is green; the numbers that need real silicon are the last step. On the
booted Pi:
```sh
/opt/aloop/test/hardware/run-all.sh     # or the individual test-*.sh
```
See **docs/HARDWARE-TESTS.md** for what each measures (RT jitter, f_uac2 round-trip
latency, Link no-glitch, AP multicast) and the pass criteria. If RT jitter misses
the target with the stock kernel, the OPTIONAL PREEMPT_RT build is the next
step (ADR-011); `kernel/build-rt-kernel.sh` writes only the config fragment
(`KVER` defaults to 6.12) — it does not build a kernel, and no CI job does.

## Dropping in a user effect

The single audio worker runs a swappable user LV2. Drop an `.lv2` bundle into
`/effects/user` (mount the card's boot FAT partition on any computer, or `lbu
add` on the device) and reboot — the in-process host loads it at startup and
processes it serially after `homeFx`, zero added latency. There is no live rescan.

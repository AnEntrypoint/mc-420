# From power-on to sound

## Where the time goes

Netbooted Pi 4, prebuilt root, seconds on the kernel's clock (dmesg of 2026-12-23, `[boot]` marks in `/var/log/aloop.log`). From the reboot to the first sound it took 40 to 43 s, so 23 to 26 s pass before the kernel starts: shutdown, firmware, and 30 MB of kernel and initramfs over TFTP.

| From | To | What | On an SD card |
|---|---|---|---|
| 0 | 2.8 | kernel, USB devices found | the same |
| 2.8 | 5.0 | the kernel waits for the network link (`ip=`) | not there: no `ip=` |
| 5.0 | 11.0 | Alpine searches USB and SD for a boot medium. `nlplug-findfs` gives up 5 s after the last device event, 6 s once a USB drive's driver was loaded | the card is found and the wait ends at once |
| 11.0 | 11.9 | root and overlay fetched and mounted | read from the card |
| 11.9 | 14.5 | OpenRC starts, kernel modules, device drivers, the USB sound card | the same |
| 14.5 | 16.4 | the rest of the boot runlevel: clock, file systems, syslog, `local.d` (interrupt tuning, USB-C card, USB drive), then the default runlevel | the same |
| 16.4 | 16.6 | aloop starts and plays its first block | the same |

A card should therefore be about 8 s faster after the kernel starts. That is a reading of the table, not a measurement: no card has been timed on the Pi 4.

## What was changed, 2026-12-23

1. **No search for a boot medium when everything comes from the network** (`image/config/init-prebuilt-root.sh`). Only when the overlay and the root are both URLs and an Ethernet cable is up; otherwise the search runs as before. Expected gain 6 s, netboot only.
2. **The sound starts in the boot runlevel** (`image/lib-boot-tree.sh`). `sound-prep` (interrupt tuning and the USB-C card), `audio-setup` and `aloop` run before syslog's and `local`'s share of the start. The USB drive is mounted after aloop has started: saved performances are listed at each press of SHIFT, the recorder and the Bluetooth pairings wait for the drive. The USB-C card must stay ahead of aloop, which opens it once.
3. **Interrupt tuning reads all task names with one program** instead of up to three per task (`kernel/rt-tune.sh`).

Points 2 and 3 are expected to give about 1 s on every board, more on a Pi 3. `image/sound-first.sh` fails an image that goes back on point 2. The restart after a failed boot step, the watchdog marks and the fallback to the package install are as they were.

Rejected: OpenRC's parallel start and a stored OpenRC dependency list (about 0.3 s), because both can start services in a wrong order. The time before the kernel is firmware: only the bootloader's settings (not touched) and the size of the kernel (24 MB) and the initramfs (6 MB) change it.

## Timing a card on the Pi 4

`tools/pi-window/sd-boot-time.cjs` listens on the Scarlett and measures from the switch to the first sound.

What it needs:

- An SD card, 1 GB or more. **Flashing erases it.**
- Sound going into the MC-420 the whole time from something that does not take its power from the Pi: the KO on batteries playing a pattern, or a phone. The result can be late by the source's longest pause, which the script prints.
- The MC-420's output on Scarlett input 1, as it is wired now.

Steps:

1. Download `aloop-pi4-image` from the newest green `pipeline` run (it holds `aloop-pi4.img.gz`), unpack it, and write `aloop-pi4.img` to the card with Raspberry Pi Imager, "Use custom image". No settings, answer No if it offers any.
2. Switch the Pi off, put the card in, switch it on, and start the sound source. Input pads 14 and 22 can stay as they are: the input is heard either way.
3. On this computer, from the repository:

```
node tools/pi-window/sd-boot-time.cjs --out=<new directory> --rounds=5 --server-log=<the netboot server's aloop-http.log>
```

4. Follow what it prints: switch off, wait, press Enter at the moment you switch on. Five rounds take about 5 minutes.

`--server-log` lets the script see whether the Pi started over the network after all. If it says `NOT_FROM_THE_CARD`, the board's own boot order prefers the network: pull the Ethernet cable and run it again. The start order is a setting of the bootloader, which stays as it is.

The figure to quote is the median of the five. The hand on the switch adds about 0.3 s either way.

### The Pi's own marks

As flashed, a card answers on no cable. `sudo tools/pi-window/sd-boot-time-card.sh <mounted card>` makes it ask for an address on its Ethernet socket after the sound has started; `undo` puts the card back. A changed overlay is unpacked at each start, so these rounds are a little slower and only serve to split the time:

```
node tools/pi-window/sd-boot-time.cjs --out=<new directory> --rounds=5 --restart="<ssh command> reboot" --marks="<ssh command> 'cat /etc/aloop-boot-root; grep boot /var/log/aloop.log'"
```

A restart by command is a restart and not a power-on: it adds the shutdown and leaves out the power supply's start.

`test/sd-boot-time` runs the script against a simulated Pi: a pop at power-on, a start over the network, a Pi that stays silent, a source with long pauses.

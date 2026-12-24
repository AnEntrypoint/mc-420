# What a power-off keeps

Every power-on gives the same base state. Only three things carry over: pairings, the setup of the device, and performances stored on purpose.

**Base state:** no loops, no pattern, no sampler state, arrangement or drum on any button, effects neutral, both inputs loopable, synth off, bank Dub, sustain latch on, quant list on, nothing to undo, tempo free (120 until the first loop or a network peer sets it). `test/base-state` asserts it from stores full of leftovers, and fails when the code names a file place that this page does not.

## Power-on, restart and crash are three different starts

The root filesystem, `/run`, `/tmp` and `/dev/shm` are memory, on the prebuilt root (tmpfs over a read-only image) and on the package install alike. A power cut empties them, and so does every reboot, the watchdog's included.

| Start | Loops | Pads 6, 14, 22 and the latch | Settings from the page |
|---|---|---|---|
| Power-on, reboot, watchdog reset | gone | base | read back from the boot card |
| aloop crashes and is started again | come back (ADR-150) | as they were | as they were |
| `rc-service aloop restart`, "restart the sound" on the page | gone: the service deletes the pool | as they were | as they were |

Nothing has to detect a power-on: the loops' journal lives in `/dev/shm/aloop-pool`, and a pool file that is missing starts fresh.

## On the boot card: carries over

A board booted from the network has no boot card. It keeps the page's settings, learned controls, layouts and Bluetooth pairings on the USB drive instead (below), and forgets the rest: browsers pair again, the remote token is a new one and the password is mc420 after every power-off.

The card is the first of `/media/mmcblk0p1`, `/media/mmcblk1p1` and `/media/sda1` that holds an MC-420 image, else any other `/media/mmcblk*`, `/media/sd*` or `/media/nvme*` that does.

| What | Where | Written by | At the next power-on | Rule |
|---|---|---|---|---|
| Settings of the page | `aloop-portal/settings.conf` | the page | `aloop-portal restore` writes them into `/etc/aloop.conf` before aloop starts | device setup, keep |
| "Bypass the LV2 effects" and "Debug tap" (`disable_core3_lv2`, `debug_tap_seconds`) | same file | the page | not applied: they are for testing and end at power-off | changed 2026-12-23; before, a forgotten bypass silenced the effects at every start |
| "Input 1 / 2 at power on", "Space at power on" | same file | the page | applied: they set what the base is on this device | device setup, keep |
| Learned controls | `aloop-portal/midimap.conf` | the page | restored to `/etc/aloop-midimap.conf` | device setup, keep |
| Page layouts | `aloop-portal/layouts.json` | the page | offered to browsers | device setup, keep |
| Paired browsers | `aloop-portal/access.conf` | the page | still paired | pairing, keep |
| Remote token | `aloop-portal/remote-token` | the portal | published again as `/run/aloop/remote-token` | pairing, keep |
| Device password | `aloop-portal/password`, a salted hash; missing while it is mc420 | the page | `aloop-portal restore` puts it into `/etc/shadow` | device setup, keep |
| Bluetooth pairings | `aloop-ble-midi.conf` | aloop | read at start; the keyboards reconnect | pairing, keep |
| Sound card choice | `audio-setup.txt`, `audio.txt` | the page, `audio-setup.sh` | picks the card, its mixer levels and its overlay | device setup, keep |
| Factory kits | `factory-kits/` (looked for in `/media/mmcblk*/factory-kits`, `/media/sd*/factory-kits`, `/media/nvme*/factory-kits`) | the image, and the page when a kit is edited there | read as sounds only; no button is filled and none is loaded into the keys | part of the base |
| Bootloader update | `pieeprom.upd`, `pieeprom.sig` | `bootloader-update.sh stage` | the bootloader takes it once | device setup, keep |
| Kernel crash records (Orange Pi) | `pstore/` | `05-pstore.start` | only read by people | no effect on the sound |

## On the USB drive (`/media/aloop-usb`): carries over

| What | Where | Written by | At the next power-on | Rule |
|---|---|---|---|---|
| Stored performances: loops, sampler states, drums, patterns, volumes | `aloop-performances/<name>/` | REC | listed on their buttons; nothing loads until a button is pressed twice | stored on purpose, keep |
| Last deleted performance | `aloop-performances/.trash-*`, `.portal-bin` | a delete | not listed, and SHIFT+PLAY cannot bring it back after a power-off; the next delete or save removes `.trash-*` | no effect on the state |
| A save cut off by a power loss | `aloop-performances/.saving-*` | REC | not listed; the next save removes it | no effect on the state |
| Kits used by performances | `aloop-performances/.factory-kits/` | REC | read only with their performance | stored on purpose, keep |
| Bluetooth pairings, when there is no boot card | `aloop-performances/.aloop-ble-midi.conf` | aloop | read when the drive appears | pairing, keep |
| Settings, learned controls and page layouts, when there is no boot card | `aloop-performances/.portal-<serial number>/` | the page, the portal | read when the drive is there: map and layouts at once, settings that need the sound started again after the next "restart the sound". Only the board that wrote them reads them. A change made before the drive came is kept and written to it | device setup, keep |
| Rolling recording | `aloop-rec/aloop_chunk_NN.wav` | aloop, by itself | starts again at chunk 00 and **overwrites the start of the last show** | see "Open" |

## In memory: gone at power-off

| What | Where | Survives a crash or restart of aloop |
|---|---|---|
| Loops, their play state, volumes and balance, tempo and phase | `/dev/shm/aloop-pool` | a crash yes, a restart no |
| The loops' moves, flat settings and volume effects; the synth's moves with their sound | `/dev/shm/aloop-pool-moves`, at most four writes a second and only after a change | a crash yes, a restart no: without returned loops the file is not used |
| Input pads 14 and 22 | `/run/aloop/input_modes` | yes |
| Pad 6, quant list or all beats | `/run/aloop/quant_mode` | yes |
| Sustain latch | `/run/aloop/sustain_latch` | yes |
| Latency trim set by a tool | `/run/aloop/latency_trim` | yes |
| Bluetooth pairings, a copy | `/run/aloop/aloop-ble-midi.conf` | yes |
| Factory kits fetched by a netbooted board | `/run/aloop/factory-kits` | yes, and fetched again at power-on |
| Marks and sockets | `/run/aloop/boot-done`, `/run/aloop/radio-wake`, `/run/aloop/portal.sock`, `/run/aloop/wifi-always-on`, `/run/aloop/status.json`, `/run/aloop/lab-keyboard` (the switch for the lab keyboard, set by hand) | yes; made again |
| Configuration in use | `/etc/aloop.conf`, `/etc/aloop-controls.conf` | yes; the image's own copy is back at power-on, plus the settings above |
| Debug tap and logs | `/tmp/aloop-tap`, `/var/log/aloop.log` | yes |
| Dials, the level of each input (0 dB at every start), the settings of AUTOMATION for the live input, effects, FX bank, synth and its dials (unless a move runs on them), play mode, live pattern, sampler clips, drum and preset buttons, tapped tempo, undo | aloop's own memory | no |

Link holds no state: with no loops, aloop takes the tempo of a session that is already running, else 120. A browser keeps its key, octave, own layouts and screen trim in its own storage; none of them reach the sound until somebody plays.

## Outside the MC-420

An audio interface, the KO and the keyboards remember their own settings; aloop cannot reset those. A Matrix Orbital display remembers its serial speed, which is only written when `matrix_orbital_baud` is set.

## Open

- The rolling recording begins at chunk 00 after every start, so a power cycle after a show loses its first ten minutes as soon as the drive is mounted. The state of the instrument does not depend on it.
- "Input 1 / 2 at power on" set to passthrough is the one setting that can make an input start not loopable. It is kept because the page names it as the power-on choice.

# Special cases, and which of them are rules

Everything in the sound, Link, storage, display, portal, image and kernel parts that was written for one device, card, board, driver, network chip or start-up route. Controllers and keyboards have their own section.

The test for each: can the **cause** occur on another device? If it can, the choice goes by what the device can do or how it behaves. A name stays only where the fault, or the wish, belongs to that device alone.

"Rule" means that an unknown device with the same trait already gets the treatment. "Name" means that it stays tied to the device. "Open" means that the cause is general and the code is not yet; the ranked list is at the end.

## Made general on 2026-12-23

| What | Where | Cause | Before | Now | Proof |
|---|---|---|---|---|---|
| The page's settings, learned controls and layouts on the USB drive | `portal/store.h`, `portal/server.h` | A board started from the network has no boot card. The Bluetooth pairings already went to the drive for that reason (ADR-152); the page's files were lost at every power-off | only the pairings | Without a boot card they go to `aloop-performances/.portal-<serial number>/`. A board reads only its own folder, so a drive that moves to another MC-420 brings nothing with it. Paired browsers and the remote token never go to the drive, since a drive gets lent and lost: such a board makes a new token and pairs browsers again after every power-off. With a card nothing changes | `test/base-state` |
| Where the boot medium is | `src/storage/boot_media.h`, used by the portal and the Bluetooth pairings; `image/audio-setup.sh` | Three fixed names, while the factory kits were already looked for on any SD card, USB disk or NVMe disk (ADR-110). A Pi 5 started from NVMe would have found its kits, lost its settings and ignored the sound card chosen on the page | `mmcblk0p1`, `mmcblk1p1`, `sda1` | The same three first and in that order, then any `mmcblk*`, `sd*` or `nvme*` under `/media` that holds an MC-420 image | `test/base-state`, `test/audio-setup-script`; not tried on a real NVMe board |
| Where crash records are saved | `05-pstore.start` in `image/lib-boot-tree.sh` | The same: one fixed name | `mmcblk0p1` | `audio-setup.sh media`, else `mmcblk0p1` as before | the lookup in `test/audio-setup-script`; the script itself has not run on a board since |

## Sound cards and the KO

| What | Where | Cause | Verdict | Why, and what would prove it |
|---|---|---|---|---|
| A card's capture is recorded and never played through | `ko2_device_match`, `src/dsp/capture_route.h` (ADR-076, ADR-079) | The KO plays its own sounds, so playing its input through doubles them | Name, as a list | Any groovebox with USB sound does this, and no USB descriptor says so. The setting takes a comma-separated list, so another one is a name in `aloop.conf`; but the list also brings the ring, the clock lead and the interface rule below |
| The KO is the interface only when it is alone | `selectAudioInterface` (ADR-066, 068, 070) | Owner's rule | Name | A wish, not a fault |
| 64 x 16 ring | `instrumentFirstPeriods`, `ko2_period_frames` (ADR-084) | Its capture arrives late and in bursts on a full-speed link | Name | Other full-speed cards get 3 periods by speed, not by name. Giving them 16 changes the ring of cards that work, so it needs a measurement on one that fails |
| Three periods for full-speed cards | `isFullSpeedUsbDevice` | 1 ms USB frames | Rule | Read from the card's own speed |
| Two-period pacing, playback gate, round-trip hold, duplex servo | ADR-080, 090, 099, 100, 155 | Stalls and separate clocks | Rule | Chosen by ring size and by measured stalls |
| 1.5 s allowed for a stream start | `kStreamStartStallMs` (ADR-143) | The Codec Zero needs about 1 s | Rule | Applies to every card |
| The KO's USB host interrupt raised to 90 | `raiseKo2IrqThread` | A late USB interrupt loses sound | Rule, elsewhere | `kernel/rt-tune.sh` raises every USB host's interrupt thread at start (ADR-120). This older one, only for the KO on an OHCI port, adds nothing on our images |
| HDMI opens through the `hdmi` plugin | `needsHdmiPlugin` (ADR-144) | The vc4 driver takes only IEC958 subframes | Name of the driver | The fault is that driver's. Any card that offers only that format could be recognised by asking it; no other board of ours has one |
| HDMI and the headphone jack are never chosen by themselves | `isDisplayOrHeadphoneOutput` | A screen is not a sound interface | Rule for HDMI, name for the jack | Any card called HDMI counts; the jack is the Pi's own |
| Keyboards that are also sound cards are skipped | `kKeyboardsWithAudio` | They offer a full-duplex card nobody plays through | Name | An interface with MIDI looks the same from outside |
| The USB gadget is excluded, and written only while a host listens | `audio_device`, `usb_host_state.h` (ADR-143) | It is our own output | Rule | Any USB device port |
| HAT overlays, mixers, formats | `config/audio-setups.conf` (ADR-122) | Hardware facts | Name, as a table | A new card is a new row |
| Focusrite input 2 guard | `tools/audio` | That interface's gain on the lab computer | Name | Not in any image |

## Controllers and keyboards

Made general on 2026-12-23: before, each of these was written for the SMK-37 on SMK-dee only. Proof: `test/controller-profile` runs them over every profile, `test/play-grid` against the grid; no controller was tried by hand.

| What | Where | Cause | Verdict | Now |
|---|---|---|---|---|
| No pick-up | `firstMovesAreOnlyPlaces`, `src/control/apc_grid.cpp` | A pot or fader stands somewhere else than the sound | Rule | Every USB and Bluetooth controller has places of its own; the first message is only a place, then the sound goes on from where it is. Scripts and the page still set values |
| Endless knobs never run out | `dialOfKnob`, `src/control/controller_profile.h` | We kept a value of our own for them, which jumped when another controller had moved the dial | Rule | Every relative encoder on a dial sends turns |
| Goodbye before a restart | `darkenControllers`, `src/control/midi.cpp` | Lights stayed on and showed loops that were gone | Rule | Every controller with lights goes dark, by USB and Bluetooth, and gets its leaving message |
| Lights over Bluetooth, true after an absence | `lightsAreOurs` | Only USB controllers were lit | Rule | A Bluetooth controller with a light table is lit and drawn again after each return |
| All-notes-off lets go | `releasesOwedTo` | A controller that loses its place says CC 120 or 123 instead of releases | Rule | Lets go of what was held on that channel, for every controller; not for SMK37 OPEN, whose sequencer uses it |
| The same keyboard on USB and Bluetooth plays once | `alsoOnUsb` | It sends to both | Rule | USB counts, over Bluetooth only releases |
| Keys sound at once | `keysSoundAtOnce` | The synth had to be switched on first | Rule | Every controller; not a plain MIDI interface, where a sequencer may play |
| A lost link releases notes, never a take; quick reconnect; the pad page is kept | ADR-152, ADR-163 | | Rule | was general already |
| Slower erase over Bluetooth, clear all only when held | `DeliberateClear` (ADR-158) | A lost release looks like a hold | Rule for the erase, by trait for clear all | Clear all is slowed on profiles that hold pages or have a mode of their own |
| Clock to the keyboard | `KeyboardClock` | SMK-dee follows a clock without starting | Name | Other keyboards would start their arpeggiators or sequencers |
| Two modes, guessed from what it sends | `TwoModeKeyboard` (ADR-159) | It plays its own synth on the same channels | Name | That firmware's fault |
| A pad counts only with pressure | `OwnSequencerGuard` (ADR-156) | Its patterns send the same notes as its pads | Name | SMK37 OPEN only |
| Passkey 123456 | `src/control/controller_registry.h` | A fixed passkey in the factory firmware | Name | Another keyboard gets the keypad |
| A tap on SHIFT turns the pad page | `LoneTap` | No spare button | Name | SMK-dee only |

## Clock

| What | Where | Cause | Verdict | Why |
|---|---|---|---|---|
| Clock goes to every MIDI output that is no known controller | `src/control/clock_routing.h` | | Rule | By what the card offers; the KO is only listed first |
| 24 ms lead for the KO | `kKoAnswersAfterMicros` (ADR-168) | The KO sounds that long after the pulse | Name | Measured on the KO. Every device has its own answer time, and `midi_clock_lead_us` moves all outputs together |

## Boards, drivers and start-up

| What | Where | Cause | Verdict | Why, and what would prove it |
|---|---|---|---|---|
| Crash records are saved only on the Orange Pi | `05-pstore.start` | Its RAM forgets them at a power cycle, as every board's does | Open | Only its kernel and device tree reserve memory for them, see 2 |
| Bluetooth MIDI only on Raspberry Pi boards | `src/control/ble_board.h`, `board_has_bluetooth_midi` | Only their images carry the Bluetooth driver and firmware; the test also keeps a desktop's own radio out of our hands | Open | See 3 |
| USB, network and storage interrupts | `kernel/rt-tune.sh` (ADR-120) | One late interrupt loses sound | Rule | Names of driver families, all that our kernels can load |
| The Orange Pi moves USB interrupts to core 0 | `15-irq-affinity.start` | From before ADR-120, which wants them on the control core | Open | The two disagree, see 1 |
| Wi-Fi power saving off | `r8723bs.conf`, `autoap.sh` | A sleeping radio drops Link | Rule, plus one driver's options | `iw` switches it off when joining, for any chip; the module options exist only in r8723bs |
| `wlan0`, `eth0` | `autoap.sh`, `net-idle.sh`, the firewall, Link | The kernel's names, and no image renames them | Rule | Two radios in one board would need a choice; nobody has one |
| Unloading the Wi-Fi driver when idle | `net-idle.sh` | | Rule | It asks the interface which driver it has |
| `dwc2` as USB host on the Pi 3 | `board_needs_dwc2_host` (ADR-060) | `dwc_otg` freezes the board | Name | That driver exists only there |
| Zero 2 W: USB stays a gadget, Codec Zero is the default | `board_default_audio_setup` (ADR-122) | One USB port | Name | A hardware fact |
| Pi 5 kernel, bootloader update, CPU heat limit, Ethernet speed | `usercfg.txt`, ADR-139, ADR-149 | Hardware facts | Name | |
| Orange Pi: two synth voices, 88 MB pool, slower Wi-Fi scans | `boot_tree_apkovl_opi` | Slow cores, 1 GB or less, a radio that stalls while scanning | Open for the first two | See 4 |
| A netbooted board leaves `eth0` up | `net-idle.sh` | It carries the root | Rule | By `ip=` on the command line |
| USB drives need a partition | `usb-automount.sh` | Only `sda1` and the like are mounted | Open | See 5 |
| Displays | `src/display/display.cpp` | Each speaks its own protocol | Name | Crystalfontz by USB id, Matrix Orbital only when configured |

## Open, best first

1. **Orange Pi USB interrupts.** Take `ehci|ohci|musb` out of `15-irq-affinity.start` so that ADR-120 holds there too. Needs a dropout count on that board, before and after.
2. **Crash records on the Pi.** `CONFIG_PSTORE_RAM` and a reserved memory range, so a new kernel release (ADR-121) and one provoked panic; then `05-pstore.start` goes into every image.
3. **Bluetooth MIDI wherever there is a radio.** Ask the kernel for a controller instead of the board's name, with a switch that keeps it off on a desktop. The Orange Pi also needs the RTL8723BS Bluetooth driver, its firmware and a device tree node: a kernel release and that board.
4. **Synth voices and pool by measured size.** Voices from the core type (`cpu_class.h`), the pool from the memory that is there. Needs a load run on each board.
5. **USB sticks without a partition table.** Mount `sda` itself when it has no partitions. Needs a stick of that kind on a board.
6. **Record-only capture apart from the KO's other rules.** A setting of its own, so that another groovebox gets it without the KO's ring and clock lead. Needs the owner's wish and such a device.

# kernel/ — kernels and boot tuning

Every kernel the images ship is pinned in the repo and kept as a permanent GitHub release
asset. Nothing falls back to a stock kernel: a missing asset fails the build or the netboot
refresh.

## Pins, releases and fetching

| family | source pin | release tag | asset |
|---|---|---|---|
| Raspberry Pi | `rpi.commit` (raspberrypi/linux, branch rpi-6.12.y) | `rt-boot-pi-<commit12>-<inputs8>` | `<tag>.tar.gz` + `<tag>.tar.gz.sha256` |
| Orange Pi Prime | `opi.pin` (kernel.org tarball and Armbian image, each with sha256) | `rt-boot-opi-<version>-<inputs8>` | `<tag>.tar.gz` (PREEMPT_RT) and `<tag>-base.tar.gz` (non-RT comparison), each with `.sha256` |

`<inputs8>` is the first 8 hex digits of the sha256 over the git blob ids of the family's
fragments, build and package scripts and `patches/<family>/*.patch`, plus the audio
requirements the build checks (see below). `image/fetch-rt-boot.sh --tag pi|opi` prints the
tag from the checked-out files; `image/fetch-rt-boot.sh pi|opi <out dir>` downloads the asset
with `gh release download` (`GH_TOKEN`), verifies its sha256, unpacks it and runs
`image/check-rt-kernel.sh` on it. `image/check-rt-kernel.sh <boot set dir | kernel dir | config
file>` fails unless every kernel in it is PREEMPT_RT, carries the `-aloop-rt` localversion,
the lockup panics and nf_tables, and prints `release <release> commit <commit> PREEMPT_RT pages <size>`.

`build-rt-kernel.yml` and `build-rt-kernel-opi.yml` compute the tag, skip everything when the
release already has the asset, and otherwise build, publish and fetch the asset back the way
the image build does. `kernel-upstream-report.yml` runs every Monday and only reports (job
summary and a warning annotation) when rpi-6.12.y, the kernel.org 6.18 series or the Armbian
current image moved past the pins. Bumping a pin is a commit that edits `rpi.commit` or
`opi.pin`; the push builds and publishes the new tag.

`uname -v` on a device reads `#<release tag> SMP PREEMPT_RT <commit date>`, so the running kernel
names its release.

## Raspberry Pi, `build-rt-kernel.sh` and `package-rt-boot.sh`

`build-rt-kernel.sh <out dir>` fetches exactly `rpi.commit` (depth 1), applies
`patches/rpi/*.patch` with `git apply`, merges `rt.fragment` and builds one flavor:

- `RPI_KERNEL_FLAVOR=2711` (default): `bcm2711_defconfig`, release `<version>-aloop-rt`, 4K pages,
  plus every Broadcom device tree and overlay. Boots the Pi 3, Zero 2 W, Pi 4 and Pi 5.
- `RPI_KERNEL_FLAVOR=2712`: `bcm2712_defconfig`, release `<version>-aloop-rt-2712`, 16K pages
  (the Pi 5 default). Pi 5 only.

`package-rt-boot.sh <2711 dir> <alpine rpi tarball> <out> <2712 dir>` runs in Alpine 3.20.3 and
lays out the boot set:

| file | kernel |
|---|---|
| `boot/vmlinuz-rpi`, `boot/initramfs-rpi`, `boot/modloop-rpi`, `boot/config-<release>`, `boot/aloop-rt-kernel.release` | bcm2711 |
| `kernel_2712.img`, `boot/initramfs-rpi-2712`, `boot/modloop-rpi-2712`, `boot/config-<release>-2712`, `boot/aloop-rt-kernel-2712.release` | bcm2712 |
| `*.dtb`, `overlays/`, `boot/aloop-rt-kernel.commit` | shared |

Each kernel has its own initramfs and modloop, because each holds the modules of one
release and a Pi 3 or 4 should not download the Pi 5 tree. Alpine's `modloop` service mounts
the modloop file whose `modules/$(uname -r)` exists (SD boot), or the one `modloop=` names
(netboot). The Alpine tarball's sha256 is pinned in `package-rt-boot.sh`.

A Pi 5 boots the 2712 kernel with these lines after Alpine's own `kernel=`/`initramfs` lines
(`usercfg.txt` is included last):

    [pi5]
    kernel=kernel_2712.img
    initramfs boot/initramfs-rpi-2712
    [all]

and, when netbooted, `modloop=…/boot/modloop-rpi-2712` on its command line.

### Patches (`patches/rpi/`)

- `0001-irqchip-bcm2836`: the Pi 3 / Zero 2 W GPU interrupt routing skips non-housekeeping
  cores, so no device interrupt lands on the isolated audio cores 1 and 3.
- `0002-mfd-rp1`, `0003-pinctrl-rp1`: raspberrypi/linux PR 7302 (issue 7301, merged to
  rpi-7.0.y on 2026-04-14), unchanged. RP1 interrupt chips report the effective affinity and
  return `IRQ_SET_MASK_OK_DONE`, so on PREEMPT_RT the irq threads follow `smp_affinity` and
  the Pi 5's RP1 Ethernet, USB and GPIO interrupts can be kept off the audio cores. Both
  apply to the pinned 6.12 commit; a pin that already contains them reports "already applied".

### The prebuilt root

`rt.fragment` and `opi-rt.fragment` build in `SQUASHFS_ZSTD` and `OVERLAY_FS`: the
initramfs mounts the image's prebuilt root (`aloop-root.sqfs`, zstd) read-only under a tmpfs
overlay before any module can load (ADR-148). Both builds fail without them, and
`image/check-rt-kernel.sh` refuses a boot set that lacks them.

### The lean fragment and the modloop's firmware

`rpi-lean.fragment` turns off what nothing on the instrument uses (cameras and TV, virtual
machines, network and cluster file systems, exotic network protocols, PCIe Wi-Fi and Ethernet
cards, SATA, touchscreens, USB gamepads), which roughly halves the modules, and builds in ALSA's
core, I2C and IPv6. Sound, USB audio and MIDI, USB serial, storage and network adapters, HDMI, SPI
panels, Bluetooth and nftables with NAT stay. `select-firmware.sh` copies only the firmware the
remaining modules declare into the modloop, plus `brcm/`, `cypress/` and the regulatory database.

### Lockup detectors

`rt.fragment` adds the soft-lockup detector, the buddy hard-lockup detector, hung-task
detection, each set to panic, `PANIC_ON_OOPS` and `PANIC_TIMEOUT=10` (the command line's
`panic=10` still wins). The build fails if any of them, or nf_tables for the stage firewall,
does not survive `olddefconfig`. The hard-lockup detector is the buddy one: the perf detector
needs pseudo-NMI, which arm64 offers only on GICv3, and the Pi 3 (bcm2836), Pi 4 and Pi 5
(GIC-400, GICv2) have none. With `nohz_full=1,3` the watchdog runs on the housekeeping cores
0 and 2 only (`watchdog_cpumask` default), so the buddy pair is 0 and 2 and the audio cores
get no watchdog timer.

### Audio drivers

The build reads the `boards`, `overlay` and `kconfig` columns of
`config/audio-setups.conf` (or, while that file is absent, the list in
`build-rt-kernel.sh`), always adds the I2S controllers `SND_BCM2835_SOC_I2S` and
`SND_DESIGNWARE_I2S` (RP1), and fails unless every named symbol is `=m` or `=y`, every `=m`
symbol's module is in the installed tree and every named overlay was built. It writes
`audio-coverage` beside the kernel, and `package-rt-boot.sh` fails unless both modloops carry
those modules and `overlays/` the `.dtbo` files. `build-rt-kernel.sh --audio-requirements
pi|opi` prints the list.

## Orange Pi Prime (Allwinner H5), `build-rt-kernel-opi.sh`

The workflow builds the rt and base variants from the kernel.org tarball `opi.pin` names
(sha256 checked) with the base config of the Armbian image `opi.pin` names. The first build
of a new Armbian pin copies that image to the release `armbian-opi-prime-<sha12>` of this
repository, because armbian/community keeps only its newest trunk releases; later builds take
it from there.

- `OPI_VARIANT=rt`: `opi-rt.fragment` (PREEMPT_RT) + `opi-reliability.fragment` +
  `opi-lean.fragment` and `patches/opi/*.patch`. This is the kernel the image ships
  (`<tag>.tar.gz`). The staging r8723bs Wi-Fi driver oopsed under PREEMPT_RT (`rt_spin_lock`
  in `update_bmc_sta` when the AP starts): its station table sat 4 mod 8, and
  `patches/opi/0001` aligns it to 8 bytes (f1f5ba5c). Verified on the board 2026-12-12: no oops
  through boot, 6 AP restarts, a 10-minute soak with 2 gaps (base at 75 C had about 0.8 per second).
- `OPI_VARIANT=base`: `opi-reliability.fragment` + `opi-lean.fragment`, non-RT, kept as the
  comparison kernel (`<tag>-base.tar.gz`). It sets `LOCALVERSION=-current-sunxi64` so the
  Armbian `r8723bs.ko` vermagic matches, and the workflow copies that module in.

What the fragments do:
- `opi-reliability.fragment`: lockup detectors that panic, panic-reboot after 10 s,
  the Sunxi watchdog, and pstore/ramoops for the last kernel messages.
- `opi-lean.fragment`: 100 Hz tick with full dynticks; the boot path, Wi-Fi, USB audio
  and the USB gadget built in; BT, IR, GPU and media off.

Keep the Armbian device tree: the mainline `sun50i-h5-orangepi-prime.dtb` has no SY8106A CPU
regulator, no operating points and one thermal zone. Without them cpufreq does not register
and nothing throttles (the lean kernel reached 102 C). `image/lib-boot-tree.sh` takes only the
kernel and modules from `OPI_RT_KERNEL_DIR`. The staging RTL8723BS driver is still in 6.18
and was removed only in 7.4.

## Boot tuning

`cmdline.txt` carries the isolcpus, nohz_full and rcu_nocbs settings for the audio cores.
`rt-tune.sh` applies IRQ affinity and scheduler tuning at boot.
`snd-usb-audio.conf` is the Pi USB-audio module option; the opi image sets
`snd-usb-audio.lowlatency=0` on its kernel command line instead, because the module is built in.

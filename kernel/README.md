# kernel/ — kernels and boot tuning

## Orange Pi Prime (Allwinner H5), `build-rt-kernel-opi.sh`

The workflow `.github/workflows/build-rt-kernel-opi.yml` builds two variants from
mainline 6.18.64 with the Armbian 6.18.64 sunxi64 config as the base:

- `OPI_VARIANT=base`: `opi-reliability.fragment` + `opi-lean.fragment`. This is
  the kernel the board runs. Artifact `opi-base-kernel`, release `6.18.64-current-sunxi64`.
- `OPI_VARIANT=rt`: adds `opi-rt.fragment` (PREEMPT_RT). Artifact `opi-rt-kernel`.
  Not deployed: it froze about a minute after boot, and it has no Wi-Fi.

What the fragments do:
- `opi-reliability.fragment`: lockup detectors that panic, panic-reboot after 10 s,
  the Sunxi watchdog, and pstore/ramoops for the last kernel messages.
- `opi-lean.fragment`: 100 Hz tick with full dynticks; the boot path, Wi-Fi, USB audio
  and the USB gadget built in; BT, IR, GPU and media off.

Two rules the image build depends on:
- **Keep the Armbian device tree.** The mainline `sun50i-h5-orangepi-prime.dtb` has no
  SY8106A CPU regulator, no operating points and one thermal zone. Without them
  cpufreq does not register and nothing throttles (the lean kernel reached 102 C).
  `image/lib-boot-tree.sh` takes only the kernel and modules from
  `OPI_RT_KERNEL_DIR`.
- **Wi-Fi comes from the Armbian module in the base variant.** The 6.18.64 tree does have the RTL8723BS driver (`CONFIG_RTL8723BS`); the base variant still reuses the verified Armbian build.
  The base variant sets `LOCALVERSION=-current-sunxi64` so the Armbian
  `r8723bs.ko` vermagic matches, and the workflow copies that module in. The RT
  variant builds its own r8723bs.ko from the same tree (`CONFIG_RTL8723BS=m` in
  `opi-lean.fragment`); its vermagic matches the RT kernel. The staging driver is still
  in 6.18.64 and was removed only in 7.4.

## Pi 4 PREEMPT_RT

`build-rt-kernel.sh` and `rt.fragment` build the Raspberry Pi kernel (bcm2711) with
the RT config.

## Boot tuning

`cmdline.txt` carries the isolcpus, nohz_full and rcu_nocbs settings for the audio cores.
`rt-tune.sh` applies IRQ affinity and scheduler tuning at boot.
`snd-usb-audio.conf` is the Pi USB-audio module option; the opi image sets
`snd-usb-audio.lowlatency=0` on its kernel command line instead, because the module is built in.

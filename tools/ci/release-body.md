Automatically rebuilt SD card images on every green pipeline run on `main`.
Commit: COMMIT_SHA

## Flash it

Download the asset for your board from this release:

| Board | Raw image (write with a flasher) | SD-card zip (format + extract) |
|-------|----------------------------------|--------------------------------|
| pi4 (also CM4) | `aloop-pi4.img.gz` | `aloop-pi4-sdcard.zip` |
| pi-zero2 (Zero 2 W with the Codec Zero HAT) | `aloop-pi-zero2.img.gz` | `aloop-pi-zero2-sdcard.zip` |
| pi3 | `aloop-pi3.img.gz` | `aloop-pi3-sdcard.zip` |
| pi5 | `aloop-pi5.img.gz` | `aloop-pi5-sdcard.zip` |

Orange Pi Prime (Allwinner H5): `aloop-opi-prime.img.gz`, rebuilt with the
same commit and the PREEMPT_RT kernel. Raw `dd`-able only (raw U-Boot sectors
+ an ext4 root partition, not one FAT partition, so no SD-card zip).

### Raw image

```sh
gunzip -k aloop-pi4.img.gz
sudo dd if=aloop-pi4.img of=/dev/sdX bs=4M conv=fsync
sync
```

Check the device with `lsblk` first — `dd` erases it. Raspberry Pi
Imager ("Use custom image") and balenaEtcher work too.

Each image picks its sound card from `audio-setup.txt` on the boot
partition (`auto`, `usb`, `codec-zero`, `pcm5102` and the other rows
of `config/audio-setups.conf`); see `docs/FLASHING.md`.

### SD-card zip (pi3 / pi4 / pi5 / pi-zero2)

Format the card **FAT32**, then extract the zip's contents into its
root. The zip is the complete boot partition (firmware + kernel +
DTBs + the prebuilt root `aloop-root.sqfs` + `aloop.apkovl.tar.gz`
+ config), ready to boot.

Full procedure, first-boot checks and the zero-reflash netboot
alternative: repository `docs/FLASHING.md`.

## Build

```json
ALOOP_BUILD
```

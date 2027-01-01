# Status displays (ADR-053)

Plug in a screen and aloop shows what the looper is doing; no setting is needed
for the common parts. Every screen answers the same questions in the same order,
most important first:

1. **What is happening now**: `REC7` (recording looper 7), `PLAY`, `STOP`
   (loops recorded, none playing) or `EMPTY`. While a build runs it is `DROP` and the
   bars that are left from the ninth on (`DROP3`).
2. **Where in the phrase**: beat `3/8` (or seconds while the first take is being
   recorded, before a tempo exists) and the tempo in BPM.
3. **Anything wrong**: one alert replaces the lowest line while it lasts.
   In priority order: `NO AUDIO` (the audio clock stopped for 1 s), `MEMORY FULL`
   (sample pool exhausted in the last 10 s or under 5 % free), `XRUN n` (a dropout
   in the last 5 s), `CPU n%` (90 % or more), `LINK LOST` (the last Link peer went
   away in the last 10 s).
4. **The loopers**: one cell per looper, in the APC grid's layout on screens that
   have room.
5. **Modes**: FX bank, `MUTE` when the audience output is gated (shift-sus),
   granulator, synth, SHIFT, inputs set to passthrough (`1:THRU`), the quantise
   list (`ALL` = accept-all-beats), USB recording, Link peers.

Everything comes from the same telemetry snapshot the UDP status reply uses. Each
screen runs on its own thread on the control core, below the MIDI, clock and audio
threads (`SCHED_FIFO` 5; nice 10 until its first picture is up). A screen that
fails or is unplugged stops its thread, and the next scan (every 3 s) picks it up
again; HDMI plugs are also seen from the kernel's own event, so a monitor can be
plugged in after boot. The audio thread only compares a few values a block and wakes
the screens when one changed; no audio latency is added.

## When a beat reaches the screen (ADR-154)

A screen has no frame rate. It draws when something it shows changed, and for the
beat it knows the time in advance: the telemetry carries the moment the listener
hears a block, and the master phase at that moment, so the time of every coming beat
is known.

- **HDMI**: the picture is drawn for the refresh it will be lit in and swapped with a
  page flip, so a beat is on screen at the refresh nearest to the sound: within half a
  refresh, 8.3 ms at 60 Hz. Only the regions that changed are drawn, and a still
  picture is not sent again.
- **Character LCDs and OLEDs**: the beat's few bytes are sent ahead by the time they
  take on the wire, on their own; anything else that changed follows them.
- **The beat flash**: each beat lights its segment white for up to 120 ms (a lamp
  character or box on the small screens). Meters, loop progress, CPU and memory move
  when the flash ends, so they never delay a beat.
- **A press or any other change** (recording, play, mute, effects, peers, tempo) wakes
  the screens at once. Between beats and changes they sleep.
- **Stopped or empty**: a screen looks once a second, or four times a second while an
  input or output meter is up. A stopped phrase shows its length without a running beat
  (`-/8`), unless a Link peer is playing along.
- **With Link peers and no loop** the screens show Link's beat, as a metronome.

Monitors and televisions add a delay of their own that Linux cannot read. Set
`display_lag_ms` to it and the picture is drawn that much earlier; "game mode" on a
television makes the delay small in the first place.

## Supported screens

| Screen | Connection | Detected by | Size | Refresh |
|---|---|---|---|---|
| HDMI monitor or any Linux framebuffer screen | KMS (`/dev/dri/card*`), else `/dev/fb0` | a DRM connector reads `connected`, or there is only a framebuffer | 320x180 GUI scaled up by a whole number (x4 at 720p, x6 at 1080p, x2 on an 800x480 panel) and centred; a 4K monitor is driven at 1080p60 | page flip at the refresh of the beat; other changes at the next refresh; changed regions only |
| SSD1306 OLED | I2C `0x3C`/`0x3D` | answers on `/dev/i2c-1` | 128x64, or 128x32 with `oled_height = 32` | beat on time, other changes at once, changed columns only |
| SH1106 OLED (most 1.3" modules) | I2C `0x3C`/`0x3D` | as above, with `oled = sh1106` | 128x64 | as above |
| HD44780 character LCD with a PCF8574 I2C backpack | I2C `0x27`/`0x3F` | answers on `/dev/i2c-1` | 16x2 default, `lcd_size = 20x4` (also 20x2, 16x4, 40x2) | as above, changed characters only |
| Crystalfontz CFA533, CFA631, CFA633, CFA635 (and the packet-protocol CFA735/835 in text) | USB (`ttyACM`/`ttyUSB`) | USB vendor `223b`; size read from the module's version reply | 16x2, 20x2, 20x4 | as above, one packet per changed span, each acknowledged |
| Matrix Orbital LK/VK series and compatible USB/serial LCDs | serial, 19200 baud (`matrix_orbital_baud` raises it) | `matrix_orbital = /dev/ttyUSB0` | `lcd_size` | as above, changed characters only |

The Pi's I2C bus is on GPIO 2 (SDA, pin 3) and GPIO 3 (SCL, pin 5) and is
enabled by the image (`dtparam=i2c_arm=on`, `i2c-dev` loaded at boot). Power OLEDs
from 3.3 V. Many PCF8574 LCD backpacks pull SDA/SCL up to 5 V. Power those from
5 V only if the backpack's pull-ups are removed or a level shifter is fitted.

The Pi images load `vc4-kms-v3d`, which gives the GUI refresh times and page flips.
Without a DRM driver the GUI uses `/dev/fb0`, which has neither. The GUI takes the
screen from the console, so the login prompt does not draw over it.

## What each screen looks like

The HDMI GUI. The header shows state, beat and tempo; the beat strip has the
playhead; the looper grid sits in the APC's layout (looper 1 bottom-left, colour
and level thresholds as on the pads); the panel holds the FX bank, modes, inputs
and in/out meters; the footer has CPU, xruns, free pool memory, Link peers and
the number of loops:

![HDMI GUI while performing](display/gui-performing.png)

An alert takes the beat strip until it clears:

![HDMI GUI with an xrun alert](display/gui-xrun-alert.png)

OLED 128x64 and 128x32 (the 32-pixel screen drops the looper cells):

![OLED layouts](display/oled.png)

Character LCDs (`#` is a full block, `o` a hollow box for a stopped loop, digits
are partial bar cells; these are custom characters on the screen):

```
16x2                 20x4
|REC7  3/8  121.4|   |REC7  3/8      121.4|
|##---- CLOUD    |   |######3-------------|
                     |###o##R.............|
                     |CLOUD 2:THRU L2     |
```

On a 20x4 the third line has one character per looper (1-20): `R` recording
(blinking), full block playing, hollow box stopped, `.` empty.

## Settings (`/etc/aloop.conf`, `[display]`)

| Key | Default | Meaning |
|---|---|---|
| `display` | `auto` | `off` disables every screen |
| `lcd_size` | `16x2` | HD44780 and Matrix Orbital size (`COLSxROWS`) |
| `oled` | `ssd1306` | `sh1106` for 1.3" modules (132-column RAM) |
| `oled_height` | `64` | `32` for 128x32 modules |
| `matrix_orbital` | unset | serial device of a Matrix Orbital-compatible LCD |
| `display_i2c_bus` | `/dev/i2c-1` | I2C bus to scan |
| `display_fb` | `/dev/fb0` | the GUI: KMS first, then this framebuffer; another path uses only that framebuffer; `off` skips it |
| `display_lag_ms` | `0` | the monitor's own delay; the picture is drawn this much earlier |
| `matrix_orbital_baud` | unset | `38400`, `57600` or `115200`: raise a Matrix Orbital from 19200 |

`matrix_orbital_baud` writes to the module: Matrix Orbital's VK162-12 manual says the
speed is remembered after power-off, so other software must then open it at the new
speed. The codes for 19200, 38400 and 57600 are from the LK202-25 datasheet; the one
for 115200 (`0x08`) is not confirmed by a manual we have. aloop asks the module for
its type to find its speed, which the LK204-25 manual says that model does not answer;
such a module stays at 19200. Without the key aloop sends no speed query and no speed change. Beats
are on time at 19200 too; a higher speed only shortens the other updates.

Only the four I2C addresses above are probed, so GPIO expanders at
`0x20`-`0x26` are never written to. Only USB serial devices with the Crystalfontz
vendor id are opened without a setting.

## Measuring beat to screen

`.github/workflows/display-beat.yml` runs the display code against emulated panels (a
pty that takes 10 bits a byte at the set speed, an I2C bus at 100 kHz) and against a
virtual KMS display (`vkms`) in a VM, and compares the time each beat is shown with the
time it is heard, with a loop playing, stopped and with nothing recorded, for the old
quarter frame rate, the polling version and the current code. It measures aloop, not the
glass.

On hardware (a Pi 4 and a Pi 5 on HDMI, and a Matrix Orbital on either), put a light sensor (a small solar cell or a photodiode on a jack plug) on
the beat strip or the panel's beat digit and record it on one input of an interface,
with aloop's output on the other. Record two bars of a loop with a click on every beat,
let it play for a minute, and measure from each click to the light's edge:

1. Read the `[display]` line in `/var/log/aloop.log`: on HDMI it must name
   `/dev/dri/card*`, a refresh rate and `page flips`.
2. The spread of the offsets is aloop's: at most one refresh (16.7 ms at 60 Hz) on
   HDMI. A constant offset is the screen's own delay; put it in `display_lag_ms` and
   measure again.
3. Cost: read `schedstat` and `voluntary_ctxt_switches` of the `aloop-display` threads
   (`grep -l aloop-display /proc/$(pidof aloop | cut -d' ' -f1)/task/*/comm`) a minute
   apart, playing, stopped and empty. At 127 bpm expect about 5 wakeups a second playing
   and 1 to 2 otherwise, on HDMI and on the Matrix Orbital.
4. Audio: `xruns` in the status reply must not rise over ten minutes with the screen
   plugged in, nor while it is unplugged and plugged in again five times.

## Checking the layouts without hardware

The `display` checks in `test/CMakeLists.txt` render every layout for four scenarios
(empty, first take, performing, xrun alert) and checks the byte streams each
protocol sends (`tools/display-render/`). The font is X11 misc-fixed 5x7 and 6x13
bold (public domain), regenerated with `tools/display-render/gen_font.py`.

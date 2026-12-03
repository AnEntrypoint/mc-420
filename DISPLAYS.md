# Status displays (ADR-053)

Plug in a screen and aloop shows what the looper is doing; no setting is needed
for the common parts. Every screen answers the same questions in the same order,
most important first:

1. **What is happening now**: `REC7` (recording looper 7), `PLAY`, `STOP`
   (loops recorded, none playing) or `EMPTY`.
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
screen runs on its own low-priority thread on the control core. A screen that
fails or is unplugged stops its thread, and the next scan (every 3 s) picks it up
again. While nothing is recorded or playing, no alert is up and the meters are
quiet, every screen refreshes at a third of its rate. Nothing runs on the audio
thread and no audio latency is added.

## Supported screens

| Screen | Connection | Detected by | Size | Refresh |
|---|---|---|---|---|
| HDMI monitor or any Linux framebuffer screen | `/dev/fb0` | the device exists and a DRM connector reads `connected` (or there are no DRM connectors) | 320x180 GUI scaled up by a whole number (x4 at 720p, x6 at 1080p, x12 at 4K, x2 on an 800x480 panel) and centred | 30 fps, changed 16x12 tiles only |
| SSD1306 OLED | I2C `0x3C`/`0x3D` | answers on `/dev/i2c-1` | 128x64, or 128x32 with `oled_height = 32` | 20 fps, changed columns only |
| SH1106 OLED (most 1.3" modules) | I2C `0x3C`/`0x3D` | as above, with `oled = sh1106` | 128x64 | 20 fps |
| HD44780 character LCD with a PCF8574 I2C backpack | I2C `0x27`/`0x3F` | answers on `/dev/i2c-1` | 16x2 default, `lcd_size = 20x4` (also 20x2, 16x4, 40x2) | 8 fps, changed characters only |
| Crystalfontz CFA533, CFA631, CFA633, CFA635 (and the packet-protocol CFA735/835 in text) | USB (`ttyACM`/`ttyUSB`) | USB vendor `223b`; size read from the module's version reply | 16x2, 20x2, 20x4 | 8 fps, one packet per changed span, each acknowledged |
| Matrix Orbital LK/VK series and compatible USB/serial LCDs | serial, 19200 baud | `matrix_orbital = /dev/ttyUSB0` | `lcd_size` | 8 fps |

The Pi's I2C bus is on GPIO 2 (SDA, pin 3) and GPIO 3 (SCL, pin 5) and is
enabled by the image (`dtparam=i2c_arm=on`, `i2c-dev` loaded at boot). Power OLEDs
from 3.3 V. Many PCF8574 LCD backpacks pull SDA/SCL up to 5 V. Power those from
5 V only if the backpack's pull-ups are removed or a level shifter is fitted.

Plug an HDMI monitor in before boot: the framebuffer is sized when the Pi
starts. The GUI switches the console to graphics mode, so the login prompt does
not draw over it.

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
|##---- LOFI GRAN|   |######3-------------|
                     |###o##R.............|
                     |LOFI GRAN 2:THRU L2 |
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
| `display_fb` | `/dev/fb0` | framebuffer for the GUI, `off` to skip it |

Only the four I2C addresses above are probed, so GPIO expanders at
`0x20`-`0x26` are never written to. Only USB serial devices with the Crystalfontz
vendor id are opened without a setting.

## Checking the layouts without hardware

`.github/workflows/display-render.yml` renders every layout for four scenarios
(empty, first take, performing, xrun alert) and checks the byte streams each
protocol sends (`tools/display-render/`). The font is X11 misc-fixed 5x7 and 6x13
bold (public domain), regenerated with `tools/display-render/gen_font.py`.

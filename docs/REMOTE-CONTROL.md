# Remote control — reboot + log-tail over the network

aloop ports two of looper's dev-tooling conveniences — remote reboot and
live log streaming — adapted for aloop's Linux/Alpine architecture. See
`src/control/remote_control.h`/`.cpp` for the device side and
`image/aloop-reboot.js`/`image/aloop-logtail.js` for the host side.

## Why not looper's protocol unchanged

looper's UDP `REBOOT` (port 4444) and syslog capture (port 514) are:
- **Unauthenticated** — a bare 6-byte `"REBOOT"` string reboots the Pi from
  anyone on the LAN. aloop requires a shared-secret token instead.
- **Bare-metal-specific** — looper's firmware has no OS, so a UDP packet sets
  a flag another core polls to perform the reboot, and syslog is a hand-rolled
  UDP protocol because there's no real filesystem to log to. aloop **is**
  Linux: `reboot(2)` is a real syscall, and aloop's log is already a real file
  (`/var/log/aloop.log`, via OpenRC's `output_log`/`error_log`).

## Wire only

The image's stage firewall drops `udp/4446` and SSH arriving on `wlan0` (ADR-117).
The verbs work over Ethernet and loopback; a phone on the open ticker AP cannot reboot
the instrument or inject MIDI through them (`tcp/9401` asks a Wi-Fi client for the
token instead). `wifi_control_ports = open` under `[wifi]` in `aloop.conf` reopens `udp/4446`; SSH
stays wire only.

## The password

Every MC-420 comes with the password **mc420**, for the login as root over the cable and for the
portal's **Access** page. It is published, so change it: Access page, **Change password**, at least 8
characters. The change counts at once and stays over restarts and over updates that leave
`aloop-portal/` on the boot card (`password` in it holds a salted hash). A card written anew as a raw
image starts with mc420 again. Without a boot card a change lasts until power-off.

On the open Wi-Fi, what you type is encrypted: somebody who only listens cannot read it. This does
not cover somebody who puts a device of their own between your phone and the MC-420, for example a
second Wi-Fi with the same name: they could read the password. To avoid that, change it over the
cable: connect a computer with a network cable and open `http://<address of the MC-420>/#access`.
That browser has to be paired too.

Forgotten? **Forgot it** on the Access page sets mc420 again once you hold the blinking pad on the
controller for three seconds and let go. Without a controller, delete `aloop-portal/password` from the card. Loops, saved sets and
settings stay either way (ADR-177).

## The token

No token is shipped. On its first start each device makes its own (128 random bits) and keeps it
beside the portal's pairings on its boot card, mode 600 (`aloop-portal/remote-token`; a FAT card
stores no modes, but only root can read it). A device without a boot card, as when netbooted, makes a
new one at every start. The portal's **Access** page shows it to paired browsers, and **New token**
replaces it: the old one stops working at once, without a restart. It is never logged.

To set your own, or to close `udp/4446` and refuse Wi-Fi on `tcp/9401`, edit `aloop.conf` and restart:

```
[remote]
token = your-own-secret
```

An empty `token =` switches it off. A device that still has the token which used to be published in
this repository makes its own instead (`src/storage/remote_token.h` knows it by its hash).

Anyone who knows the token can reboot the device over the wire. Treat it like a password. For the
tools below, `node tools/pi-lane/device-token.js --host=<ip> -- <command>` reads it from the device
over SSH and hands it over as `PI_TOKEN`, so it never appears on a command line or in a log.

## Protocol (udp/4446)

Three verbs. `REBOOT` and `LOGTAIL` take `<VERB>:<token>` as the UDP payload;
`MIDI` takes `MIDI:<token>:<hex bytes>`:

- **`REBOOT:<token>`** — `sync()`s the filesystem, then calls `reboot(2)`
  (`RB_AUTOBOOT`). No reply (the device reboots). Needs `CAP_SYS_BOOT` — the
  diskless boot runs `aloop` as root, so this is satisfied by default.
- **`LOGTAIL:<token>`** — replies with whatever bytes have been appended to
  `/var/log/aloop.log` since the *previous* `LOGTAIL` request from any
  client (one shared read offset per process lifetime, not per-client — a
  deliberate simplification matching looper's single-dev-host assumption).
  The **first** `LOGTAIL` call after boot establishes a baseline at
  end-of-file and returns nothing — a freshly-connecting client sees only
  new lines going forward, like `tail -f`, not the whole boot history like
  `cat`. Capped at 4096 bytes per reply (poll more often for a busy log).
- **`MIDI:<token>:<hex bytes>`** — queues raw MIDI bytes into the controller
  input path, the same parser and dispatch as the injection socket on
  `tcp/9401`. Bytes are two-digit hex separated by spaces; the first byte must
  be a status (0x80 or more); at most 128 bytes per datagram. Replies `OK <n>`
  when queued, or `ERR <reason>` with `hex`, `status`, `empty`, `size` or
  `full`. A bad token gets no reply. The MIDI loop drains the queue on its next
  wake, so delivery takes up to 100 ms.
  What a sender holds is let go when it has sent no `MIDI` datagram for two seconds. To hold for longer,
  send `MIDI:<token>:FE` (active sensing) every half second; `press` in `image/aloop-midi.js` does so.

`tcp/9401` serves one client at a time, the newest one. A newcomer over Wi-Fi takes over from a client
that is already heard only once it has sent the token; until then, and if it sends a wrong one, the
client in place stays.

A client of `tcp/9401` needs no such sign. The device asks a silent client's kernel once a second
whether it is still there; a client whose link is gone lets go of everything it holds after about three
seconds, and a client that is there may hold for as long as it likes.

### Pressing a pad from the host

A note-on followed by a note-off is two datagrams. Each gets an `OK` reply
before the next is sent:

```
MIDI:<token>:90 3C 7F     -> OK 3    note-on, note 60, velocity 127, channel 0
MIDI:<token>:80 3C 00     -> OK 3    note-off, note 60
```

Use the note the controller sends for the pad (`docs/CONTROLLERS.md`). The
host script does this with a hold time:

```sh
node image/aloop-midi.js --host <ip> --token <secret> press 60 100
node image/aloop-midi.js --host <ip> --token <secret> raw 90 3C 7F
```

Telemetry's existing `udp/4445` (`src/control/telemetry.cpp`) is deliberately
**not** reused for this — its "any packet gets a status reply" semantics must
never be confused with a destructive verb like reboot.

## Host-side scripts

```sh
node image/aloop-reboot.js  --host 192.168.137.132 --token <secret>
node image/aloop-logtail.js --host 192.168.137.132 --token <secret>
node image/aloop-midi.js  --host 192.168.137.132 --token <secret> press 60 100
```

Or via env vars: `PI_HOST`, `PI_PORT`, `PI_TOKEN`, `PI_LOGTAIL_INTERVAL`
(logtail poll interval, default 1000ms).

`aloop-logtail.js` highlights lines matching `panic|crash|kernel panic|fatal`
(case-insensitive) with a `!!!` prefix, the same live-visibility looper's
`syslog-listener.js`/`tftp-server.js` gave during dev.

## What was already there — no new mechanism needed

- **Crash-loop recovery** (looper's `dev-server.js` restarts a crashed child
  2s after exit, forever): aloop's `etc/init.d/aloop` OpenRC service runs under
  supervise-daemon, which starts a dead aloop again at once (5 starts in 60 s,
  then the hardware watchdog resets the board), and aloop ends itself when its
  audio loop stops for 2 s (ADR-116) — the same guarantee, at the
  service-supervisor level instead of a Node wrapper.
- **Status query** (looper's `pi-debug.js` sends `STATUS` to udp/4445):
  `src/control/telemetry.cpp`'s `Telemetry::publish()` already answers *any*
  UDP packet on `udp/4445` with the full status JSON, and also writes
  `/run/aloop/status.json` for local `curl`/shell inspection.
- **Serial console capture** (looper's `otg-monitor.js`, Windows-COM-port
  specific): not ported as a new script — `docs/NETBOOT.md`'s debug-boot
  section already documents the serial-console procedure for aloop's specific
  hardware (`dwc2`/`enable_uart=1`), and `otg-monitor.js`'s hardcoded `COM11`
  + `pnputil` phantom-device-clearing logic is machine-specific enough that a
  generic port would need per-machine configuration anyway.

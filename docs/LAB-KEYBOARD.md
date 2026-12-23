# The lab keyboard: an emulated SMK-37 on a real MC-420

An emulated keyboard, or a script, joins the MC-420 as one more Bluetooth keyboard. Its packets go through the same reader, the same de-jitter
timeline, the same guard and the same link as a real one (`BleMidiCentral`, `src/control/ble_midi_central.h`), and the lights and the screen leave
through the same outbox, one packet per connection interval. Left out: the radio itself, the GATT exchange and the encryption.

It is for the lab. It is shut unless `/run/aloop/lab-keyboard` exists, which is memory and gone at power-off. It listens on 127.0.0.1 only, so it is
reached through SSH and never from a network, and it always asks for the device's remote token. Removing the file ends a running link within a second.

    ssh root@<mc-420> touch /run/aloop/lab-keyboard
    ssh -N -L 9402:127.0.0.1:9402 root@<mc-420>
    LAB_TOKEN=<token> tools/lab-keyboard/lab_link.py --seconds 10 script.txt

## The connection

TCP port 9402, with Nagle's delay off (TCP_NODELAY) on the calling side.

1. The caller sends `<token>\n` and `link <interval> <mtu> <name>\n`: the interval in steps of 1.25 ms from 6 to 40, the ATT MTU from 23 to 517,
   a name of up to 40 characters, which picks the profile as the advertised name does.
2. The MC-420 answers `ok <interval in microseconds> <largest packet>\n`, or closes.
3. From then on both sides send frames: two bytes of length, high byte first, and one Bluetooth MIDI packet exactly as the value of one
   notification or write, with its header and timestamps. Presses are stamped when they are made; the stamps are used.

Closing the connection is a lost link. A second caller replaces the first. A caller that does not read is dropped.
A delay or loss of the radio is the caller's to act out: Bluetooth repeats a packet until it arrives or the link is lost, so a packet can be late
and a link can drop, but no single packet goes missing.

It plays the same loops as the player's own keyboard. On a device somebody plays, it is not used.

`joint.py` is a whole keyboard, `reference_keyboard.py`, written from docs/SMK37-LINK.md alone. It plays takes, mutes, erases, undo and random gestures over a
good and a poor link, loses the link in a take, restarts the keyboard and the MC-420, and compares its screen with the engine's status. It prints the
time from a press to its light. `joint.sh` runs it in Actions against the real program on simulated sound cards (`wifi-clock.yml`). On a device it
stops at once if there are loops.

`lab_link.py` plays lines of `milliseconds hex` and counts the messages, packets and bytes that come back, by kind, and the time from a message to
the first light or screen message after it. `test/lab-keyboard` tests the door, the token, split frames and a lost link over real sockets.

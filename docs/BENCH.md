# The Pi bench

`tools/pi-window/bench.cjs` runs the hardware steps of queue items 15 to 20 on a Pi 4 one after the other, without anybody at the desk, and writes one report. It has passed against a simulated MC-420 only; it has not yet run on a real one.

```sh
node tools/pi-window/bench.cjs
node tools/pi-window/bench.cjs --run --out=<new directory>
node tools/pi-window/bench.cjs --run --out=<new directory> --only=trip,first-loop
node tools/pi-window/bench.cjs --run --out=<new directory> --restarts=board --boots=5
```

The first line only lists the steps. Nothing is sent to the MC-420 without `--run`.

| Option | Meaning |
|---|---|
| `--only=a,b`, `--skip=a,b` | pick steps by id |
| `--restarts=none` | the default: no step may stop the sound |
| `--restarts=aloop` | also the steps that stop the sound for 1 to 20 s |
| `--restarts=board` | also the restart of the board, 45 s of silence each; `--boots=n` repeats it |
| `--commit=<sha>` | the commit the running binary must name |
| `--kernel=<release>` | the kernel that must run |
| `--helpers=<directory>` | the unpacked `pi-lane-helpers` artifact, which `cycles` needs |
| `--lock=held` | the session that starts it already holds the Pi lock |
| `--idle=<seconds>` | how long nobody may have played before it starts, 60 by default |

## Before a run

- Take nothing else to the board: the run holds the Pi lock as `mc-420-bench` and refuses to start when somebody else has it.
- The EP-40 may stay on. Before each step, and again after every restart of aloop, the bench stops it through the start/stop pad, waits until the clock says so and listens to the input for 3 s; a step that plays or restarts reads NOT_MEASURED when it still hears -40 dBFS or more. Only `trip-after` asks for the EP-40 to be turned down by hand.
- An output of 0.35 of full scale (-9 dBFS) ends any step that plays. The loops hold one dark note between them.
- The Scarlett must hear the output of the MC-420 for `trip`, `page`, `first-loop` and `trip-after`.

## Steps

| Id | Item | Minutes | Sound | Passes when |
|---|---|---|---|---|
| build | 20 | 1 | none | the status names the commit of the binary that runs |
| start | 18 | 1 | none | our kernel, the prebuilt root, the first audio block on time, no failed firmware or crashed service |
| devices | 18 | 1 | none | USB sound, USB MIDI, Wi-Fi, Bluetooth and graphics are there |
| irq | 15 | 1 | none | the USB interrupt threads run at 90, off the audio cores |
| firewall | 15 | 1 | none | the rules against SSH and reboot over Wi-Fi are loaded and a token exists |
| portal-idle | 16 | 1 | none | the page server never wakes with no page open |
| display-still | 17 | 1 | none | the display threads hardly wake with nothing playing |
| trip | 19 | 1 | quiet | a synth key sounds 5.5 to 8 ms after it was sent (8 to 10.6 before the synth went to two blocks ahead) |
| page | 16 | 12 | quiet | a page open for ten minutes costs no xrun, and its beat is within 20 ms of the sound |
| first-loop | 19 | 1 | quiet | first loops start and end within 3 ms of the presses |
| display-playing | 17 | 2 | quiet | the display threads wake for beats and changes only |
| wifi | 19 | 3 | quiet | the KO clock loses no pulse with Wi-Fi off, coming up and dropping |
| cycles | 20 | 4 | quiet | cycles and instructions a block are read, and the powersave check turns red |
| hour | 19 | 51 | quiet | no xrun, late block or lost sample over an hour of play, the ten minutes of `page` included |
| trip-after | 19 | 1 | quiet | the round trip is within 1 ms of the first one |
| input-level | 46 | 1 | soft | with the EP-40 playing, input 2 goes to -12 and -6 dB by its pad and a knob, is heard to, and comes back to 0 dB |
| sender-lost | 47 | 1 | quiet | a sender that vanishes while it holds the cut is let go within 3.6 s and the loop is heard again |
| ko-start | 44 | 3 | silent 1 s, four times | the EP-40, standing still before each, starts within 2 ms of the press that ends a first loop, its first hit comes at most 60 ms after it, and from the second beat it is on the grid; only when it is named |
| full-load | 50 | 20 | quiet | twenty loops with a volume effect on each, every station part and eight-note chords for ten minutes: no xrun and no late synth block, the synth still two blocks ahead, and CLEAR ALL bends the sound less than 3 dB above the 3 s before it; says load, heat and the synth's time to spare; only when it is named |
| ko-sync | 50 | 13 | silent 1 s | with a loop under each volume effect the EP-40 drifts at most 1 ms from the loop in ten minutes, and 95 % of the beats stay within 3 ms; only when it is named |
| crash | 15 | 1 | silent 1 s | after `kill -9` the sound and the loops come back |
| hung | 15 | 1 | silent 5 s | after `kill -STOP` the health check replaces aloop |
| replug | 19 | 1 | silent 5 s | the sound card is switched off for 3 s and comes back |
| service-stop | 15 | 1 | silent 20 s | a service stop of 18 s resets nothing and empties the pool |
| loop-dials | 51 | 8 | quiet | by sound through the Scarlett: each of the seven dials of a held loop on twenty loops, for the whole loop and as moves that repeat the same in twelve passes; CLEAR ALL without a click; only when it is named |
| loop-undo | 51 | 4 | quiet | a long loop over a short one is erased and undone and is back within 3 ms of its place and as loud, with and without FROM THE TOP, with no click; only when it is named |
| smk-link | 60 | 8 | restarts aloop | an emulated SMK-420 on the lab door plays takes, mutes, erases, undo and random gestures over a good and a poor link and loses it in a take: its screen and the status agree; only when it is named |
| cable-out | 60 | 1 | none | the network cable is down for 10 s: the sound runs on with no xrun; only when it is named |
| power-cut | 60 | 2 | silent 45 s | the board is reset without a shutdown, after a sync: sound back in 60 s, inputs, synth and loops as after the start before; only when it is named |
| boot | 18 | 2 each | silent 45 s | the board is back in 60 s with no xrun or reopened stream |

All of them take 90 minutes, 84 without the steps that stop the sound.

## The short session after a new image

```sh
node tools/pi-window/bench.cjs --run --out=<new directory> --restarts=board --only=boot,build,trip,input-level,sender-lost,ko-start,start-depth,replug,crash,late-blocks
```

The steps run in the order they are named, about 24 minutes with the quiet minute before the first. The player can have the MC-420 back after `crash`, about 13 minutes in: `late-blocks` only listens to the status and may be left to another time.

| Step | Minutes | What is heard |
|---|---|---|
| quiet minute | 1 | nothing |
| boot | 2 | 35 s of silence while the board starts with the new image |
| build | 0.1 | nothing |
| trip | 1 | the EP-40 stops if it plays; then about 35 short high notes, quiet, one a second |
| input-level | 0.5 | the EP-40 plays its pattern for about 16 s, first at a quarter and then at half its usual level, and stops |
| sender-lost | 0.7 | one soft low note in a loop; it is silent for about 9 s and comes back by itself |
| ko-start | 2 | four times: the sound is away for about 2 s, then the EP-40 starts its pattern at a quarter of its usual level beside one short high note a loop, for about 13 s |
| start-depth | 3 | nothing to hear; the sound is away for about 2 s, five times |
| replug | 0.5 | the sound is away for 3 to 4 s |
| crash | 0.5 | one soft low note in a loop, two silent loops beside it, a gap of about 0.5 s, the note again; the EP-40 may sound for a second or two |
| late-blocks | 9 | nothing; Wi-Fi comes up near the end |

`ko-start` restarts aloop before each of its four takes, because only then the EP-40 stands still before the first loop. In the takes of image 7aeca76a it needed 28 to 59 ms from the Start to its first hit, and two of nine Starts left up to 12.5 ms late (archive#ko-start-three-ways-pi4-2026-12-23); 8a0df553 sends the Start with the press.

`sender-lost` holds DUB and STOP ALL over tcp/9401 and then lets the MC-420 drop what comes from that one connection for at most 8 s; the rule (table `aloop_bench`) goes when the part ends, also when it is cut short. A phone on the page takes the other way and needs a paired phone: hold the cut on its page and walk out of range.

Every output above 0.35 of full scale ends a step that plays. Afterwards the EP-40 is held stopped until aloop starts again or its start/stop pad is pressed.

## Every night

`node tools/pi-window/night.cjs --out=<new directory>` plays every step one after the other, each as its own run of the bench. A recording that lost audio is taken again, at most twice, once the computer is quiet. Somebody who plays ends the night. It writes `night-<date>.jsonl`, one line for each function of `tools/proofs/functions.tsv`; copied to `docs/proofs/lab/` and committed, the proof page shows it. No check there has a planted fault on the device, so a function that passes shows as "played right", never as proven.

## Load and heat

```sh
sh tools/pi-window/load-heat.sh <new directory> --helpers=<directory with power-sampler and pmu-blocks>
```

About eight minutes, for use inside a session that already holds the Pi lock: it takes none and releases none. As a step of the bench it is called `load-heat` and runs only when it is named with `--only`.

1. Idle for 60 s.
2. Four loops, six held synth notes struck again every 4 s, and every part of BUILD and CLOUD running on both layers, for five minutes. Only the first loop holds a note and the synth's CUTOFF stands at 0.25, because four loops of the plain synth reached 0.32 of full scale by themselves. After the loops and after each page of dials it prints the loudest output.
3. Everything is put back and read back, then idle for 60 s.

It prints median, 95th percentile and worst of each phase for the busy share of cores 1 and 3 (the threads of aloop pinned there, from `/proc/<pid>/task/<tid>/stat`), temperature, ARM clock, xruns, silent USB gaps, late synth blocks and voices shed. The clocks show the 5th percentile and the lowest. What the board did not give reads NOT MEASURED. Without `--helpers` the ARM clock is only the one the kernel set, which hides a firmware limit.

Not at the top: the shared filter and KEYS stay at rest, because they silence the sound or take the keys from the synth; NOISE and DRIVE stand at 0.1, BUILD's TAIL at 0.15, CLOUD's FEED and DUB's reverb and delay at 0.5. Notes are struck at 8 of 127, and the run ends when the output passes 0.35 of full scale (-9 dBFS).

The dials come back to the nearest of 127 steps. A station that was dropped to clean before the run no longer remembers the dials it would have brought back.

## How it ends

| Exit code | Meaning |
|---|---|
| 0 | no step failed; steps that could not be measured are named in the report |
| 1 | a step failed |
| 2 | refused to start |
| 3 | somebody played, so it stopped |

`report.md` and `report.json` are in the output directory. The remote token is taken out of both.

- A real press stops the run at once. It takes back what it made and skips the rest.
- A step that passes its time limit is cut, cleaned up and written as NOT_MEASURED; the next one runs.
- Loops, held notes, inputs, the synth, its CONTOUR and SPACE dials, the governor and Wi-Fi go back to what they were, also when the script is killed. The dials are read before and after through the page of the MC-420, and come back to the nearest of the 127 steps of a knob. The report says when something is not back.
- It does not press or restart anything while loops are there that it did not make.
- A restart is refused while the synth is on, an input is off, a pattern plays or a performance is being saved.

## What needs a person

- A phone joins `ticker`, gets the welcome page by itself, and its page keeps the beat. SSH and the reboot are refused from it.
- An HDMI screen or the Matrix Orbital plugged in for the two display steps, and replugged while it plays.
- Kit rolls at full level, which are loud.
- A second Link device for the delay of a phase set.
- The network cable pulled while the board starts.

## What it never does

It flashes no bootloader, runs no Prime test, sets no `matrix_orbital_baud` and does not join the Wi-Fi of the MC-420 from the lab computer. A forced soft lockup is left out because no kernel of ours builds `test_lockup`.

## The sound scripts it shares

`tools/audio/scarlett-takes.cjs` and `tools/audio/scarlett-session.cjs` make the same check of the input and end with code 4 and the level they heard. `tools/audio/scarlett-clicks.py` ends with code 2 and `NOT MEASURED` when the loops are less than 12 dB above the silence recorded before them: loops that died cannot show a click.

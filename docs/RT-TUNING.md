# RT tuning — why each knob exists

The goal: worst-case scheduling jitter in the **tens of microseconds** so a
64-sample (1.333 ms) audio block never misses its deadline. Every setting in
`kernel/cmdline.txt` and `kernel/rt-tune.sh` maps to a specific latency source.

| Knob | Where | Why |
|------|-------|-----|
| **PREEMPT_RT kernel** | `kernel/rpi.commit`, `kernel/opi.pin` | Every image boots a pinned PREEMPT_RT kernel from a permanent release (ADR-121), so interrupt handlers and kernel threads can be preempted by the audio thread. |
| `isolcpus=domain,managed_irq,1,3` | `cmdline.txt` | Keeps the general scheduler and managed interrupts off cores 1 and 3. The bare `isolcpus=1,3` form left `kworker` and `ksoftirqd` threads schedulable on the audio core. |
| `nohz_full=1,3` | `cmdline.txt` | Stops the periodic scheduler tick on the audio cores; the tick is a recurring source of jitter. |
| `rcu_nocbs=1,3` | `cmdline.txt` | Moves RCU callback processing off the audio cores (another background jitter source). `rcu_nocb_poll` is left out: its timer polling cost 14 to 26 % of all interrupts on the Pi 4 and changed no dropout or round-trip figure (ADR-139). |
| `threadirqs` | `cmdline.txt` | Runs IRQ handlers in threads so their priority can be set — lets audio threads out-prioritize non-audio interrupts. |
| `governor=performance` | `rt-tune.sh` | Frequency scaling parks the CPU; waking it costs microseconds. Pin to max clock. |
| deep C-states disabled | `rt-tune.sh` | Deep idle states take microseconds to exit — enough to blow a block. Disabled on the audio cores. |
| **interrupt placement** | `rt-tune.sh` | USB host interrupts on the control core with their threads at `SCHED_FIFO` 90; Wi-Fi, Ethernet and SD interrupts on core 0 (ADR-120). The audio core services none of them. The Pi 4's xHCI interrupt refuses to move and stays on core 0; what the Pi 5's RP1 accepts is not measured. |
| `SCHED_FIFO` + high rtprio | audio threads | The audio threads run under real-time scheduling above everything else, so they always get the CPU when a block is due. |
| `mlockall` + unlimited memlock | audio process | Locks all memory into RAM so the audio thread never page-faults (a fault would blow the deadline). |
| pinned threads | `setRealtimeSelf` | The audio thread is pinned to core 1 (`home_fx`), the synth's worker to core 3 (`synth_core`, else `user_fx`). |
| **flush-to-zero** | `setFlushToZero()` in `audio_thread.cpp` | Set once before the first block. Decaying filters, delays and reverbs approach zero, and arithmetic on denormal floats can cost 10 to 100 times a normal one. |

## How we know it's tuned (the verification, needs hardware)

The proof is a `cyclictest` run under simultaneous audio + WiFi/AP + MIDI load,
confirming worst-case wakeup latency stays under the block budget with zero
xruns over a long run. That measurement **requires a real Pi 4** and is parked as
a hardware-dependent row (ADR-009) with the exact command documented:

```
cyclictest -m -S -p 95 -i 200 -d 0 -h 400 -D 600 -q > /tmp/cyclictest.out 2>&1   # test/hardware/test-rt-jitter.sh
```

Until that runs on hardware, the tuning is *configured correctly by design* but
the jitter number is not yet *measured* — and we say so rather than claiming it.

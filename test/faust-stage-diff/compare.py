import sys
import numpy as np

label, a_path, b_path = sys.argv[1], sys.argv[2], sys.argv[3]
ceiling_db = float(sys.argv[4]) if len(sys.argv) > 4 else 0.0
names = ["pre.preFilterOut", "pre.loopHarmonyWet", "pre.masterIn", "pre.loopSum", "post.filtOut", "post.loopSumOut", "post.recordTap", "post.inputFxOut"]
a = np.fromfile(a_path, dtype=np.float32).reshape(-1, len(names))
b = np.fromfile(b_path, dtype=np.float32).reshape(-1, len(names))
if a.shape != b.shape:
    print(f"{label}: lengths differ {a.shape} {b.shape}")
    sys.exit(1)
worst = -600.0
for c, name in enumerate(names):
    differing = np.count_nonzero(a[:, c].view(np.uint32) != b[:, c].view(np.uint32))
    if differing == 0:
        print(f"{label}: {name}: bit-identical")
        continue
    diff = np.abs(a[:, c].astype(np.float64) - b[:, c].astype(np.float64))
    finite = np.isfinite(diff)
    peak = 20.0 * np.log10(diff[finite].max() + 1e-30) if finite.any() else 600.0
    rms = 20.0 * np.log10(np.sqrt(np.mean(diff[finite] ** 2)) + 1e-30) if finite.any() else 600.0
    level = 20.0 * np.log10(np.sqrt(np.mean(a[:, c].astype(np.float64) ** 2)) + 1e-30)
    first = int(np.argmax(a[:, c].view(np.uint32) != b[:, c].view(np.uint32))) / 48000.0
    worst = max(worst, peak if finite.all() else 600.0)
    print(f"{label}: {name}: {differing} samples differ from {first:.3f} s, peak {peak:.1f} dBFS, rms {rms:.1f} dBFS (signal rms {level:.1f} dBFS), non-finite {np.count_nonzero(~finite)}")
if worst > ceiling_db:
    print(f"{label}: peak difference {worst:.1f} dBFS is above the ceiling {ceiling_db} dBFS")
    sys.exit(1)

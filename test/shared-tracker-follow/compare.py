import sys
import numpy as np

label, a_path, b_path = sys.argv[1], sys.argv[2], sys.argv[3]
ceiling_db = float(sys.argv[4]) if len(sys.argv) > 4 else -100.0
a = np.fromfile(a_path, dtype=np.float32).reshape(-1, 4)
b = np.fromfile(b_path, dtype=np.float32).reshape(-1, 4)
if a.shape != b.shape:
    print(f"{label}: lengths differ {a.shape} {b.shape}")
    sys.exit(1)
names = ["preFilterOut", "loopHarmonyWet", "masterIn", "loopSum"]
worst = -600.0
for c, name in enumerate(names):
    differing = np.count_nonzero(a[:, c].view(np.uint32) != b[:, c].view(np.uint32))
    diff = np.abs(a[:, c].astype(np.float64) - b[:, c].astype(np.float64))
    peak = 20.0 * np.log10(diff.max() + 1e-30) if differing else -600.0
    rms = 20.0 * np.log10(np.sqrt(np.mean(diff * diff)) + 1e-30) if differing else -600.0
    worst = max(worst, peak)
    verdict = "bit-identical" if differing == 0 else f"{differing} samples differ, peak {peak:.1f} dBFS, rms {rms:.1f} dBFS"
    print(f"{label}: {name}: {verdict}")
if worst > ceiling_db:
    print(f"{label}: difference above {ceiling_db} dBFS")
    sys.exit(1)

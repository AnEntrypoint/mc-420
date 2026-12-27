import sys

import numpy as np

import neverlater as first
import neverlater_v2 as second

first.SEEDS = [23003, 24001, 25013, 26003, 27011, 28001, 29009, 30011]
second.TONE_HZ = np.geomspace(175.0, 2700.0, 64)
second.SETS = [("rms015", "0.3", 0.0), ("rms007", "0.03", 0.0), ("snr20", "0.08", 0.005), ("snr10", "0.2", 0.045)]

if __name__ == "__main__":
    sys.exit(second.main())

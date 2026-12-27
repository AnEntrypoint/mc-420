import sys

import numpy as np

import neverlater as first
import neverlater_v2 as second

first.SEEDS = [12001, 13003, 14009, 15013, 16007, 17011, 18013, 19001]
second.TONE_HZ = np.geomspace(169.0, 2750.0, 64)
second.SETS = [("rms015", "0.25", 0.0), ("rms007", "0.04", 0.0), ("snr20", "0.1", 0.006), ("snr10", "0.15", 0.03)]

if __name__ == "__main__":
    sys.exit(second.main())

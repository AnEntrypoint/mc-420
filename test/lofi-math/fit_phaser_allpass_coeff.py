import sys

import numpy as np
from numpy.polynomial import chebyshev, polynomial

PHASER_PI = 3.14159265
SAMPLE_RATE = 48000.0
SWEEP_MIN_HZ = 200.0
SWEEP_MAX_HZ = 2000.0
DEGREE = 5


def allpass_coeff_of_lfo_sine(lfo_sine):
    sweep_hz = SWEEP_MIN_HZ + (lfo_sine + 1.0) * 0.5 * (SWEEP_MAX_HZ - SWEEP_MIN_HZ)
    t = np.tan(PHASER_PI * sweep_hz / SAMPLE_RATE)
    return (t - 1.0) / (t + 1.0)


def float32_horner(coeffs, x):
    x32 = x.astype(np.float32)
    acc = np.full_like(x32, np.float32(coeffs[-1]))
    for c in coeffs[-2::-1]:
        acc = (acc * x32 + np.float32(c)).astype(np.float32)
    return acc.astype(np.float64)


chebyshev_nodes = np.cos(np.linspace(0.0, np.pi, 20001))
monomial = chebyshev.cheb2poly(chebyshev.chebfit(chebyshev_nodes, allpass_coeff_of_lfo_sine(chebyshev_nodes), DEGREE))
grid = np.sin(2.0 * np.pi * np.arange(65536) / 65536.0)
exact = allpass_coeff_of_lfo_sine(grid)
print("degree", DEGREE, "coefficients low to high:", " ".join("%.11g" % c for c in monomial))
print("max error over the 65536 sine table values: double %.3e, float32 Horner %.3e" % (
    np.max(np.abs(polynomial.polyval(grid, monomial) - exact)),
    np.max(np.abs(float32_horner(monomial, grid) - exact))))
shipped = [float(v) for v in sys.argv[1:]]
if shipped:
    print("shipped coefficients max error, float32 Horner: %.3e" % np.max(np.abs(float32_horner(shipped, grid) - exact)))

import("stdfaust.lib");
import("tanh_rational.lib");

DISTAMT = hslider("DISTAMT", 0.0, 0.0, 1.0, 0.01);

DRIVE_MAX = 24.0;
drive = 1.0 + DISTAMT * DRIVE_MAX;

TONE_MIN_HZ = 1200.0;
TONE_MAX_HZ = 9000.0;
toneHz = TONE_MAX_HZ - DISTAMT * (TONE_MAX_HZ - TONE_MIN_HZ);

shape(x) = tanhRational(x * drive) * (1.0 / tanhRational(drive));
inItsOwnVectorLoop(s) = max(s, s);
distorted(x) = fi.lowpass(2, toneHz, inItsOwnVectorLoop(shape(x)));

distMix(x) = x + DISTAMT * (distorted(x) - x);

process = _ <: distMix;

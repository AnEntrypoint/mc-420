import("stdfaust.lib");

PHASERAMT = hslider("PHASERAMT", 0.0, 0.0, 1.0, 0.01);
BANKSPEED = hslider("BANKSPEED", 0.5, 0.0, 1.0, 0.01);

RATE_MIN_HZ = 0.1;
DECADES     = 2.0;
lfoRateHz   = RATE_MIN_HZ * pow(10.0, DECADES * BANKSPEED);

lfoSine = os.osc(lfoRateHz);

allpassCoeffSweeping200To2000HzAt48kHz(s) = -0.86546373135 + s*(0.10302622264 + s*(-0.0052522095796 + s*(0.00038691339832 + s*(-2.5984786127e-05 + s*1.8051996959e-06))));

allpass1(a, x) = (blk ~ si.bus(2)) : (!,_)
with {
    blk(xprev, yprev) = x, y
    with {
        y = a*x + xprev - a*yprev;
    };
};

apStage(x) = allpass1(allpassCoeffSweeping200To2000HzAt48kHz(lfoSine), x);
apCascade(x) = x : apStage : apStage : apStage : apStage : apStage : apStage;

phaserMix(x) = x + PHASERAMT * (apCascade(x) - x);

process = _ <: phaserMix;

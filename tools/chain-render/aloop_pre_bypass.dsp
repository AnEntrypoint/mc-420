import("stdfaust.lib");

filterStage = component("effects/home/faust/filters.dsp")[ HPCUT=0.0; LPCUT=1.0; LPRES=0.0; ];
microStage  = component("effects/home/faust/microrepeat.dsp")[ DIV=0; MLB=0; ];

fxpre(dry, loopSum, freeXpose, s0,g0, s1,g1, s2,g2, s3,g3, s4,g4, s5,g5) = preFilterOut, loopHarmonyWet, masterIn, loopSum
with {
    preFilterOut = dry : microStage : filterStage;
    loopHarmonyWet = 0.0;
    masterIn = preFilterOut;
};

process(in, loopSum, freeXpose, s0,g0, s1,g1, s2,g2, s3,g3, s4,g4, s5,g5) =
    (in, loopSum, freeXpose, s0,g0, s1,g1, s2,g2, s3,g3, s4,g4, s5,g5) : fxpre;

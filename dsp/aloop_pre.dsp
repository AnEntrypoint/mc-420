import("stdfaust.lib");

fxpre = component("effects_runtime_pre.dsp");

process(in, loopSum, freeXpose, s0,g0, s1,g1, s2,g2, s3,g3, s4,g4, s5,g5) =
    (in, loopSum, freeXpose, s0,g0, s1,g1, s2,g2, s3,g3, s4,g4, s5,g5) : fxpre;

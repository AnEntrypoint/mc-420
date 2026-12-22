import("stdfaust.lib");

glitchDivisor    = nentry("DIV", 0, 0, 16, 1);
masterLoopBlocks = nentry("MLB", 0, 0, 4096, 1);
recordedBeats    = nentry("RECORDEDBEATS", 16, 1, 128, 1);

process = component("microrepeat.dsp")[ DIV=glitchDivisor; MLB=masterLoopBlocks; RECORDEDBEATS=recordedBeats; ];

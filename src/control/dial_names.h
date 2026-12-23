#ifndef ALOOP_DIAL_NAMES_H
#define ALOOP_DIAL_NAMES_H

#include <algorithm>

namespace aloop {

constexpr int kDialNamePages = 8;
constexpr int kDialsNamed = 8;

inline const char* dialName(int page, int dial, bool patternPlays) {
    static constexpr const char* kNames[kDialNamePages + 1][kDialsNamed] = {
        { "REVERB", "DELAY", "DLY TIME", "HIGHPASS", "RESONANCE", "LOWPASS", "PITCH", "FORMANT" },
        { "GATE", "GATE PAT", "LFO RATE", "LFO DEPTH", "LFO SHAPE", "LFO TARG", "LFO PHASE", "-" },
        { "FLANGER", "TREMOLO", "SPEED", "PHASER", "DISTORT", "VINYL", "FLUTTER", "GATE" },
        { "FILT ATT", "FILT DEC", "FILT SUS", "FILT REL", "ATTACK", "DECAY", "SUSTAIN", "RELEASE" },
        { "BITCRUSH", "GLASS", "CLOUD", "CHOP", "SHATTER", "LP SLOPE", "GRAIN DEN", "GRAIN PIT" },
        { "ENGINE", "HARMONIC", "TIMBRE", "MORPH", "CUTOFF", "RESONANCE", "CONTOUR", "SPACE" },
        { "FILT MOD", "FILT ENV", "DRIVE", "MOT RATE", "MOT DEPTH", "AUX", "VOICE", "OCTAVE" },
        { "RATE", "GATE", "SWING", "OCTAVES", "DIRECTION", "LATCH", "ACCENT", "TRANSPOSE" },
        { "LENGTH", "NOTE LEN", "SWING", "QUANTISE", "GRID", "RECORD", "ACCENT", "TRANSPOSE" },
    };
    const int row = std::clamp(page, 0, kDialNamePages - 1) + (page == kDialNamePages - 1 && patternPlays ? 1 : 0);
    return kNames[row][std::clamp(dial, 0, kDialsNamed - 1)];
}

inline const char* dialPageName(int page, bool patternPlays) {
    static constexpr const char* kNames[kDialNamePages + 1] = { "DUB", "DUB 2", "GUITAR", "SAMPLER", "LOFI", "SYNTH", "SYNTH 2", "ARP", "SEQUENCE" };
    return kNames[std::clamp(page, 0, kDialNamePages - 1) + (page == kDialNamePages - 1 && patternPlays ? 1 : 0)];
}

}

#endif

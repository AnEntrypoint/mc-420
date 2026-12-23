#ifndef ALOOP_DIAL_NAMES_H
#define ALOOP_DIAL_NAMES_H

#include <algorithm>

namespace aloop {

constexpr int kPatternDialPage = 7;
constexpr int kDialNamePages = 12;
constexpr int kDialsNamed = 8;

constexpr int dialNameRow(int page, bool patternPlays) {
    const int known = std::clamp(page, 0, kDialNamePages - 1);
    return known + (known > kPatternDialPage || (known == kPatternDialPage && patternPlays) ? 1 : 0);
}

inline const char* dialName(int page, int dial, bool patternPlays) {
    static constexpr const char* kNames[kDialNamePages + 1][kDialsNamed] = {
        { "REVERB", "DELAY", "DLY TIME", "HIGHPASS", "RESONANCE", "LOWPASS", "PITCH", "FORMANT" },
        { "GATE", "GATE PAT", "LFO RATE", "LFO DEPTH", "LFO SHAPE", "LFO TARG", "LFO PHASE", "LP SLOPE" },
        { "REVERB", "ROLL", "TIME", "HIGHPASS", "RESONANCE", "LOWPASS", "GATE", "PUMP" },
        { "FILT ATT", "FILT DEC", "FILT SUS", "FILT REL", "ATTACK", "DECAY", "SUSTAIN", "RELEASE" },
        { "REVERB", "BLEND", "TIME", "HIGHPASS", "RESONANCE", "LOWPASS", "PITCH", "SHIMMER" },
        { "ENGINE", "HARMONIC", "TIMBRE", "MORPH", "CUTOFF", "RESONANCE", "CONTOUR", "SPACE" },
        { "FILT MOD", "FILT ENV", "DRIVE", "MOT RATE", "MOT DEPTH", "AUX", "VOICE", "OCTAVE" },
        { "RATE", "GATE", "SWING", "OCTAVES", "DIRECTION", "LATCH", "ACCENT", "TRANSPOSE" },
        { "LENGTH", "NOTE LEN", "SWING", "QUANTISE", "GRID", "RECORD", "ACCENT", "TRANSPOSE" },
        { "TAIL", "RISE", "GATE RATE", "NOISE", "TONE", "DRIVE", "GATE SHPE", "PUMP SHPE" },
        { "-", "FEED", "DENSITY", "KEYS", "SCATTER", "REVERSE", "SPRAY", "SCALE" },
        { "CLOUD", "ROLL", "RATE", "FILTER", "NOISE", "SCATTER", "SHIMMER", "GATE PUMP" },
        { "TAIL", "FEEDBACK", "MOD RATE", "TONE", "SWIRL", "DRIVE", "WARBLE", "-" },
    };
    return kNames[dialNameRow(page, patternPlays)][std::clamp(dial, 0, kDialsNamed - 1)];
}

inline const char* dialPageName(int page, bool patternPlays) {
    static constexpr const char* kNames[kDialNamePages + 1] = { "DUB", "DUB 2", "BUILD", "SAMPLER", "CLOUD", "SYNTH", "SYNTH 2", "ARP", "SEQUENCE", "BUILD+", "CLOUD+", "BIG MOVES", "FX" };
    return kNames[dialNameRow(page, patternPlays)];
}

}

#endif

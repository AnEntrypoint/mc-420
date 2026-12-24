#ifndef ALOOP_VOLUME_SHAPES_H
#define ALOOP_VOLUME_SHAPES_H

namespace aloop {
namespace volume_shapes {

constexpr int kShapes = 8;
constexpr float kBeatsPerBar = 4.0f;
constexpr float kSixteenthsPerBeat = 4.0f;
constexpr float kLongestEdgeBeats = 0.06f;
constexpr int kSlices = 16;
constexpr int kSliceFallsAs[kSlices] = { 99, 4, 9, 12, 11, 2, 99, 6, 10, 1, 99, 5, 8, 3, 7, 0 };
constexpr float kFallingSlices = 13.0f;
constexpr float kShortestRing = 16.0f;

inline float wholeBelow(float x) {
    const float t = (float)(int)x;
    return t > x ? t - 1.0f : t;
}
inline float partOf(float x) { return x - wholeBelow(x); }
inline float within01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }
inline float between(float from, float to, float share) { return from + (to - from) * share; }
inline float eased(float x) {
    const float t = within01(x);
    return t * t * (3.0f - 2.0f * t);
}
inline float intoNext(float place, float edge) { return eased((place - (1.0f - edge)) / edge); }
inline float deepenedBy(float depth, float open) { return 1.0f - depth * (1.0f - open); }

inline float pump(float amount, float beat, float edge) {
    const float x = partOf(beat);
    const float held = 0.04f + 0.14f * amount, rise = 0.22f + 0.5f * amount;
    const float open = eased((x - held) / rise) * (1.0f - intoNext(x, edge));
    return deepenedBy(within01(1.5f * amount), open);
}

inline float gate(float amount, float beat, float edge) {
    const float x = partOf(beat * kSixteenthsPerBeat);
    const float slope = between(0.5f, edge * kSixteenthsPerBeat, amount);
    const float open = 1.0f - eased((x - (0.5f - slope)) / slope) + intoNext(x, slope);
    return deepenedBy(eased(2.0f * amount), open);
}

inline float offbeat(float amount, float beat, float edge) {
    const float x = partOf(beat);
    const float opens = 0.5f, shuts = between(1.0f, 0.8f, amount), slope = between(0.12f, 1.5f * edge, amount);
    const float open = eased((x - (opens - slope)) / slope) * (1.0f - eased((x - (shuts - slope)) / slope));
    return deepenedBy(eased(2.0f * amount), open);
}

inline float gallop(float amount, float beat, float edge) {
    const float place = partOf(beat) * kSixteenthsPerBeat;
    const int step = (int)place & 3;
    const float x = place - (float)step, accents = amount;
    const float onTheBeat = 1.0f - eased(2.0f * amount);
    const float level[5] = { onTheBeat, 1.0f - 0.45f * accents, 1.0f - 0.25f * accents, 1.0f, onTheBeat };
    const float next = intoNext(x, edge * kSixteenthsPerBeat);
    const float apart = 0.85f * accents * eased((x - 0.5f) / 0.25f) * (1.0f - next);
    return between(level[step], level[step + 1], next) * (1.0f - apart);
}

inline float waveOf(float turns) {
    const float x = partOf(turns);
    return eased(x < 0.5f ? 1.0f - 2.0f * x : 2.0f * x - 1.0f);
}

inline float tremolo(float amount, float beat, float) {
    const float faster = 3.0f * within01((amount - 0.35f) / 0.65f);
    const int octave = faster < 2.0f ? (int)faster : 2;
    const float turns = beat * 0.5f * (float)(1 << octave);
    return deepenedBy(within01(amount / 0.35f), between(waveOf(turns), waveOf(2.0f * turns), eased(faster - (float)octave)));
}

inline float shorten(float amount, float beat, float edge) {
    const float x = partOf(beat * kSixteenthsPerBeat);
    const float left = 1.0f / (1.0f + kShortestRing * amount * amount * amount * x), twice = left * left;
    return between(twice * twice, 1.0f, intoNext(x, edge * kSixteenthsPerBeat));
}

inline float reversedOver(float x, float edge) {
    const float rise = within01(x / (1.0f - edge));
    return rise * rise * (1.0f - intoNext(x, edge));
}

inline float swell(float amount, float beat, float edge) {
    const float overTheBeat = reversedOver(partOf(beat), edge), overTheBar = reversedOver(partOf(beat / kBeatsPerBar), edge / kBeatsPerBar);
    return deepenedBy(eased(amount / 0.45f), between(overTheBeat, overTheBar, eased((amount - 0.55f) / 0.45f)));
}

inline float sliceLevel(float amount, int slice) {
    return 1.0f - eased(amount * kFallingSlices - (float)kSliceFallsAs[slice & (kSlices - 1)]);
}

inline float drops(float amount, float beat, float edge) {
    const float place = partOf(beat / kBeatsPerBar) * (float)kSlices;
    const int slice = (int)place & (kSlices - 1);
    return between(sliceLevel(amount, slice), sliceLevel(amount, slice + 1), intoNext(place - (float)slice, edge * kSixteenthsPerBeat));
}

inline float levelOf(int shape, float amount, float beat, float edge) {
    switch (shape) {
    case 0: return pump(amount, beat, edge);
    case 1: return gate(amount, beat, edge);
    case 2: return offbeat(amount, beat, edge);
    case 3: return gallop(amount, beat, edge);
    case 4: return tremolo(amount, beat, edge);
    case 5: return shorten(amount, beat, edge);
    case 6: return swell(amount, beat, edge);
    case 7: return drops(amount, beat, edge);
    }
    return 1.0f;
}

inline float levelOfAll(const float* amounts, float beat, float edge) {
    float level = 1.0f;
    for (int s = 0; s < kShapes; s++)
        if (amounts[s] > 0.0f) level *= levelOf(s, amounts[s], beat, edge);
    return level;
}

struct OldGate { int shape; float amount; };
inline OldGate nearestToOldGate(int mode) {
    switch (mode) {
    case 1: return { 4, 0.567f };
    case 2: return { 4, 0.783f };
    case 3: return { 0, 0.6f };
    case 4: return { 6, 0.45f };
    }
    return { 0, 0.0f };
}

}
}

#endif

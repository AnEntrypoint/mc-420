#pragma once
#include <stdint.h>

enum snd_shape { SND_SHAPE_PUMP, SND_SHAPE_GATE, SND_SHAPE_OFFBEAT, SND_SHAPE_GALLOP, SND_SHAPE_TREMOLO, SND_SHAPE_SHORTEN, SND_SHAPE_SWELL, SND_SHAPE_DROPS, SND_SHAPES };

typedef struct { float beat, step, bar; uint32_t slice; } snd_spot_t;

static const uint8_t SND_FALLS_AS[17] = {99, 4, 9, 12, 11, 2, 99, 6, 10, 1, 99, 5, 8, 3, 7, 0, 99};

static inline float snd_curve_kept(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static inline float snd_curve_eased(float x) { x = snd_curve_kept(x); return x * x * (3.0f - 2.0f * x); }
static inline float snd_curve_next(float place, float edge) { return place <= 1.0f - edge ? 0.0f : snd_curve_eased((place - (1.0f - edge)) / edge); }
static inline float snd_curve_part(float x) { return x - (float)(int32_t)x; }
static inline float snd_curve_wave(float turns) { float x = snd_curve_part(turns); return snd_curve_eased(x < 0.5f ? 1.0f - 2.0f * x : 2.0f * x - 1.0f); }
static inline float snd_curve_slice(float x, uint32_t slice) { return 1.0f - snd_curve_eased(x * 13.0f - (float)SND_FALLS_AS[slice]); }
static inline float snd_curve_back(float x, float edge) { float rise = snd_curve_kept(x / (1.0f - edge)); return rise * rise * (1.0f - snd_curve_next(x, edge)); }

static inline snd_spot_t snd_spot_of(uint32_t tick, float rest)
{
    uint32_t slice = tick * 34953u >> 23;
    snd_spot_t at = {.step = ((float)(tick - slice * 240u) + rest) * (1.0f / 240.0f), .slice = slice & 15u};
    at.beat = ((float)(slice & 3u) + at.step) * 0.25f;
    at.bar = ((float)at.slice + at.step) * 0.0625f;
    return at;
}

static __attribute__((noinline)) float snd_curve(uint32_t shape, float x, const snd_spot_t *at, float edge)
{
    float deep = 1.0f, open = 1.0f, fine = edge * 4.0f, step = at->step;
    switch (shape) {
    case SND_SHAPE_PUMP:
        deep = snd_curve_kept(1.5f * x);
        open = snd_curve_eased((at->beat - 0.04f - 0.14f * x) / (0.22f + 0.5f * x)) * (1.0f - snd_curve_next(at->beat, edge));
        break;
    case SND_SHAPE_GATE: {
        float slope = 0.5f + (fine - 0.5f) * x;
        deep = snd_curve_eased(2.0f * x);
        open = 1.0f - snd_curve_eased((step - 0.5f + slope) / slope) + snd_curve_next(step, slope);
        break;
    }
    case SND_SHAPE_OFFBEAT: {
        float slope = 0.12f + (1.5f * edge - 0.12f) * x;
        deep = snd_curve_eased(2.0f * x);
        open = snd_curve_eased((at->beat - 0.5f + slope) / slope) * (1.0f - snd_curve_eased((at->beat - 1.0f + 0.2f * x + slope) / slope));
        break;
    }
    case SND_SHAPE_GALLOP: {
        float first = 1.0f - snd_curve_eased(2.0f * x);
        const float level[5] = {first, 1.0f - 0.45f * x, 1.0f - 0.25f * x, 1.0f, first};
        float next = snd_curve_next(step, fine), apart = step <= 0.5f ? 0.0f : 0.85f * x * snd_curve_eased((step - 0.5f) * 4.0f) * (1.0f - next);
        uint32_t of_beat = at->slice & 3u;
        return (level[of_beat] + (level[of_beat + 1u] - level[of_beat]) * next) * (1.0f - apart);
    }
    case SND_SHAPE_TREMOLO: {
        float faster = 3.0f * snd_curve_kept((x - 0.35f) * (1.0f / 0.65f));
        uint32_t octave = faster < 2.0f ? (uint32_t)faster : 2u;
        float turns = at->bar * 2.0f * (float)(1u << octave), share = snd_curve_eased(faster - (float)octave);
        deep = snd_curve_kept(x * (1.0f / 0.35f));
        open = snd_curve_wave(turns);
        if (share > 0.0f) open += (snd_curve_wave(2.0f * turns) - open) * share;
        break;
    }
    case SND_SHAPE_SHORTEN: {
        float left = 1.0f / (1.0f + 16.0f * x * x * x * step);
        left *= left;
        left *= left;
        return left + (1.0f - left) * snd_curve_next(step, fine);
    }
    case SND_SHAPE_SWELL: {
        float longer = snd_curve_eased((x - 0.55f) * (1.0f / 0.45f));
        deep = snd_curve_eased(x * (1.0f / 0.45f));
        open = snd_curve_back(at->beat, edge);
        if (longer > 0.0f) open += (snd_curve_back(at->bar, 0.25f * edge) - open) * longer;
        break;
    }
    case SND_SHAPE_DROPS: {
        float now = snd_curve_slice(x, at->slice), next = snd_curve_next(step, fine);
        return next > 0.0f ? now + (snd_curve_slice(x, at->slice + 1u) - now) * next : now;
    }
    default: break;
    }
    return 1.0f - deep * (1.0f - open);
}

static float snd_curves(const float x[SND_SHAPES], uint32_t open, const snd_spot_t *at, float edge)
{
    float level = 1.0f;
    for (; open && level > 0.0f; open &= open - 1u) { uint32_t shape = (uint32_t)__builtin_ctz(open); level *= snd_curve(shape, x[shape], at, edge); }
    return level;
}

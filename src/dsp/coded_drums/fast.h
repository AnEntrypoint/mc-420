#pragma once
#ifndef SND_RARE
#define SND_RARE
#endif
#include <stdint.h>

#define SND_RATE 48000.0f
#define SND_PI 3.14159265f

enum { SND_BLOCK = 32, SND_TOP = 16383, SND_MIDDLE = 8192 };

typedef union { float f; uint32_t u; } snd_bits_t;

#ifdef __clang__
#define SND_ONCE _Pragma("clang loop unroll(disable)")
#define SND_FOUR _Pragma("clang loop unroll_count(4)")
#define SND_TWO _Pragma("clang loop unroll_count(2)")
#define SND_FULL _Pragma("clang loop unroll(full)")
#else
#define SND_ONCE
#define SND_FOUR
#define SND_TWO
#define SND_FULL
#endif
#ifndef SND_UNTOLD
#define SND_UNTOLD(x) __asm__ volatile("" : "+r"(x))
#endif

#define SND_SEEN(x) (__extension__({ SND_UNTOLD(x); (x); }))
#define SND_GOES(at, n) (((at) & (SND_BLOCK / 2 - 1)) || ((at) < SND_BLOCK && (n) == SND_BLOCK))
#define SND_UNIT_ 1u
#define SND_UNIT_SND_TWO 2u
#define SND_UNIT_SND_FOUR 4u
#define SND_COPIES(i, at, step, unit) SND_FULL for (uint32_t i = (at), i##_left = (unit); i##_left; i##_left--, i += (step))

#define SND_PARTS(i, n, part) for (uint32_t i = 0, i##_on = 1; i##_on; i += (part), i##_on = SND_GOES(i, n))
#define SND_BOUND(n) (__extension__({ uint32_t x = (n); x = SND_SEEN(x); x > SND_BLOCK ? SND_BLOCK : x; }))
#define SND_EACH(i, n, how) SND_ONCE for (uint32_t i##_bound = SND_BOUND(n), i##_at = 0; i##_at < i##_bound && i##_at < SND_BLOCK; i##_at += SND_UNIT_##how) SND_COPIES(i, i##_at, 1u, SND_UNIT_##how)
#define SND_EIGHTS(i, n, step, how) SND_ONCE for (uint32_t i##_at = 0, i##_on = (n) != 0; i##_on; i##_at += (step) * SND_UNIT_##how, i##_on = (i##_at & 7u) || (i##_at < SND_BLOCK && i##_at < (n))) SND_COPIES(i, i##_at, step, SND_UNIT_##how)

static inline float snd_clamp(float x, float low, float high)
{
    x = x < high ? x : high;
    return x > low ? x : low;
}
static inline float snd_abs(float x) { return x < 0.0f ? -x : x; }
static inline int snd_sound_number(float x)
{
    snd_bits_t b = {.f = x};
    return b.u << 1 < 0x92E84800u;
}
static inline float snd_mix(float a, float b, float x) { return a + (b - a) * x; }
static inline float snd_part_of(int32_t value) { return (float)value * (1.0f / (float)SND_TOP); }

static inline float snd_two_sided(int32_t value)
{
    float x = value >= SND_MIDDLE ? (float)(value - SND_MIDDLE) * (1.0f / (float)(SND_TOP - SND_MIDDLE))
                                  : (float)(value - SND_MIDDLE) * (1.0f / (float)SND_MIDDLE);
    return x > 0.03f ? (x - 0.03f) * (1.0f / 0.97f) : x < -0.03f ? (x + 0.03f) * (1.0f / 0.97f) : 0.0f;
}

static inline float snd_pow2(float x)
{
    x = snd_clamp(x, -100.0f, 100.0f);
    int32_t whole = (int32_t)x - (x < 0.0f);
    float f = x - (float)whole;
    snd_bits_t scale = {.u = (uint32_t)(whole + 127) << 23};
    return scale.f * (1.0f + f * (0.69315168f + f * (0.24015361f + f * (0.05587154f + f * 0.01082317f))));
}

static inline float snd_sine(uint32_t phase)
{
    uint32_t folded = (phase ^ phase << 1) & 0x80000000u ? 0x80000000u - phase : phase;
    float x = (float)(int32_t)folded * (1.0f / 2147483648.0f), z = x * x;
    return x * (3.14159265f + z * (-5.16771278f + z * (2.55016404f + z * (-0.59926453f + z * 0.08214589f))));
}

static inline float snd_tan(float turns)
{
    uint32_t phase = (uint32_t)(turns * 2147483648.0f);
    return snd_sine(phase) / snd_sine(phase + 0x40000000u);
}

static inline float snd_sat(float x)
{
    x = snd_clamp(x, -1.875f, 1.875f);
    float z = x * x;
    return x * (1.0f - z * (0.18962963f - z * 0.01618173f));
}

static inline float snd_power(float x, uint32_t n)
{
    float y = 1.0f;
    for (; n; n >>= 1, x *= x) if (n & 1u) y *= x;
    return y;
}

static inline float snd_noise(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return (float)(int32_t)*seed * (1.0f / 2147483648.0f);
}

static inline uint32_t snd_noise_after(uint32_t seed, uint32_t n)
{
    if (n == SND_BLOCK) return seed * 666245249u + 95141024u;
    while (n--) seed = seed * 1664525u + 1013904223u;
    return seed;
}

static inline float snd_hertz(float note) { return 440.0f * snd_pow2((note - 69.0f) * (1.0f / 12.0f)); }
static inline float snd_note_turns(float note) { return snd_hertz(note) * (1.0f / SND_RATE); }
static inline uint32_t snd_step(float turns) { return (uint32_t)(snd_clamp(turns, 1e-6f, 0.45f) * 4294967296.0f); }
static inline float snd_fall(float seconds, uint32_t frames)
{
    return snd_pow2(-9.96578f / SND_RATE * (float)frames / (seconds < 0.0005f ? 0.0005f : seconds));
}
static inline float snd_near(float heard, float target, float share)
{
    float away = target - heard;
    if (!snd_sound_number(away)) return target;
    return away < 1e-4f && away > -1e-4f ? target : heard + away * share;
}
static inline float snd_quiet(float x)
{
    snd_bits_t b = {.f = x};
    return (b.u << 1) - 0x4D203AFAu < 0x45C80D06u ? x : 0.0f;
}

#pragma once
#include "curves.h"
#include "fast.h"

enum { SND_SHAPED_LOOPS = 16, SND_SHAPED = SND_SHAPED_LOOPS + 5, SND_SHAPE_BEAT = 960, SND_SHAPE_BAR = 3840, SND_SHAPE_ROUND = 15360 };

typedef struct {
    float target[SND_SHAPED][SND_SHAPES], heard[SND_SHAPED][SND_SHAPES], gain[SND_SHAPED], goal[SND_SHAPED], loud[SND_SHAPED], level[SND_SHAPED_LOOPS], level_heard[SND_SHAPED_LOOPS];
    uint16_t began[SND_SHAPED];
    uint32_t used, moving;
    uint8_t open[SND_SHAPED], left[SND_SHAPED];
} snd_shapes_t;

static const float SND_UNSHAPED[SND_SHAPED] = {[0 ... SND_SHAPED - 1] = 1.0f};

static void snd_shapes_start(snd_shapes_t *s)
{
    __builtin_memset(s, 0, sizeof *s);
    for (uint32_t l = 0; l < SND_SHAPED; l++) s->gain[l] = s->loud[l] = 1.0f;
    for (uint32_t l = 0; l < SND_SHAPED_LOOPS; l++) s->level[l] = s->level_heard[l] = 1.0f;
}

static void snd_shapes_heal(snd_shapes_t *s)
{
    s->moving = (1u << SND_SHAPED) - 1u;
    s->used = s->moving;
    for (uint32_t l = 0; l < SND_SHAPED; l++) {
        for (uint32_t k = 0; k < SND_SHAPES; k++) {
            if (!(s->target[l][k] >= 0.0f && s->target[l][k] <= 1.0f)) s->target[l][k] = 0.0f;
            s->heard[l][k] = s->target[l][k];
        }
        if (!(s->gain[l] >= 0.0f && s->gain[l] <= 1.0f)) s->gain[l] = 1.0f;
        s->left[l] = 0;
        if (l >= SND_SHAPED_LOOPS) continue;
        if (!(s->level[l] >= 0.0f && s->level[l] <= 2.0f)) s->level[l] = 1.0f;
        s->level_heard[l] = s->level[l];
    }
}

static void snd_shape_set(snd_shapes_t *s, uint32_t loop, uint32_t shape, int32_t value)
{
    if (loop >= SND_SHAPED || shape >= SND_SHAPES) return;
    s->target[loop][shape] = snd_part_of(value);
    s->moving |= 1u << loop;
    if (value > 0) s->used |= 1u << loop;
}

static void snd_shape_level(snd_shapes_t *s, uint32_t loop, int32_t value)
{
    if (loop < SND_SHAPED_LOOPS) s->level[loop] = snd_part_of(value) * snd_part_of(value) * 1.7777778f;
}

static void snd_shape_hand(snd_shapes_t *s, uint32_t from, uint32_t to, uint32_t place)
{
    if (from >= SND_SHAPED || to >= SND_SHAPED) return;
    for (uint32_t k = 0; k < SND_SHAPES; k++) { s->target[to][k] = s->target[from][k]; s->heard[to][k] = s->heard[from][k]; }
    s->began[to] = (uint16_t)((s->began[from] + place) % SND_SHAPE_ROUND);
    s->gain[to] = s->gain[from];
    s->open[to] = s->open[from];
    s->left[to] = 0;
    s->used = (s->used & ~(1u << to)) | (s->used >> from & 1u) << to;
    s->moving |= 1u << to;
}

static float snd_shape_at(const float *x, uint32_t open, float place, float length, float ticks, uint32_t began)
{
    if (place >= length) place -= length;
    uint32_t whole = (uint32_t)place, at = whole + began;
    if (at >= SND_SHAPE_ROUND) at %= SND_SHAPE_ROUND;
    float edge = ticks * (144.0f / SND_BLOCK / SND_SHAPE_BEAT), left = length - place;
    if (edge > 0.06f) edge = 0.06f;
    snd_spot_t spot = snd_spot_of(at, place - (float)whole);
    float gain = snd_curves(x, open, &spot, edge), long_edge = edge * SND_SHAPE_BEAT;
    if (left >= long_edge || !(long_edge > 0.0f) || (uint32_t)(length + 0.5f) % SND_SHAPE_BAR == 0u) return gain;
    spot = snd_spot_of(began, 0.0f);
    float then = snd_curves(x, open, &spot, edge);
    return then + (gain - then) * snd_curve_eased(left / long_edge);
}

static void snd_shape_move(snd_shapes_t *s, uint32_t loop, uint32_t blocks)
{
    uint32_t open = 0, moving = 0;
    float *heard = s->heard[loop], *target = s->target[loop];
    for (uint32_t k = 0; k < SND_SHAPES; k++) {
        heard[k] = snd_near(heard[k], target[k], 0.0045f * SND_BLOCK * (float)blocks);
        moving |= heard[k] != target[k];
        open |= (uint32_t)(heard[k] > 0.0f) << k;
    }
    s->open[loop] = (uint8_t)open;
    if (moving) return;
    s->moving &= ~(1u << loop);
    if (!open) { s->used &= ~(1u << loop); s->gain[loop] = 1.0f; s->left[loop] = 0; }
}

static void snd_shape_goes(snd_shapes_t *s, uint32_t loop, float place, float length, float ticks, uint32_t blocks)
{
    if (loop >= SND_SHAPED || !(s->used >> loop & 1u) || !(length > 0.0f) || !blocks) return;
    if (s->moving >> loop & 1u) snd_shape_move(s, loop, blocks);
    if (!s->open[loop]) return;
    s->goal[loop] = snd_shape_at(s->heard[loop], s->open[loop], place + ticks * (float)blocks, length, ticks, s->began[loop]);
    s->left[loop] = (uint8_t)blocks;
}

static void snd_shapes_glide(snd_shapes_t *s)
{
    for (uint32_t used = s->used; used; used &= used - 1u) {
        uint32_t loop = (uint32_t)__builtin_ctz(used), left = loop < SND_SHAPED ? s->left[loop] : 0u;
        if (!left) continue;
        s->gain[loop] = left == 1u ? s->goal[loop] : s->gain[loop] + (s->goal[loop] - s->gain[loop]) / (float)left;
        s->left[loop] = (uint8_t)(left - 1u);
    }
    for (uint32_t l = 0; l < SND_SHAPED_LOOPS; l++) {
        if (s->level_heard[l] != s->level[l]) s->level_heard[l] = snd_near(s->level_heard[l], s->level[l], 0.0045f * SND_BLOCK);
        s->loud[l] = s->gain[l] * s->level_heard[l];
    }
    for (uint32_t l = SND_SHAPED_LOOPS; l < SND_SHAPED; l++) s->loud[l] = s->gain[l];
}

static void snd_shape_step(snd_shapes_t *s, uint32_t loop, float place, float length, float ticks)
{
    snd_shape_goes(s, loop, place, length, ticks, 1);
    if (loop >= SND_SHAPED || !s->left[loop]) return;
    s->gain[loop] = s->goal[loop];
    s->loud[loop] = loop < SND_SHAPED_LOOPS ? s->gain[loop] * s->level_heard[loop] : s->gain[loop];
    s->left[loop] = 0;
}

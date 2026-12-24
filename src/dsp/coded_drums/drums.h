#pragma once
#include "own.h"
#include "passed.h"
#include "shapes.h"
#include "sine.h"

enum snd_drum_name {
    SND_KICK, SND_RIM, SND_SNARE, SND_CLAP, SND_KICK_SHORT, SND_LOW_PERC, SND_CLOSED_HAT, SND_HIGH_PERC,
    SND_SHAKER, SND_TOM, SND_OPEN_HAT, SND_RIDE, SND_DRUMS
};
enum snd_drum_control { SND_DRUM_TUNE, SND_DRUM_DECAY, SND_DRUM_RING, SND_DRUM_SHAPE, SND_DRUM_COLOUR, SND_DRUM_DRIVE, SND_DRUM_LEVEL,
                        SND_DRUM_REVERB, SND_DRUM_DELAY, SND_DRUM_CONTROLS };
enum { SND_KITS = 6 + SND_PASSED_KITS, SND_DRUM_RAMPS = 10, SND_HISS_WORDS = 34816, SND_HISS_TRIED = 1024, SND_DRUMS_LIVE = 2, SND_DRUM_GROUPS = 4, SND_DRUM_LINES = 5 };
enum snd_drum_role { SND_ROLE_KICK = 1, SND_ROLE_CLOSES = 2, SND_ROLE_CLOSED = 4, SND_ROLE_THROWN = 8, SND_ROLE_PLAIN = 128 };
enum snd_drum_stuff { SND_STUFF_LOW, SND_STUFF_SKIN, SND_STUFF_WOOD, SND_STUFF_METAL, SND_STUFF_NOISE };
static const uint8_t SND_ROLE_OF[SND_DRUMS] = {[SND_KICK] = SND_ROLE_KICK, [SND_KICK_SHORT] = SND_ROLE_KICK, [SND_CLOSED_HAT] = SND_ROLE_CLOSES, [SND_OPEN_HAT] = SND_ROLE_CLOSED, [SND_RIM] = SND_ROLE_THROWN, [SND_SNARE] = SND_ROLE_THROWN, [SND_CLAP] = SND_ROLE_THROWN};
static const uint16_t SND_HISS_LENGTH[SND_DRUMS] = {[SND_RIM] = 2048, [SND_SNARE] = 4096, [SND_CLAP] = 4096, [SND_CLOSED_HAT] = 8192, [SND_SHAKER] = 2048, [SND_TOM] = 2048, [SND_OPEN_HAT] = 8192, [SND_RIDE] = 4096};
static const uint16_t SND_HISS_AT[SND_DRUMS] = {[SND_RIM] = 0, [SND_SNARE] = 2048, [SND_CLAP] = 6144, [SND_CLOSED_HAT] = 10240, [SND_SHAKER] = 18432, [SND_TOM] = 20480, [SND_OPEN_HAT] = 22528, [SND_RIDE] = 30720};

typedef struct {
    float note, drop, drop_time, snap, hold, decay, tone, push, click, ring, ratio;
    float metal, noise, air, air_width, air_high, air_decay, bursts, side, level;
    float follow, vary, other_note, other_decay, air_attack, burst_gap;
    uint16_t reverb, delay;
    uint16_t pulse;
    uint8_t role, stuff, lasts;
    char name[13];
} snd_drum_t;

typedef struct {
    const snd_drum_t *kit;
    float tune, note, choke, drop, snap, each[6], noise, click, metal, white, swell, a[3], out[2], falls[6][3], goal[SND_DRUM_RAMPS];
    uint32_t metal_step[6];
} snd_drum_plan_t;

typedef struct { float band[2], peak, size; uint32_t metal[6], made, seed; uint8_t filled; } snd_hiss_t;

typedef struct {
    const snd_drum_t *of;
    snd_drum_plan_t plan;
    float target[SND_DRUM_CONTROLS], heard[SND_DRUM_CONTROLS];
    snd_hiss_t hiss;
    float loud, drop, snap, air, velocity, band[2], colour[2], choke, gain, last, body, ramp[SND_DRUM_RAMPS];
    uint32_t phase, ring, metal[6], burst_left, burst_wait, from, until, began, shot, seed;
    float wet_was, echo_was, lean, struck, ringing, swell;
    uint32_t dice;
    uint8_t other, sounds, fresh, planned, looped, turned, moving, rises, group, place, shaped, leaves, late;
    uint32_t when;
} snd_drum_voice_t;

#ifndef SND_RUMBLES
typedef struct { float amount, heard; } snd_rumble_t;
static inline void snd_rumble_start(snd_rumble_t *r) { r->amount = r->heard = 0.0f; }
static inline void snd_rumble_heal(snd_rumble_t *r) { r->amount = r->heard = 0.0f; }
static inline void snd_rumble_block(snd_rumble_t *r, const float *kick, float *out, uint32_t n) { (void)kick; (void)out; (void)n; snd_rumble_start(r); }
#endif

typedef struct { float wet, echo, apart; int kicks; } snd_drum_group_t;

typedef struct {
    const snd_drum_t *kit;
    const float *shapes;
    const snd_dials_t *own;
    snd_drum_voice_t voice[SND_DRUMS];
    snd_rumble_t rumble;
    float fall, rest[4];
    uint32_t seed, making, live, crowded, now, turn;
    uint16_t thrown[2], thrown_was[2], kicks, closes, closed, throws, hiss_at[SND_DRUMS], hiss_length[SND_DRUMS];
    uint8_t shots, hurried;
    uint16_t dull;
    float group[2][SND_DRUM_GROUPS][SND_BLOCK], line[2][SND_DRUM_LINES][SND_BLOCK];
    snd_drum_group_t of[SND_DRUM_GROUPS];
    uint32_t used[2], groups, sounding;
    int8_t loops[SND_HISS_WORDS];
} snd_drums_t;

static void snd_drum_set(snd_drums_t *d, uint32_t drum, uint32_t control, int32_t value)
{
    float *target = d->voice[drum % SND_DRUMS].target;
    d->voice[drum % SND_DRUMS].turned = 1;
    float part = snd_part_of(value), both = snd_two_sided(value);
    switch (control) {
    case SND_DRUM_TUNE: target[control] = both * 24.0f; break;
    case SND_DRUM_DECAY: target[control] = 3.0f * both; break;
    case SND_DRUM_RING: case SND_DRUM_DRIVE: target[control] = part; break;
    case SND_DRUM_SHAPE: case SND_DRUM_COLOUR: target[control] = both; break;
    case SND_DRUM_REVERB: case SND_DRUM_DELAY: target[control] = part * part; break;
    case SND_DRUM_LEVEL: target[control] = part * part * 1.7777778f; break;
    default: break;
    }
}

static void snd_drums_rumble(snd_drums_t *d, int32_t value) { d->rumble.amount = snd_part_of(value) * snd_part_of(value); }

static const snd_drum_t *snd_drum_of(const snd_drums_t *d, uint32_t drum)
{
    const snd_drum_voice_t *v = &d->voice[drum];
    return v->sounds && v->of ? v->of : &d->kit[drum];
}

static uint32_t snd_drum_role(const snd_drum_t *kit, uint32_t drum) { return kit[drum].role ? kit[drum].role : SND_ROLE_OF[drum]; }

static void snd_drums_room(snd_drums_t *d, const snd_drum_t *kit, uint16_t *length)
{
    uint32_t left = SND_HISS_WORDS, own = 0;
    d->shots = SND_DRUMS;
    for (uint32_t i = 0; i < SND_DRUMS; i++) own |= kit[i].role || (kit[i].noise > 0.0f && !SND_HISS_LENGTH[i]);
    if (!own) {
        d->shots = SND_CLOSED_HAT;
        for (uint32_t i = 0; i < SND_DRUMS; i++) length[i] = SND_HISS_LENGTH[i];
        return;
    }
    for (uint32_t i = 0; i < SND_DRUMS; i++) {
        length[i] = kit[i].noise > 0.0f ? 2048 : 0;
        if (length[i] && kit[i].metal > 0.0f && d->shots == SND_DRUMS && d->closes >> i & 1u) { d->shots = (uint8_t)i; length[i] = 8192; }
        left -= length[i];
    }
    for (uint32_t size = 2048; size < 8192u; size *= 2u) for (;;) {
        uint32_t best = SND_DRUMS;
        for (uint32_t i = 0; i < SND_DRUMS; i++) if (length[i] == size && size <= left && (size == 2048u || kit[i].air_decay > 0.2f) && (best == SND_DRUMS || kit[i].air_decay > kit[best].air_decay)) best = i;
        if (best == SND_DRUMS) break;
        length[best] = (uint16_t)(size * 2u);
        left -= size;
    }
}

static void snd_drums_ring_on(snd_drums_t *d, uint32_t moved)
{
    for (uint32_t kept = 0; moved; kept++) {
        uint32_t loudest = SND_DRUMS;
        float most = -1.0f;
        for (uint32_t i = 0; i < SND_DRUMS; i++) {
            const snd_drum_voice_t *v = &d->voice[i];
            float loud = v->air * v->plan.noise * v->gain;
            if (moved >> i & 1u && (loudest == SND_DRUMS || loud > most)) { loudest = i; most = loud; }
        }
        if (kept >= SND_DRUMS_LIVE) { d->voice[loudest].air = 0.0f; d->voice[loudest].burst_left = 0; }
        moved &= ~(1u << loudest);
    }
}

SND_RARE static void snd_drums_kit(snd_drums_t *d, const snd_drum_t *kit)
{
    uint16_t length[SND_DRUMS], at = 0;
    uint32_t moved = 0;
    d->kit = kit;
    d->kicks = d->closes = d->closed = d->throws = 0;
    for (uint32_t i = 0; i < SND_DRUMS; i++) {
        uint32_t role = snd_drum_role(kit, i), bit = 1u << i;
        if (role & SND_ROLE_KICK) d->kicks |= (uint16_t)bit;
        if (role & SND_ROLE_CLOSES) d->closes |= (uint16_t)bit;
        if (role & SND_ROLE_CLOSED) d->closed |= (uint16_t)bit;
        if (role & SND_ROLE_THROWN) d->throws |= (uint16_t)bit;
    }
    uint8_t shots = d->shots;
    snd_drums_room(d, kit, length);
    for (uint32_t i = 0; i < SND_DRUMS; i++) {
        if (d->hiss_at[i] != at || d->hiss_length[i] != length[i] || (shots != d->shots && (i == shots || i == d->shots))) {
            d->voice[i].hiss.made = 0;
            if (d->voice[i].sounds && d->voice[i].looped) moved |= 1u << i;
        }
        d->hiss_at[i] = at;
        d->hiss_length[i] = length[i];
        at = (uint16_t)(at + length[i]);
        if (!d->voice[i].sounds) d->voice[i].other = 0;
    }
    snd_drums_ring_on(d, moved);
}

static void snd_drums_start(snd_drums_t *d, const snd_drum_t *kit, uint32_t seed)
{
    __builtin_memset(d, 0, sizeof *d);
    snd_sines_start();
    snd_drums_kit(d, kit);
    d->shapes = SND_UNSHAPED;
    d->seed = seed * 2654435761u + 1u;
    snd_rumble_start(&d->rumble);
    for (uint32_t i = 0; i < SND_DRUMS; i++) {
        d->voice[i].target[SND_DRUM_LEVEL] = d->voice[i].heard[SND_DRUM_LEVEL] = 1.0f;
    }
}

SND_RARE static void snd_drums_heal(snd_drums_t *d)
{
    for (uint32_t i = 0; i < SND_DRUMS; i++) {
        snd_drum_voice_t *v = &d->voice[i];
        float target[SND_DRUM_CONTROLS];
        for (uint32_t c = 0; c < SND_DRUM_CONTROLS; c++) target[c] = snd_sound_number(v->target[c]) ? v->target[c] : c == SND_DRUM_LEVEL ? 1.0f : 0.0f;
        __builtin_memset(v, 0, sizeof *v);
        for (uint32_t c = 0; c < SND_DRUM_CONTROLS; c++) v->target[c] = v->heard[c] = target[c];
    }
    snd_rumble_heal(&d->rumble);
    d->fall = d->rest[0] = d->rest[1] = d->rest[2] = d->rest[3] = 0.0f;
}

static float snd_drum_goal(const snd_drums_t *d, uint32_t drum, uint32_t control)
{
    const snd_drum_voice_t *v = &d->voice[drum];
    if (control >= SND_DRUM_REVERB && d->thrown[control - SND_DRUM_REVERB] >> drum & 1u) return 1.0f;
    float goal = v->target[control];
    if (!d->own || v->shaped >= SND_SHAPED_LOOPS) return goal;
    static const uint8_t own_of[SND_DRUM_CONTROLS] = {[SND_DRUM_DECAY] = SND_OWN_DECAY + 1, [SND_DRUM_COLOUR] = SND_OWN_FILTER + 1, [SND_DRUM_DRIVE] = SND_OWN_DRIVE + 1, [SND_DRUM_REVERB] = SND_OWN_REVERB + 1, [SND_DRUM_DELAY] = SND_OWN_DELAY + 1};
    if (!own_of[control]) return goal;
    float own = d->own[v->shaped].of[own_of[control] - 1u];
    if (own == 0.0f) return goal;
    return control == SND_DRUM_DECAY ? snd_clamp(goal + 3.0f * own, -3.0f, 3.0f) : snd_clamp(goal + own, control == SND_DRUM_COLOUR ? -1.0f : 0.0f, 1.0f);
}

static void snd_drum_settle(snd_drums_t *d, uint32_t drum)
{
    snd_drum_voice_t *v = &d->voice[drum];
    if (!v->turned) return;
    for (uint32_t c = 0; c < SND_DRUM_CONTROLS; c++) {
        float goal = snd_drum_goal(d, drum, c);
        if (v->heard[c] != goal && c < SND_DRUM_LEVEL) v->planned &= (uint8_t)~(1u << c);
        v->heard[c] = goal;
    }
    v->turned = 0;
}

static uint32_t snd_drum_gap(snd_drum_voice_t *v, const snd_drum_t *k)
{
    if (k->burst_gap <= 0.0f) return 440u;
    float gap = k->burst_gap * SND_RATE;
    if (k->vary > 0.0f) gap *= 1.0f + 0.25f * k->vary * snd_noise(&v->dice);
    return (uint32_t)snd_clamp(gap, 32.0f, 8820.0f);
}

static inline float snd_drum_burst(const snd_drum_t *k) { return k->burst_gap > 0.0f ? 3.0f * k->burst_gap : 0.03f; }

static void snd_drum_strike(snd_drums_t *d, snd_drum_voice_t *v, const snd_drum_t *k, uint32_t drum, uint32_t velocity)
{
    float hard = (float)velocity * (float)velocity * (1.0f / 16129.0f);
    v->struck = v->ringing = v->lean = 1.0f;
    v->swell = k->air_attack > 0.0f ? 0.0f : 1.0f;
    if (k->follow > 0.0f) v->struck = v->ringing = snd_mix(1.0f, 1.45f * hard, k->follow);
    v->drop = v->snap = v->air = v->struck;
    float moved = 0.0f;
    if (k->other_decay > 0.0f) {
        if (v->other) moved = k->other_note;
        v->other ^= 1u;
    }
    if (k->vary > 0.0f && !(d->kicks >> drum & 1u)) {
        moved += 0.35f * k->vary * snd_noise(&d->seed);
        v->ringing *= 1.0f + 0.3f * k->vary * snd_noise(&d->seed);
        v->air *= 1.0f - 0.15f * k->vary * (1.0f + snd_noise(&d->seed));
        v->dice = d->seed;
    }
    if (moved != 0.0f) v->lean = snd_pow2(moved * (1.0f / 12.0f));
}

static void snd_drum_hit_from(snd_drums_t *d, uint32_t drum, uint32_t velocity, uint32_t shaped)
{
    drum %= SND_DRUMS;
    snd_drum_voice_t *v = &d->voice[drum];
    const snd_drum_t *k = &d->kit[drum];
    if (v->shaped != shaped) { v->shaped = (uint8_t)shaped; v->turned = 1; }
    if (!v->sounds) snd_drum_settle(d, drum);
    d->rest[0] += v->last;
    d->rest[1] += v->last * snd_drum_of(d, drum)->side;
    if (v->of != k) v->other = 0;
    v->of = k;
    d->rest[2] += v->last * v->heard[SND_DRUM_REVERB];
    d->rest[3] += v->last * v->heard[SND_DRUM_DELAY];
    v->last = v->body = 0.0f;
    v->phase = v->ring = 0;
    for (uint32_t i = 0; i < 6; i++) v->metal[i] = 0x2AAAAAAAu * i;
    v->band[0] = v->band[1] = v->colour[0] = v->colour[1] = 0.0f;
    v->loud = 1.0f + k->hold;
    v->choke = 1.0f;
    snd_drum_strike(d, v, k, drum, velocity);
    v->burst_left = (uint32_t)k->bursts;
    v->burst_wait = snd_drum_gap(v, k);
    v->velocity = 0.2f + 0.8f * (float)velocity * (float)velocity * (1.0f / 16129.0f);
    v->gain = v->velocity * v->heard[SND_DRUM_LEVEL] * k->level * d->shapes[shaped];
    v->sounds = v->fresh = 1;
    v->leaves = 0;
    v->when = d->now;
    if (d->closes >> drum & 1u) for (uint32_t i = 0; i < SND_DRUMS; i++) if (d->closed >> i & 1u && i != drum) d->voice[i].choke = 0.0f;
}

static void snd_drum_hit(snd_drums_t *d, uint32_t drum, uint32_t velocity) { snd_drum_hit_from(d, drum, velocity, SND_SHAPED_LOOPS + 4u); }

enum { SND_FALL_LOUD, SND_FALL_AIR, SND_FALL_DROP, SND_FALL_SNAP, SND_FALL_OTHER, SND_FALLS = 6 };

static inline uint32_t snd_drum_turn(const snd_drum_voice_t *v, const snd_drum_t *k) { return k->other_decay > 0.0f && !v->other ? SND_FALL_OTHER : 0u; }

static inline float snd_drum_fall(const snd_drum_plan_t *p, uint32_t which, uint32_t n)
{
    return n == 32u ? p->falls[which][2] : n == 16u ? p->falls[which][1] : n == 8u ? p->falls[which][0] : snd_power(p->each[which], n);
}

enum { SND_PLAN_DECAY = 1u << SND_DRUM_DECAY, SND_PLAN_COLOUR = 1u << SND_DRUM_COLOUR, SND_PLAN_DRIVE = 1u << SND_DRUM_DRIVE, SND_PLANNED = (1u << SND_DRUM_LEVEL) - 1u, SND_PLAN_BODY = SND_PLANNED & ~(SND_PLAN_DECAY | SND_PLAN_COLOUR | SND_PLAN_DRIVE) };
enum { SND_RAMP_BASE, SND_RAMP_PUSH, SND_RAMP_HELD, SND_RAMP_INDEX, SND_RAMP_LOW, SND_RAMP_HIGH, SND_RAMP_WET, SND_RAMP_HOT, SND_RAMP_HOT_HELD, SND_RAMP_FOLD };

static __attribute__((noinline)) void snd_drum_plan_decay(snd_drum_voice_t *v, const snd_drum_t *k)
{
    snd_drum_plan_t *s = &v->plan;
    float longer = snd_pow2(v->heard[SND_DRUM_DECAY]);
    int open = v->choke > 0.5f;
    s->choke = v->choke;
    s->each[SND_FALL_LOUD] = snd_fall(open ? k->decay * longer : 0.02f, 1);
    s->each[SND_FALL_AIR] = snd_fall(open ? k->air_decay * longer : 0.02f, 1);
    s->each[SND_FALL_DROP] = snd_fall(k->drop_time * (longer < 1.0f ? longer : 1.0f), 1);
    s->each[SND_FALL_SNAP] = snd_fall(0.012f, 1);
    if (k->other_decay > 0.0f) {
        s->each[SND_FALL_OTHER + SND_FALL_LOUD] = snd_fall(open ? k->decay * longer * k->other_decay : 0.02f, 1);
        s->each[SND_FALL_OTHER + SND_FALL_AIR] = snd_fall(open ? k->air_decay * longer * k->other_decay : 0.02f, 1);
    }
    for (uint32_t i = 0; i < (k->other_decay > 0.0f ? (uint32_t)SND_FALLS : (uint32_t)SND_FALL_OTHER); i++) {
        float x = s->each[i] * s->each[i];
        x *= x;
        s->falls[i][0] = x * x;
        s->falls[i][1] = s->falls[i][0] * s->falls[i][0];
        s->falls[i][2] = s->falls[i][1] * s->falls[i][1];
    }
}

static __attribute__((noinline)) void snd_drum_plan_colour(snd_drum_voice_t *v)
{
    float colour = v->heard[SND_DRUM_COLOUR], *goal = v->plan.goal;
    goal[SND_RAMP_LOW] = colour < 0.0f ? 1.0f - snd_pow2(-9.0647f * snd_clamp(0.45f * snd_pow2(9.0f * colour), 0.0f, 0.45f)) : 1.0f;
    goal[SND_RAMP_HIGH] = colour > 0.0f ? 1.0f - snd_pow2(-9.0647f * snd_clamp(0.0002f * snd_pow2(9.0f * colour), 0.0f, 0.2f)) : 0.0f;
}

static __attribute__((noinline)) void snd_drum_plan_drive(snd_drum_voice_t *v)
{
    float drive = v->heard[SND_DRUM_DRIVE], hot = snd_pow2(4.0f * drive), *goal = v->plan.goal;
    goal[SND_RAMP_WET] = snd_clamp(drive * 12.0f, 0.0f, 1.0f);
    goal[SND_RAMP_HOT] = hot;
    goal[SND_RAMP_HOT_HELD] = 1.0f / (snd_sat(0.6f * hot) * 1.4f);
    goal[SND_RAMP_FOLD] = snd_clamp((drive - 0.6f) * 2.5f, 0.0f, 1.0f);
}

SND_RARE static void snd_drum_plan_body(snd_drum_voice_t *v, const snd_drum_t *k, float moved)
{
    static const float metal_note[6] = {0.0f, 6.82f, 10.18f, 16.18f, 16.75f, 23.55f};
    snd_drum_plan_t *s = &v->plan;
    float shape = v->heard[SND_DRUM_SHAPE], hard = shape > 0.0f ? shape : 0.0f, soft = shape < 0.0f ? -shape : 0.0f;
    float ring = v->heard[SND_DRUM_RING], tune = v->heard[SND_DRUM_TUNE] + moved, push = k->push * (1.0f + 5.0f * hard) * (1.0f - 0.5f * soft);
    float was[8] = {s->a[0], s->a[1], s->a[2], s->out[0], s->out[1], s->metal, s->white, k->metal > 0.0f ? s->tune + s->note : 0.0f};
    s->tune = moved;
    s->note = k->note + tune - moved;
    s->drop = k->drop * (1.0f - 0.6f * soft);
    s->snap = k->snap * (1.0f + hard) * (1.0f - soft);
    s->swell = k->air_attack > 0.0f ? 1.0f / (k->air_attack * SND_RATE) : 0.0f;
    s->noise = k->noise * (1.0f + 0.8f * hard) * (1.0f - 0.4f * soft);
    s->click = (k->click + 0.6f * hard) * (1.0f - soft) * 0.5f;
    s->metal = k->metal * (0.166667f + 0.1f * ring) * 3.0f;
    s->white = k->metal > 0.0f ? 1.0f - k->metal * (0.5f + 0.5f * ring) : 1.0f;
    float g = snd_tan(snd_note_turns(snd_clamp(k->air + 0.7f * tune + 12.0f * hard - 14.0f * soft, 20.0f, 134.0f))), damp = k->air_width * (1.0f - 0.75f * ring);
    s->a[0] = 1.0f / (1.0f + g * (g + damp));
    s->a[1] = g * s->a[0];
    s->a[2] = g;
    s->out[0] = k->air_high;
    s->out[1] = damp * (1.0f - 2.0f * k->air_high);
    s->goal[SND_RAMP_BASE] = snd_note_turns(k->note + tune);
    s->goal[SND_RAMP_PUSH] = push;
    s->goal[SND_RAMP_HELD] = k->tone / snd_sat(push < 1.6f ? push : 1.6f);
    s->goal[SND_RAMP_INDEX] = (k->ring + 1.6f * ring * ring) * 20861.4f;
    if (k->metal > 0.0f) for (uint32_t m = 0; m < 6; m++) s->metal_step[m] = snd_step(snd_note_turns(k->note + tune + metal_note[m]));
    const float now[8] = {s->a[0], s->a[1], s->a[2], s->out[0], s->out[1], s->metal, s->white, k->metal > 0.0f ? s->tune + s->note : 0.0f};
    for (uint32_t i = 0; i < 8; i++) if (now[i] != was[i]) v->hiss.made = 0;
}

static void snd_drum_plan(snd_drum_voice_t *v, const snd_drum_t *k, float moved)
{
    if (v->plan.kit != k) v->planned = 0;
    if (v->plan.tune != moved) v->planned &= (uint8_t)~SND_PLAN_BODY;
    if (v->plan.choke != v->choke) v->planned &= (uint8_t)~SND_PLAN_DECAY;
    if ((v->planned & SND_PLAN_BODY) != SND_PLAN_BODY) snd_drum_plan_body(v, k, moved);
    if (!(v->planned & SND_PLAN_DECAY)) snd_drum_plan_decay(v, k);
    if (!(v->planned & SND_PLAN_COLOUR)) snd_drum_plan_colour(v);
    if (!(v->planned & SND_PLAN_DRIVE)) snd_drum_plan_drive(v);
    v->plan.kit = k;
    v->planned = SND_PLANNED;
}

typedef struct { float push, push_up, amp, amp_up, last; uint32_t phase, step, bend, ring, ring_step, ring_bend, turn, turn_up; } snd_strike_t;

static inline __attribute__((always_inline)) float *snd_drum_wave(snd_strike_t *s, float *out, uint32_t n, int ringing, int hot, int bending)
{
    uint32_t phase = s->phase, step = s->step, bend = s->bend, ring = s->ring, ring_step = s->ring_step, ring_bend = s->ring_bend, turn = s->turn, turn_up = s->turn_up;
    float push = s->push * (1.0f / 32767.0f), push_up = s->push_up * (1.0f / 32767.0f), amp = s->amp, amp_up = s->amp_up, last = s->last;
    SND_EIGHTS(i, n, 1u, SND_FOUR) {
        uint32_t at = phase;
        amp += amp_up;
        if (ringing) {
            turn += turn_up;
            at += turn * (uint32_t)snd_sine_near(ring);
            ring_step += ring_bend;
            ring += ring_step;
        }
        if (bending) push += push_up;
        float x = (float)snd_sine_of(at) * push;
        if (hot) x = snd_clamp(x, -1.875f, 1.875f);
        float z = x * x;
        x = x * (1.0f - z * (0.18962963f - z * 0.01618173f)) * amp;
        *out++ += x;
        last = x;
        step += bend;
        phase += step;
    }
    s->last = last;
    s->phase = phase;
    s->ring = ring;
    return out;
}

static inline __attribute__((always_inline)) float *snd_drum_wave_slow(snd_strike_t *s, float *out, uint32_t n, int ringing, int hot, int dull)
{
    uint32_t phase = s->phase, step = s->step, bend = s->bend, ring = s->ring, ring_step = s->ring_step, ring_bend = s->ring_bend, turn = s->turn, turn_up = s->turn_up;
    float push = s->push * (1.0f / 32767.0f), amp = s->amp, amp_up = s->amp_up + s->amp_up, was = s->last;
    SND_EIGHTS(i, n, 2u, SND_TWO) {
        uint32_t at = phase + step;
        amp += amp_up;
        if (ringing) {
            turn += turn_up + turn_up;
            at += turn * (uint32_t)snd_sine_near(ring + ring_step);
            ring += ring_step + ring_step + ring_bend;
            ring_step += ring_bend + ring_bend;
        }
        float x = (float)snd_sine_of(at) * push;
        if (hot) x = snd_clamp(x, -1.875f, 1.875f);
        float z = x * x;
        x = x * (1.0f - z * (0.18962963f - z * 0.01618173f)) * amp;
        if (dull) out[i >> 1] += x;
        else { out[i] += 0.5f * (was + x); out[i + 1u] += x; }
        was = x;
        phase += step + step + bend;
        step += bend + bend;
    }
    s->last = was;
    s->phase = phase;
    s->ring = ring;
    return out + (dull ? n >> 1 : n);
}

static float snd_drum_body(snd_drum_voice_t *v, const snd_drum_t *k, float *into, uint32_t n, float gain, float gain_up, int dull)
{
    const snd_drum_plan_t *p = &v->plan;
    float whole[SND_BLOCK], *out = into;
    const float *goal = p->goal, sweep = p->snap * v->snap * v->ramp[SND_RAMP_BASE];
    const uint32_t SPAN = sweep > 0.01f ? 8u : sweep > 0.0015f || p->drop * v->drop * v->ramp[SND_RAMP_BASE] > 0.004f ? 16u : 32u;
    float over = 1.0f / (float)n, drop = v->drop, snap = v->snap, loud = v->loud, base = v->ramp[SND_RAMP_BASE] * v->lean, base_goal = goal[SND_RAMP_BASE] * v->lean, push = v->ramp[SND_RAMP_PUSH];
    float held = v->ramp[SND_RAMP_HELD], index = v->ramp[SND_RAMP_INDEX] * v->ringing, index_goal = goal[SND_RAMP_INDEX] * v->ringing;
    uint32_t loud_fall = SND_FALL_LOUD + snd_drum_turn(v, k);
    float turns = snd_clamp(base * (1.0f + p->drop * drop + p->snap * snap), 0.0f, 0.4f) * 4294967296.0f, amp = (loud < 1.0f ? loud : 1.0f) * held * gain;
    float bent = (loud < 1.0f ? loud : 1.0f) * index;
    float drop_fall = snd_drum_fall(p, SND_FALL_DROP, SPAN), snap_fall = snd_drum_fall(p, SND_FALL_SNAP, SPAN), fall = snd_drum_fall(p, loud_fall, SPAN);
    int ringing = index > 0.0f || index_goal > 0.0f, hot = push > 1.875f || goal[SND_RAMP_PUSH] > 1.875f;
    snd_strike_t s = {.phase = v->phase, .ring = v->ring, .last = v->body * gain};
    for (uint32_t done = 0; done < n && done < SND_BLOCK;) {
        uint32_t span = n < SPAN ? n : SPAN;
        if (span < SPAN) { drop_fall = snd_power(p->each[SND_FALL_DROP], span); snap_fall = snd_power(p->each[SND_FALL_SNAP], span); fall = snd_power(p->each[loud_fall], span); }
        done += span;
        SND_UNTOLD(span);
        float x = (float)done * over, each = span == 32u ? 0.03125f : 1.0f / (float)span, top = 128849019.0f;
        drop *= drop_fall;
        snap *= snap_fall;
        loud *= fall;
        float full = loud < 1.0f ? loud : 1.0f;
        float turns_now = snd_clamp(snd_mix(base, base_goal, x) * (1.0f + p->drop * drop + p->snap * snap), 0.0f, 0.4f) * 4294967296.0f;
        float amp_now = full * snd_mix(held, goal[SND_RAMP_HELD], x) * (gain + gain_up * (float)done), bent_now = full * snd_mix(index, index_goal, x);
        float bend = (turns_now - turns) * each;
        s.push_up = (goal[SND_RAMP_PUSH] - push) * over;
        s.push = push + s.push_up * (float)(done - span);
        s.amp = amp;
        s.amp_up = (amp_now - amp) * each;
        s.step = (uint32_t)turns;
        s.bend = (uint32_t)(int32_t)bend;
        if (ringing) {
            s.ring_step = (uint32_t)(turns * k->ratio);
            s.ring_bend = (uint32_t)(int32_t)(bend * k->ratio);
            s.turn = (uint32_t)bent;
            s.turn_up = (uint32_t)(int32_t)((bent_now - bent) * each);
            top = 193273528.0f / (1.0f + k->ratio * (2.0f + bent * (1.0f / 20861.4f)));
        }
        int slow = push == goal[SND_RAMP_PUSH] && !(span & 3u) && (turns > turns_now ? turns : turns_now) < top;
        if (dull && !(span & 1u)) {
            if (slow && ringing) into = snd_drum_wave_slow(&s, into, span, 1, 1, 1);
            else if (slow) into = snd_drum_wave_slow(&s, into, span, 0, 1, 1);
            if (slow) { turns = turns_now; amp = amp_now; bent = bent_now; continue; }
            SND_FOUR
            for (uint32_t i = 0; i < SND_BLOCK; i++) whole[i] = 0.0f;
            out = whole;
        }
        if (slow && ringing) out = snd_drum_wave_slow(&s, out, span, 1, 1, 0);
        else if (slow) out = snd_drum_wave_slow(&s, out, span, 0, 1, 0);
        else if (ringing) {
            if (push != goal[SND_RAMP_PUSH]) out = snd_drum_wave(&s, out, span, 1, 1, 1);
            else if (hot) out = snd_drum_wave(&s, out, span, 1, 1, 0);
            else out = snd_drum_wave(&s, out, span, 1, 0, 0);
        } else if (push != goal[SND_RAMP_PUSH]) out = snd_drum_wave(&s, out, span, 0, 1, 1);
        else if (hot) out = snd_drum_wave(&s, out, span, 0, 1, 0);
        else out = snd_drum_wave(&s, out, span, 0, 0, 0);
        if (dull) SND_EIGHTS(i, span, 2u, SND_TWO) *into++ += whole[i + 1u];
        turns = turns_now;
        amp = amp_now;
        bent = bent_now;
    }
    v->phase = s.phase;
    v->ring = s.ring;
    v->loud = loud;
    gain += gain_up * (float)n;
    v->body = gain > 1e-6f ? s.last / gain : 0.0f;
    return s.last;
}

static void snd_drum_flips(uint32_t *metal, const uint32_t *steps, float level, float *flips, uint32_t n)
{
    float sum = 0.0f;
    SND_FOUR
    for (uint32_t i = 0; i < SND_BLOCK; i++) flips[i] = 0.0f;
    for (uint32_t m = 0; m < 6; m++) {
        uint32_t step = steps[m], phase = metal[m] + step, twice = phase << 1, pace = step << 1;
        float side = phase >> 31 ? -level : level;
        sum += side;
        if (!pace) continue;
        for (uint32_t next = ~twice / pace + 1u, i = next; i < n && i < SND_BLOCK; i += next) {
            twice += pace * next;
            side = -side;
            flips[i] += side + side;
            next = ~twice / pace + 1u;
        }
        metal[m] += step * n;
    }
    flips[0] = sum;
}

static inline __attribute__((always_inline)) void snd_drum_hiss(snd_drum_voice_t *v, const snd_drum_t *k, uint32_t *seed_at, const float *flips, float *out, uint32_t n, int metal, int click, int rising)
{
    const snd_drum_plan_t *p = &v->plan;
    uint32_t seed = *seed_at;
    float b0 = v->band[0], b1 = v->band[1], a1 = p->a[0], a2 = p->a[1], g = p->a[2], c0 = p->out[0], c1 = p->out[1];
    float white = p->white * (1.0f / 2147483648.0f), tick = click ? v->snap * p->click * (1.0f / 2147483648.0f) : 0.0f, tick_fall = p->each[SND_FALL_SNAP], sum = 0.0f, burst_fall = snd_fall(snd_drum_burst(k), 1), swell = v->swell, swell_up = p->swell;
    uint32_t air_fall = SND_FALL_AIR + snd_drum_turn(v, k);
    for (uint32_t left = n, turns = 0; left && turns < SND_BLOCK; turns++) {
        uint32_t span = v->burst_left && v->burst_wait < left ? v->burst_wait : left;
        SND_UNTOLD(span);
        float loud = v->air * p->noise, fall = v->burst_left ? burst_fall : p->each[air_fall];
        left -= span;
        if (span == SND_BLOCK) {
            SND_EACH(i, SND_BLOCK, SND_FOUR) {
                seed = seed * 1664525u + 1013904223u;
                float raw = (float)(int32_t)seed, x = raw * white;
                if (metal) { sum += *flips++; x += sum; }
                float v3 = x - b1, v1 = a1 * b0 + a2 * v3, v2 = b1 + g * v1;
                b0 = v1 + v1 - b0;
                b1 = v2 + v2 - b1;
                float y = (c0 * (x - v2) + c1 * v1) * loud;
                if (rising) { y *= swell; swell = swell + swell_up < 1.0f ? swell + swell_up : 1.0f; }
                loud *= fall;
                if (click) { tick *= tick_fall; y += raw * tick; }
                *out++ += y;
            }
        } else for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) {
            seed = seed * 1664525u + 1013904223u;
            float raw = (float)(int32_t)seed, x = raw * white;
            if (metal) { sum += *flips++; x += sum; }
            float v3 = x - b1, v1 = a1 * b0 + a2 * v3, v2 = b1 + g * v1;
            b0 = v1 + v1 - b0;
            b1 = v2 + v2 - b1;
            float y = (c0 * (x - v2) + c1 * v1) * loud;
            if (rising) { y *= swell; swell = swell + swell_up < 1.0f ? swell + swell_up : 1.0f; }
            loud *= fall;
            if (click) { tick *= tick_fall; y += raw * tick; }
            *out++ += y;
        }
        v->air *= v->burst_left ? snd_power(fall, span) : snd_drum_fall(p, air_fall, span);
        if (v->burst_left && !(v->burst_wait -= span)) { v->burst_wait = snd_drum_gap(v, k); v->burst_left--; v->air = v->struck; }
    }
    v->band[0] = snd_quiet(b0);
    v->band[1] = snd_quiet(b1);
    if (rising) v->swell = swell;
    *seed_at = seed;
}

enum { SND_LOOP_STRAYS, SND_LOOP_JUMPS };

static float snd_drum_loop(snd_drum_voice_t *v, const snd_drum_t *k, const int8_t *loop, uint32_t length, int strays, float *out, uint32_t n, float gain, float gain_up)
{
    const snd_drum_plan_t *p = &v->plan;
    float size = p->noise * v->hiss.size, last = 0.0f, swell = v->swell;
    uint32_t air_fall = SND_FALL_AIR + snd_drum_turn(v, k);
    uint32_t from = v->from < length ? v->from : 0u, until = strays == SND_LOOP_STRAYS && v->until > from && v->until <= length ? v->until : length;
    for (uint32_t turns = 0; n && turns < SND_BLOCK; turns++) {
        uint32_t span = v->burst_left && v->burst_wait < n ? v->burst_wait : n;
        if (span > until - from) span = until - from;
        float air = v->air * (v->burst_left ? snd_fall(snd_drum_burst(k), span) : snd_drum_fall(p, air_fall, span));
        float each = span == 32u ? 0.03125f : 1.0f / (float)span, amp = v->rises ? 0.0f : v->air * size * gain * swell;
        v->rises = 0;
        gain += gain_up * (float)span;
        if (swell < 1.0f) swell = swell + p->swell * (float)span < 1.0f ? swell + p->swell * (float)span : 1.0f;
        float up = (air * size * gain * swell - amp) * each;
        const int8_t *at = loop + from;
        SND_UNTOLD(span);
        if (span == SND_BLOCK) {
            SND_FOUR
            for (uint32_t i = 0; i < SND_BLOCK; i++) {
                last = (float)at[i] * amp;
                amp += up;
                out[i] += last;
            }
        } else for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) {
            last = (float)at[i] * amp;
            amp += up;
            out[i] += last;
        }
        v->air = air;
        if (v->burst_left && !(v->burst_wait -= span)) { v->burst_wait = snd_drum_gap(v, k); v->burst_left--; v->air = v->struck; }
        from += span;
        if (from >= until) {
            from = 0;
            if (strays == SND_LOOP_JUMPS) {
                v->began = v->began * 1664525u + 1013904223u;
                from = (v->began >> 20) & (((length + 1u) >> 1) - 1u) & ~3u;
            } else {
                uint32_t dice = v->shot = v->shot * 1664525u + 1013904223u, half = length >> 1;
                from = (dice >> 20) & (half - 1u) & ~3u;
                until = from + (half >> 1) + ((dice >> 8) & ((half >> 1) - 1u));
            }
        }
        out += span;
        n -= span;
    }
    v->from = from;
    v->until = until;
    v->swell = swell;
    return last;
}

static void snd_drum_make(snd_drums_t *d, uint32_t drum, uint32_t n)
{
    snd_drum_voice_t *v = &d->voice[drum];
    snd_hiss_t *h = &v->hiss;
    const snd_drum_plan_t *p = &v->plan;
    uint32_t length = d->hiss_length[drum], made = h->made, seed = h->seed, end = made < SND_HISS_TRIED ? SND_HISS_TRIED : length + SND_HISS_TRIED;
    int8_t *loop = d->loops + d->hiss_at[drum];
    uint32_t step[6];
    int shots = drum == d->shots;
    int tuned = p->metal > 0.0f;
    if (tuned) for (uint32_t m = 0; m < 6; m++) step[m] = shots ? p->metal_step[m] : (p->metal_step[m] + (1u << 31) / length) & ~(0xFFFFFFFFu / length);
    if (!made) {
        h->band[0] = h->band[1] = h->peak = 0.0f;
        seed = tuned && !shots ? 0u : 1u;
        for (uint32_t m = 0; tuned && m < 6; m++) h->metal[m] = 0x2AAAAAAAu * m - step[m] * SND_HISS_TRIED;
    }
    float b0 = h->band[0], b1 = h->band[1], a0 = p->a[0], a1 = p->a[1], a2 = p->a[2], c0 = p->out[0], c1 = p->out[1], over = h->peak > 0.0f ? 127.0f / h->peak : 0.0f;
    uint32_t taps = length == 2048u ? 0x500u : length == 4096u ? 0x829u : 0x100Du, top = length == 2048u ? 10u : length == 4096u ? 11u : 12u;
    if (shots) { taps = 0x829u; top = 11u; }
    for (uint32_t turns = 0; n && made < end && turns < 64u; turns++) {
        float x[SND_BLOCK + 1];
        uint32_t part = shots && made >= SND_HISS_TRIED ? length / 2u : length + SND_HISS_TRIED, into = shots && made >= SND_HISS_TRIED ? (made - SND_HISS_TRIED) & (part - 1u) : 0u;
        uint32_t span = n < SND_BLOCK ? n : SND_BLOCK;
        if (span > end - made) span = end - made;
        if (made < SND_HISS_TRIED && span > SND_HISS_TRIED - made) span = SND_HISS_TRIED - made;
        if (shots && made >= SND_HISS_TRIED && span > part - into) span = part - into;
        SND_UNTOLD(span);
        int second = shots && made >= SND_HISS_TRIED + length / 2u;
        if (shots && made >= SND_HISS_TRIED && !into) {
            b0 = b1 = 0.0f;
            for (uint32_t m = 0; m < 6; m++) h->metal[m] = 0x2AAAAAAAu * m;
        }
        if (tuned && !second) snd_drum_flips(h->metal, step, p->metal, x, span);
        else if (span == SND_BLOCK) SND_EACH(i, SND_BLOCK, SND_FOUR) x[i] = 0.0f;
        else for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) x[i] = 0.0f;
        for (uint32_t i = 1; tuned && !second && i < span && i < SND_BLOCK; i++) x[i] += x[i - 1u];
        if (tuned && !shots) for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) x[i] += snd_noise(&seed) * p->white;
        else if (!shots || made < SND_HISS_TRIED || second) {
            float up = p->white * 0.57735027f, down = -up;
            for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) {
                uint32_t odd = seed & taps;
                odd ^= odd >> 8;
                odd ^= odd >> 4;
                odd = 0x6996u >> (odd & 15u) & 1u;
                x[i] += odd ? up : down;
                seed = (seed << 1 | odd) & ((2u << top) - 1u);
            }
        }
        if (span == SND_BLOCK) {
            SND_EACH(i, SND_BLOCK, SND_FOUR) {
                float v3 = x[i] - b1, v1 = a0 * b0 + a1 * v3, v2 = b1 + a2 * v1;
                b0 = v1 + v1 - b0;
                b1 = v2 + v2 - b1;
                x[i] = c0 * (x[i] - v2) + c1 * v1;
            }
        } else for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) {
            float v3 = x[i] - b1, v1 = a0 * b0 + a1 * v3, v2 = b1 + a2 * v1;
            b0 = v1 + v1 - b0;
            b1 = v2 + v2 - b1;
            x[i] = c0 * (x[i] - v2) + c1 * v1;
        }
        if (made < SND_HISS_TRIED) for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) { float size = snd_abs(x[i]) * 1.2f; if (size > h->peak) h->peak = size; }
        else if (span == SND_BLOCK) {
            SND_EACH(i, SND_BLOCK, SND_FOUR) {
                float y = snd_clamp(x[i] * over, -127.0f, 127.0f);
                loop[made - SND_HISS_TRIED + i] = (int8_t)(int32_t)(y < 0.0f ? y - 0.5f : y + 0.5f);
            }
        } else for (uint32_t i = 0; i < span && i < SND_BLOCK; i++) { float y = snd_clamp(x[i] * over, -127.0f, 127.0f); loop[made - SND_HISS_TRIED + i] = (int8_t)(int32_t)(y < 0.0f ? y - 0.5f : y + 0.5f); }
        made += span;
        n -= span;
    }
    if (made == end && end > SND_HISS_TRIED) {
        h->filled = 1;
        h->size = h->peak * (1.0f / 127.0f);
    }
    h->band[0] = snd_quiet(b0);
    h->band[1] = snd_quiet(b1);
    h->made = made;
    h->seed = seed;
}

static int snd_drum_lacks(const snd_drums_t *d, uint32_t drum)
{
    const snd_drum_voice_t *v = &d->voice[drum];
    const snd_drum_t *k = &d->kit[drum];
    return snd_drum_of(d, drum) == k && k->noise > 0.0f && d->hiss_length[drum] && v->planned == SND_PLANNED && v->plan.kit == k && v->hiss.made < d->hiss_length[drum] + (uint32_t)SND_HISS_TRIED;
}

static uint32_t snd_drums_next(const snd_drums_t *d)
{
    for (uint32_t i = 0; i < SND_DRUMS; i++) if (d->voice[i].sounds && snd_drum_lacks(d, i)) return i;
    return d->making % SND_DRUMS;
}

static uint32_t snd_drums_made_at_once(const snd_drums_t *d, uint32_t sounding) { return d->hurried ? 32u : sounding > 3u ? 64u : 128u; }

static void snd_drums_ahead(snd_drums_t *d, uint32_t sounding)
{
    uint32_t drum = snd_drums_next(d);
    snd_drum_voice_t *v = &d->voice[drum];
    const snd_drum_t *k = snd_drum_of(d, drum);
    if (!v->sounds) {
        snd_drum_settle(d, drum);
        if (v->planned != SND_PLANNED || v->plan.kit != k || v->plan.tune != d->fall || v->plan.choke != 1.0f) { v->choke = 1.0f; snd_drum_plan(v, k, d->fall); return; }
    }
    if (snd_drum_lacks(d, drum)) snd_drum_make(d, drum, snd_drums_made_at_once(d, sounding));
    else d->making = (drum + 1u) % SND_DRUMS;
}

static inline __attribute__((always_inline)) void snd_drum_drive(snd_drum_voice_t *v, float *out, uint32_t n, int moving, int folding)
{
    const float *goal = v->plan.goal, *was = v->ramp, bend = 0.7f / 32767.0f;
    float over = 1.0f / (float)n, hot = was[SND_RAMP_HOT], dry = 1.0f - was[SND_RAMP_WET];
    float torn = was[SND_RAMP_WET] * (1.0f - was[SND_RAMP_FOLD]) * was[SND_RAMP_HOT_HELD], folded = was[SND_RAMP_WET] * was[SND_RAMP_FOLD] * bend;
    float hot_up = (goal[SND_RAMP_HOT] - hot) * over, dry_up = (1.0f - goal[SND_RAMP_WET] - dry) * over;
    float torn_up = (goal[SND_RAMP_WET] * (1.0f - goal[SND_RAMP_FOLD]) * goal[SND_RAMP_HOT_HELD] - torn) * over, folded_up = (goal[SND_RAMP_WET] * goal[SND_RAMP_FOLD] * bend - folded) * over;
    SND_EACH(i, n, SND_FOUR) {
        if (moving) { hot += hot_up; dry += dry_up; torn += torn_up; if (folding) folded += folded_up; }
        float x = out[i], driven = x * hot, y = x * dry + snd_sat(driven) * torn;
        if (folding) y += (float)snd_sine_of((uint32_t)(int32_t)(snd_clamp(driven, -4.88f, 4.88f) * 429496729.6f)) * folded;
        out[i] = y;
    }
}

static void snd_drum_tick(snd_drums_t *d, snd_drum_voice_t *v, float *out, uint32_t n, float gain, float gain_up)
{
    const snd_drum_plan_t *p = &v->plan;
    (void)d;
    uint32_t seed = v->seed;
    float amp = v->snap * p->click * (1.0f / 2147483648.0f) * p->each[SND_FALL_SNAP] * gain;
    float up = (v->snap * snd_drum_fall(p, SND_FALL_SNAP, n) * p->click * (1.0f / 2147483648.0f) * (gain + gain_up * (float)n) - amp) / (float)n;
    SND_EACH(i, n, SND_FOUR) {
        seed = seed * 1664525u + 1013904223u;
        out[i] += (float)(int32_t)seed * amp;
        amp += up;
    }
    v->seed = seed;
}

static inline __attribute__((always_inline)) float snd_drum_tilt(snd_drum_voice_t *v, float *out, uint32_t n, int half, int dulls, int thins)
{
    float over = 1.0f / (float)n, low = v->ramp[SND_RAMP_LOW], high = v->ramp[SND_RAMP_HIGH], goal[SND_RAMP_HIGH + 1] = {[SND_RAMP_LOW] = v->plan.goal[SND_RAMP_LOW], [SND_RAMP_HIGH] = v->plan.goal[SND_RAMP_HIGH]};
    if (half) {
        low *= 2.0f - low;
        high = (high + high) / (1.0f + high);
        goal[SND_RAMP_LOW] *= 2.0f - goal[SND_RAMP_LOW];
        goal[SND_RAMP_HIGH] = 2.0f * goal[SND_RAMP_HIGH] / (1.0f + goal[SND_RAMP_HIGH]);
    }
    float dull = v->colour[0], deep = v->colour[1], low_up = (goal[SND_RAMP_LOW] - low) * over, high_up = (goal[SND_RAMP_HIGH] - high) * over;
    SND_EACH(i, n, SND_FOUR) {
        if (dulls) { low += low_up; dull += low * (out[i] - dull); }
        else dull = out[i];
        if (thins) { high += high_up; deep += high * (dull - deep); out[i] = dull - deep; }
        else out[i] = dull;
    }
    v->colour[0] = snd_quiet(dull);
    v->colour[1] = snd_quiet(deep);
    return out[n - 1u];
}

static void snd_drum_colour(snd_drum_voice_t *v, float *out, uint32_t n, int half)
{
    const float *goal = v->plan.goal;
    int dulls = v->ramp[SND_RAMP_LOW] < 1.0f || goal[SND_RAMP_LOW] < 1.0f, thins = v->ramp[SND_RAMP_HIGH] > 0.0f || goal[SND_RAMP_HIGH] > 0.0f || v->colour[1] != 0.0f;
    if (dulls && thins) snd_drum_tilt(v, out, n, half, 1, 1);
    else if (dulls) snd_drum_tilt(v, out, n, half, 1, 0);
    else snd_drum_tilt(v, out, n, half, 0, 1);
}

static void snd_drum_ready(snd_drums_t *d, uint32_t drum, uint32_t n)
{
    snd_drum_voice_t *v = &d->voice[drum];
    const snd_drum_t *k = snd_drum_of(d, drum);
    if (!v->turned) v->late = 0;
    else if (d->crowded && (drum ^ d->turn) & 1u) v->late = 1;
    else {
        float share = 0.0045f * (float)(v->late ? n + n : n);
        v->turned = v->late = 0;
        for (uint32_t c = 0; c < SND_DRUM_CONTROLS; c++) {
            float was = v->heard[c], goal = snd_drum_goal(d, drum, c);
            if (was == goal) continue;
            v->heard[c] = snd_near(was, goal, share);
            v->turned = 1;
            if (c < SND_DRUM_LEVEL) v->planned &= (uint8_t)~(1u << c);
        }
    }
    if (v->planned != SND_PLANNED || v->plan.kit != k || v->plan.tune != d->fall || v->plan.choke != v->choke) {
        snd_drum_plan(v, k, d->fall);
        v->moving = 1;
    }
    if (v->fresh || v->moving) {
        v->moving = 0;
        for (uint32_t c = 0; c < SND_DRUM_RAMPS; c++) {
            if (v->fresh) v->ramp[c] = v->plan.goal[c];
            v->moving |= v->ramp[c] != v->plan.goal[c];
        }
    }
    int room = k->noise > 0.0f && d->hiss_length[drum], made = room && v->hiss.made == d->hiss_length[drum] + (uint32_t)SND_HISS_TRIED;
    int stale = room && k == &d->kit[drum] && v->hiss.filled && !made && d->live >= (d->crowded ? 0u : (uint32_t)SND_DRUMS_LIVE);
    if (v->fresh) {
        v->looped = (uint8_t)(made || stale);
        v->rises = k->bursts > 0.0f;
        if (v->looped) {
            snd_noise(&d->seed);
            v->until = 0;
            v->shot = drum == d->shots ? 0u : d->seed;
            uint32_t within = d->hiss_length[drum] / (drum == d->shots ? 2u : 1u) - 1u, near = within >> 4;
            v->from = (d->seed >> 16) & within;
            if (((v->from - v->began + near) & within) <= 2u * near) v->from = (v->from + (within >> 1)) & within;
            v->began = v->from;
        }
    } else if (!made && !stale) v->looped = 0;
    int live = v->plan.noise > 0.0f && !v->looped;
    if (k->noise > 0.0f && !v->looped) d->live++;
    if (live || (v->plan.click > 0.0f && v->snap > 1e-4f)) {
        v->seed = d->seed;
        d->seed = snd_noise_after(d->seed, n);
    }
    v->fresh = 0;
}

static void snd_drum_block(snd_drums_t *d, uint32_t drum, float *to, uint32_t n)
{
    snd_drum_voice_t *v = &d->voice[drum];
    const snd_drum_t *k = snd_drum_of(d, drum);
    const snd_drum_plan_t *p = &v->plan;
    const float *goal = p->goal;
    float one[SND_BLOCK], *out = to, over = n == 32u ? 0.03125f : 1.0f / (float)n, last = 0.0f;
    float gain = v->gain, now = v->velocity * v->heard[SND_DRUM_LEVEL] * k->level * d->shapes[v->shaped], up = (now - gain) * over;
    int driven = v->ramp[SND_RAMP_WET] > 0.0f || goal[SND_RAMP_WET] > 0.0f, live = p->noise > 0.0f && !v->looped;
    int coloured = v->ramp[SND_RAMP_LOW] < 1.0f || goal[SND_RAMP_LOW] < 1.0f || v->ramp[SND_RAMP_HIGH] > 0.0f || goal[SND_RAMP_HIGH] > 0.0f || v->colour[1] != 0.0f;
    int apart = driven || live || coloured, ticks = p->click > 0.0f && v->snap > 1e-4f;
    float own = apart ? 1.0f : gain, own_up = apart ? 0.0f : up, whole[SND_BLOCK];
    uint32_t dull = apart && d->dull && n == SND_BLOCK, steps = dull ? n / 2u : n;
    if (apart) { out = one; SND_EACH(i, steps, SND_FOUR) one[i] = 0.0f; }
    if (k->tone > 0.0f) last = snd_drum_body(v, k, out, n, own, own_up, (int)dull);
    else v->loud = 0.0f;
    if (dull && (live || v->looped || ticks)) { out = whole; SND_EACH(i, n, SND_FOUR) whole[i] = 0.0f; }
    if (live) {
        float flips[SND_BLOCK + 1];
        int rising = v->swell < 1.0f;
        if (p->metal > 0.0f) snd_drum_flips(v->metal, p->metal_step, p->metal, flips, n);
        else if (rising) for (uint32_t i = 0; i < SND_BLOCK; i++) flips[i] = 0.0f;
        if (rising) snd_drum_hiss(v, k, &v->seed, flips, out, n, 1, 1, 1);
        else if (p->metal > 0.0f) snd_drum_hiss(v, k, &v->seed, flips, out, n, 1, 1, 0);
        else snd_drum_hiss(v, k, &v->seed, flips, out, n, 0, 1, 0);
    } else {
        if (v->looped && drum == d->shots) {
            const int8_t *metal = d->loops + d->hiss_at[drum];
            uint32_t half = d->hiss_length[drum] / 2u, from = v->from;
            float air = v->air, swell = v->swell;
            v->from = v->shot;
            last += snd_drum_loop(v, k, metal, half, SND_LOOP_JUMPS, out, n, own, own_up);
            v->shot = v->from;
            v->from = from;
            v->air = air;
            v->swell = swell;
            last += snd_drum_loop(v, k, metal + half, half - 1u, SND_LOOP_JUMPS, out, n, own, own_up);
        } else if (v->looped) last += snd_drum_loop(v, k, d->loops + d->hiss_at[drum], d->hiss_length[drum] - (k->metal > 0.0f ? 0u : 1u), SND_LOOP_STRAYS, out, n, own, own_up);
        if (ticks) snd_drum_tick(d, v, out, n, own, own_up);
    }
    v->drop = snd_quiet(v->drop * snd_drum_fall(p, SND_FALL_DROP, n));
    v->snap = snd_quiet(v->snap * snd_drum_fall(p, SND_FALL_SNAP, n));
    if (out == whole) {
        SND_EACH(i, steps, SND_FOUR) one[i] += 0.5f * (whole[2u * i] + whole[2u * i + 1u]);
        out = one;
    }
    if (driven) {
        if (v->ramp[SND_RAMP_FOLD] > 0.0f || goal[SND_RAMP_FOLD] > 0.0f) snd_drum_drive(v, out, steps, 1, 1);
        else if (v->moving) snd_drum_drive(v, out, steps, 1, 0);
        else snd_drum_drive(v, out, steps, 0, 0);
    }
    if (coloured) snd_drum_colour(v, out, steps, (int)dull);
    else v->colour[0] = apart ? one[steps - 1u] : now > 1e-6f ? last / now : 0.0f;
    if (v->moving) for (uint32_t c = 0; c < SND_DRUM_RAMPS; c++) v->ramp[c] = goal[c];
    v->gain = now;
    if (dull) {
        float was = v->last, more = up + up;
        SND_EACH(i, steps, SND_FOUR) {
            gain += more;
            float x = one[i] * gain;
            to[2u * i] += 0.5f * (was + x);
            to[2u * i + 1u] += x;
            was = x;
        }
        v->last = was;
    } else if (apart) {
        v->last = one[n - 1u] * now;
        SND_EACH(i, n, SND_FOUR) { gain += up; to[i] += one[i] * gain; }
    } else v->last = last;
    if (v->loud < 1e-5f) v->loud = 0.0f;
    if (v->air < 1e-5f && !v->burst_left) v->air = 0.0f;
    if ((v->loud <= 0.0f || k->tone <= 0.0f) && (v->air <= 0.0f || k->noise <= 0.0f) && v->snap < 1e-5f && snd_abs(v->last) < 1e-5f) {
        v->sounds = 0;
        v->last = 0.0f;
    }
}

static void snd_drums_send(const float *from, float *left, float *to_reverb, float *to_delay, float wet, float echo, uint32_t n)
{
    if (wet > 0.0f || echo > 0.0f) {
        SND_EACH(i, n, SND_FOUR) {
            float x = from[i];
            left[i] += x;
            to_reverb[i] += x * wet;
            to_delay[i] += x * echo;
        }
    } else {
        SND_EACH(i, n, SND_FOUR) left[i] += from[i];
    }
}

enum { SND_DRUM_PIECES = 3, SND_DRUM_SILENT = 255 };
enum { SND_LINE_MID, SND_LINE_SIDE, SND_LINE_KICK, SND_LINE_ROOM, SND_LINE_TAPE };

static void snd_drums_open(snd_drums_t *d, uint32_t n)
{
    uint32_t joined = 0;
    d->turn++;
    d->groups = d->sounding = d->used[0] = d->used[1] = 0;
    d->live = d->crowded = 0;
    for (uint32_t drum = 0; drum < SND_DRUMS; drum++) d->crowded += d->voice[drum].sounds;
    d->crowded = d->crowded > 6u;
    int rumbles = d->rumble.amount > 0.0f || d->rumble.heard > 0.0f;
    if (d->thrown[0] != d->thrown_was[0] || d->thrown[1] != d->thrown_was[1]) {
        for (uint32_t s = 0; s < 2; s++) d->thrown_was[s] = d->thrown[s];
        for (uint32_t drum = 0; drum < SND_DRUMS; drum++) d->voice[drum].turned = 1;
    }
    for (uint32_t drum = 0; drum < SND_DRUMS; drum++) {
        snd_drum_voice_t *v = &d->voice[drum];
        v->place = SND_DRUM_SILENT;
        if (!v->sounds) continue;
        d->sounding++;
        float wet = v->wet_was = v->heard[SND_DRUM_REVERB], echo = v->echo_was = v->heard[SND_DRUM_DELAY], apart = snd_drum_of(d, drum)->side;
        snd_drum_ready(d, drum, n);
        int kicks = rumbles && d->kicks >> drum & 1u, rests = v->heard[SND_DRUM_REVERB] == wet && v->heard[SND_DRUM_DELAY] == echo;
        uint32_t g = 0;
        while (g < d->groups && g < SND_DRUM_GROUPS && !(wet == d->of[g].wet && echo == d->of[g].echo && apart == d->of[g].apart && kicks == d->of[g].kicks)) g++;
        if (!rests) g = SND_DRUM_GROUPS;
        if (g == d->groups && g < SND_DRUM_GROUPS) d->of[d->groups++] = (snd_drum_group_t){wet, echo, apart, kicks};
        v->group = (uint8_t)g;
        v->place = (uint8_t)(joined++ % SND_DRUM_PIECES);
    }
}

static uint32_t snd_drums_first_use(snd_drums_t *d, uint32_t core, uint32_t bit)
{
    if (d->used[core] >> bit & 1u) return 0;
    d->used[core] |= 1u << bit;
    return 1;
}

static void snd_drum_alone(snd_drums_t *d, uint32_t drum, uint32_t core, uint32_t n)
{
    snd_drum_voice_t *v = &d->voice[drum];
    float (*line)[SND_BLOCK] = d->line[core], *mid = line[SND_LINE_MID], *side = line[SND_LINE_SIDE], *kick = line[SND_LINE_KICK], *room = line[SND_LINE_ROOM], *tape = line[SND_LINE_TAPE];
    if (snd_drums_first_use(d, core, SND_DRUM_GROUPS)) {
        SND_EACH(i, n, SND_FOUR) mid[i] = side[i] = kick[i] = room[i] = tape[i] = 0.0f;
    }
    float one[SND_BLOCK], over = 1.0f / (float)n, wet = v->wet_was, echo = v->echo_was, apart = snd_drum_of(d, drum)->side;
    float wet_up = (v->heard[SND_DRUM_REVERB] - wet) * over, echo_up = (v->heard[SND_DRUM_DELAY] - echo) * over;
    SND_EACH(i, n, SND_FOUR) one[i] = 0.0f;
    snd_drum_block(d, drum, one, n);
    if (d->kicks >> drum & 1u) SND_EACH(i, n, SND_FOUR) kick[i] += one[i];
    SND_EACH(i, n, SND_FOUR) {
        float x = one[i];
        mid[i] += x;
        side[i] += x * apart;
        room[i] += x * wet;
        tape[i] += x * echo;
        wet += wet_up;
        echo += echo_up;
    }
}

static void snd_drums_piece(snd_drums_t *d, uint32_t piece, uint32_t core, uint32_t n)
{
    for (uint32_t drum = 0; SND_SEEN(drum) < SND_DRUMS; drum++) {
        if (d->voice[drum].place != piece) continue;
        uint32_t g = d->voice[drum].group;
        if (g >= SND_DRUM_GROUPS) { snd_drum_alone(d, drum, core, n); continue; }
        float *to = d->group[core][g];
        if (snd_drums_first_use(d, core, g)) {
            SND_EACH(i, n, SND_FOUR) to[i] = 0.0f;
        }
        snd_drum_block(d, drum, to, n);
    }
}

static void snd_drums_close(snd_drums_t *d, float *left, float *right, float *kick, float *to_reverb, float *to_delay, uint32_t n)
{
    float side[SND_BLOCK];
    const snd_drum_group_t *group = d->of;
    SND_EACH(i, n, SND_FOUR) left[i] = side[i] = kick[i] = to_reverb[i] = to_delay[i] = 0.0f;
    for (uint32_t core = 0; core < 2; core++) {
        if (!(d->used[core] >> SND_DRUM_GROUPS & 1u)) continue;
        float *const into[SND_DRUM_LINES] = {left, side, kick, to_reverb, to_delay};
        for (uint32_t l = 0; l < SND_DRUM_LINES; l++) {
            const float *from = d->line[core][l];
            float *to = into[l];
            SND_EACH(i, n, SND_FOUR) to[i] += from[i];
        }
    }
    for (uint32_t g = 0; g < d->groups && g < SND_DRUM_GROUPS; g++) {
        float *from = d->group[d->used[0] >> g & 1u ? 0 : 1][g];
        if (d->used[0] & d->used[1] & 1u << g) {
            const float *more = d->group[1][g];
            SND_EACH(i, n, SND_FOUR) from[i] += more[i];
        }
        float apart = group[g].apart;
        if (group[g].kicks) {
            SND_EACH(i, n, SND_FOUR) kick[i] += from[i];
        }
        if (apart != 0.0f) {
            SND_EACH(i, n, SND_FOUR) side[i] += from[i] * apart;
        }
        snd_drums_send(from, left, to_reverb, to_delay, group[g].wet, group[g].echo, n);
    }
    if (d->rest[0] != 0.0f || d->rest[2] != 0.0f || d->rest[3] != 0.0f) {
        float mid = d->rest[0], wide = d->rest[1], wet = d->rest[2], echo = d->rest[3];
        SND_EACH(i, n, SND_FOUR) {
            mid *= 0.978f;
            wide *= 0.978f;
            wet *= 0.978f;
            echo *= 0.978f;
            left[i] += mid;
            side[i] += wide;
            to_reverb[i] += wet;
            to_delay[i] += echo;
        }
        d->rest[0] = snd_abs(mid) < 1e-7f ? 0.0f : mid;
        d->rest[1] = snd_abs(wide) < 1e-7f ? 0.0f : wide;
        d->rest[2] = snd_abs(wet) < 1e-7f ? 0.0f : wet;
        d->rest[3] = snd_abs(echo) < 1e-7f ? 0.0f : echo;
    }
    snd_rumble_block(&d->rumble, kick, left, n);
    SND_EACH(i, n, SND_FOUR) { float x = left[i], y = side[i]; left[i] = x - y; right[i] = x + y; }
    snd_drums_ahead(d, d->sounding);
}

static void snd_drums_block(snd_drums_t *d, float *left, float *right, float *kick, float *to_reverb, float *to_delay, uint32_t n)
{
    if (n != SND_BLOCK && n != SND_BLOCK / 2) return;
    snd_drums_open(d, n);
    for (uint32_t piece = 0; piece < SND_DRUM_PIECES; piece++) snd_drums_piece(d, piece, 0, n);
    snd_drums_close(d, left, right, kick, to_reverb, to_delay, n);
}

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <valgrind/callgrind.h>
#include "kits.h"

enum { BLOCK = 64, SCENE = 192 };
static snd_drums_t drums;

__attribute__((noipa)) void measured_block(snd_drums_t *d, float *left, float *right, float *kick, float *room, float *tape)
{
    CALLGRIND_TOGGLE_COLLECT;
    for (int half = 0; half < 2; half++) snd_drums_block(d, left + 32 * half, right + 32 * half, kick, room, tape, 32);
    CALLGRIND_TOGGLE_COLLECT;
}

static void block(float *left, float *right)
{
    float kick[32], room[32], tape[32];
    measured_block(&drums, left, right, kick, room, tape);
}

static void rest(int blocks)
{
    float left[BLOCK], right[BLOCK];
    while (blocks--) block(left, right);
    CALLGRIND_ZERO_STATS;
}

static void counted(const char *name, uint32_t kit, int gap, int cold)
{
    float left[BLOCK], right[BLOCK];
    char part[96];
    snd_drums_start(&drums, SND_KIT[kit], 7);
    rest(cold ? 1 : 1500);
    for (int b = 0; b < SCENE; b++) {
        if (b % gap == 0) for (uint32_t drum = 0; drum < SND_DRUMS; drum++) snd_drum_hit(&drums, drum, 118);
        block(left, right);
        snprintf(part, sizeof part, "PART %s|%s|%d", SND_KIT_NAME[kit], name, b);
        CALLGRIND_DUMP_STATS_AT(part);
    }
}

static void put(FILE *f, uint32_t v, int bytes) { for (int i = 0; i < bytes; i++) fputc((int)(v >> 8 * i & 255u), f); }

static int bar(uint32_t kit, const char *hits, const char *path)
{
    static const int key_of[SND_DRUMS] = {[SND_KICK] = 0, [SND_RIM] = 1, [SND_SNARE] = 2, [SND_CLAP] = 16, [SND_KICK_SHORT] = 11, [SND_LOW_PERC] = 5, [SND_CLOSED_HAT] = 6, [SND_HIGH_PERC] = 9, [SND_SHAKER] = 18, [SND_TOM] = 7, [SND_OPEN_HAT] = 10, [SND_RIDE] = 13};
    FILE *in = fopen(hits, "r"), *out = fopen(path, "wb");
    if (!in || !out) return 1;
    snd_drums_start(&drums, SND_KIT[kit], 7);
    float left[BLOCK], right[BLOCK];
    for (int b = 0; b < 1500; b++) block(left, right);
    const int frames = 48000 * 10;
    fwrite("RIFF", 1, 4, out); put(out, 36u + frames * 4u, 4); fwrite("WAVEfmt ", 1, 8, out);
    put(out, 16, 4); put(out, 3, 2); put(out, 1, 2); put(out, 48000, 4); put(out, 192000, 4); put(out, 4, 2); put(out, 32, 2);
    fwrite("data", 1, 4, out); put(out, frames * 4u, 4);
    long at; int key, strength, more = fscanf(in, "%ld %d %d", &at, &key, &strength) == 3;
    float kick[32], room[32], tape[32];
    for (long now = 0; now + 32 <= frames; now += 32) {
        for (; more && at < now + 16; more = fscanf(in, "%ld %d %d", &at, &key, &strength) == 3)
            for (uint32_t d = 0; d < SND_DRUMS; d++) if (key_of[d] == key) snd_drum_hit(&drums, d, (uint32_t)strength);
        snd_drums_block(&drums, left, right, kick, room, tape, 32);
        for (int i = 0; i < 32; i++) { float mid = 0.5f * (left[i] + right[i]); fwrite(&mid, 4, 1, out); }
    }
    fclose(in); fclose(out);
    return 0;
}

int main(int count, char **given)
{
    if (count == 5) return bar((uint32_t)atoi(given[1]), given[2], given[3]);
    fprintf(stderr, "bytes %zu, rate %.0f\n", sizeof drums, (double)SND_RATE);
    for (uint32_t kit = 6; kit < SND_KITS; kit++) {
        counted("all twelve, struck once", kit, SCENE, 0);
        counted("all twelve, struck every 21 ms", kit, 16, 0);
        counted("all twelve, right after choosing the kit", kit, SCENE, 1);
    }
    return 0;
}

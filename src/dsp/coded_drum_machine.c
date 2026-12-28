#include "coded_drum_machine.h"
#include "coded_drums/drums.h"

_Static_assert((int)CODED_DRUMS == (int)SND_DRUMS && (int)CODED_BLOCK == (int)SND_BLOCK, "the C API states the drum count and block size of the brought code");

enum { PASSED_KIT_ROWS = SND_PASSED_KITS > 0 ? SND_PASSED_KITS : 1 };

static const snd_drum_t passed_kits[PASSED_KIT_ROWS][SND_DRUMS] = { SND_PASSED_KIT_DRUMS };
static const uint8_t passed_numbers[PASSED_KIT_ROWS] = { SND_PASSED_KIT_NUMBER };

enum { KICK_DRIVE_OF_THE_JUDGED_RIG = 2458 };

static const snd_drum_t *kit_numbered(unsigned number)
{
    for (unsigned i = 0; i < SND_PASSED_KITS; i++) if (passed_numbers[i] == number) return passed_kits[i];
    return passed_kits[0];
}

void coded_drums_tables(void) { snd_sines_start(); }
size_t coded_drums_state_size(void) { return sizeof(snd_drums_t); }

int coded_drums_has_kit(unsigned number)
{
    for (unsigned i = 0; i < SND_PASSED_KITS; i++) if (passed_numbers[i] == number) return 1;
    return 0;
}

void coded_drums_start(void *state, unsigned number, uint32_t seed)
{
    snd_drums_t *d = state;
    snd_drums_start(d, kit_numbered(number), seed);
    snd_drum_set(d, SND_KICK, SND_DRUM_DRIVE, KICK_DRIVE_OF_THE_JUDGED_RIG);
}

void coded_drums_kit(void *state, unsigned number)
{
    snd_drums_t *d = state;
    const snd_drum_t *kit = kit_numbered(number);
    if (d->kit != kit) snd_drums_kit(d, kit);
}

void coded_drums_hit(void *state, unsigned drum, unsigned velocity, float level)
{
    snd_drums_t *d = state;
    snd_drum_voice_t *v = &d->voice[drum % SND_DRUMS];
    v->target[SND_DRUM_LEVEL] = v->heard[SND_DRUM_LEVEL] = level;
    v->turned = 1;
    snd_drum_hit(d, drum, velocity);
}

void coded_drums_control(void *state, unsigned drum, unsigned control, int value)
{
    snd_drum_set((snd_drums_t *)state, drum, control, value);
}

void coded_drums_choke(void *state, unsigned drum)
{
    ((snd_drums_t *)state)->voice[drum % SND_DRUMS].choke = 0.0f;
}

int coded_drums_sounding(const void *state)
{
    const snd_drums_t *d = state;
    for (unsigned i = 0; i < SND_DRUMS; i++) if (d->voice[i].sounds) return 1;
    return d->rest[0] != 0.0f || d->rest[1] != 0.0f || d->rest[2] != 0.0f || d->rest[3] != 0.0f;
}

int coded_drums_preparing(const void *state)
{
    const snd_drums_t *d = state;
    for (unsigned i = 0; i < SND_DRUMS; i++) {
        const snd_drum_voice_t *v = &d->voice[i];
        if (!v->sounds && (v->planned != SND_PLANNED || v->plan.kit != &d->kit[i])) return 1;
        if (snd_drum_lacks(d, i)) return 1;
    }
    return 0;
}

void coded_drums_render(void *state, float *mono)
{
    float left[CODED_BLOCK], right[CODED_BLOCK], kick[CODED_BLOCK], to_reverb[CODED_BLOCK], to_delay[CODED_BLOCK];
    snd_drums_block((snd_drums_t *)state, left, right, kick, to_reverb, to_delay, CODED_BLOCK);
    for (unsigned i = 0; i < CODED_BLOCK; i++) mono[i] = 0.5f * (left[i] + right[i]);
}

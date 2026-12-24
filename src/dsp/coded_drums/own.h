#pragma once
#include "fast.h"

#define SND_OWNS 1
enum snd_own_name { SND_OWN_FILTER, SND_OWN_DELAY, SND_OWN_REVERB, SND_OWN_DECAY, SND_OWN_DRIVE, SND_OWN_COUNT };
typedef struct { float of[SND_OWN_COUNT]; } snd_dials_t;

static inline float snd_own_value(uint32_t what, int32_t value)
{
    float part = snd_part_of(value);
    return what == SND_OWN_FILTER || what == SND_OWN_DECAY ? snd_two_sided(value) : what == SND_OWN_DRIVE ? part : part * part;
}

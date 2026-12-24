#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { CODED_DRUMS = 12, CODED_BLOCK = 32 };

void coded_drums_tables(void);
size_t coded_drums_state_size(void);
int coded_drums_has_kit(unsigned number);
void coded_drums_start(void *state, unsigned number, uint32_t seed);
void coded_drums_kit(void *state, unsigned number);
void coded_drums_hit(void *state, unsigned drum, unsigned velocity, float level);
void coded_drums_control(void *state, unsigned drum, unsigned control, int value);
void coded_drums_choke(void *state, unsigned drum);
int coded_drums_sounding(const void *state);
int coded_drums_preparing(const void *state);
void coded_drums_render(void *state, float *mono);

#ifdef __cplusplus
}
#endif

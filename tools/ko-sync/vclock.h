#ifndef KO_VCLOCK_H
#define KO_VCLOCK_H

#include <stdint.h>
#include <time.h>

#define kVclockForever INT64_MAX

int vclock_on(void);
int vclock_has_player(void);
int64_t vclock_now(void);
int64_t vclock_real_ns(void);
void vclock_sleep_until(int64_t at, const char *call);
void vclock_finish(void);
int vclock_ended(void);
int64_t vclock_end_at(void);
void vclock_rt_block_start(void);
void vclock_rt_block_end(void);
int vclock_rt_quiet_begin(void);
void vclock_rt_quiet_end(void);

#endif

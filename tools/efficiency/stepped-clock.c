#define _GNU_SOURCE
#include <time.h>

enum { kStepNs = 1000 };
static long long g_now_ns = 1000000000LL;

int clock_gettime(clockid_t clock, struct timespec *ts) {
    (void)clock;
    long long now = __atomic_add_fetch(&g_now_ns, kStepNs, __ATOMIC_RELAXED);
    ts->tv_sec = (time_t)(now / 1000000000LL);
    ts->tv_nsec = (long)(now % 1000000000LL);
    return 0;
}

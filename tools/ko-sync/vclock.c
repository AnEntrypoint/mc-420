#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/timerfd.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "vclock.h"

enum { kMaxThreads = 4096, kMaxFd = 65536, kPlayer = -2, kIdle = -1, kMaxProbeFds = 1024, kCondClocks = 1024 };
static const int64_t kMonotonicBase = 10000LL * 1000000000LL;
static const int64_t kRealtimeBase = 1767225600LL * 1000000000LL;
static const int64_t kYieldStep = 1000000LL;

enum vstate { V_FREE, V_RUNNABLE, V_RUNNING, V_BLOCKED, V_DETACHED, V_DEAD };
enum vkind { K_NONE, K_SLEEP, K_COND, K_SEM, K_FUTEX, K_MUTEX, K_POLL, K_JOIN, K_YIELD, K_START };

static const char *const kKindNames[] = { "-", "sleep", "cond", "sem", "futex", "mutex", "poll", "join", "yield", "start" };

struct vthread {
    enum vstate state;
    enum vkind kind;
    const void *obj;
    int64_t deadline;
    int timed_out;
    int yielded;
    struct pollfd *fds;
    nfds_t nfds;
    _Atomic uint32_t park;
    _Atomic int parked;
    pid_t tid;
    pthread_t self;
    int has_self;
    const char *call;
    void *(*start)(void *);
    void *arg;
    int joining;
};

struct vtimer {
    int on;
    clockid_t clock;
    int64_t expiry;
    int64_t interval;
};

struct player {
    int expected;
    int seen;
    int conn;
    int watch;
    enum vstate state;
    int64_t deadline;
    int waits_on_fd;
    int timed_out;
    const char *why;
};

static int g_on;
static int g_cpu_virtual = 1;
static _Atomic int64_t g_vt;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct vthread g_th[kMaxThreads];
static int g_count;
static int g_holder = kIdle;
static uint64_t g_switches;
static uint64_t g_forced;
static _Atomic int g_mutex_waiters;
static struct vtimer g_timers[kMaxFd];
static int g_timer_top;
static int64_t g_rcvtimeo[kMaxFd];
static struct player g_player = { 0, 0, -1, -1, V_FREE, kVclockForever, 0, 0, "" };
static _Atomic int g_ended;
static _Atomic int64_t g_end_at = kVclockForever;
static int64_t g_stop_at = kVclockForever;
static int64_t g_end_planned = kVclockForever;
static _Atomic int g_finished;
static int g_player_expected_at_start;
static int g_start_detached;
static const int64_t kStopGrace = 2000000000LL;
static uint64_t g_random_state;
static struct { const void *cond; clockid_t clock; } g_cond_clocks[kCondClocks];
static __thread int t_index = -1;
static __thread int t_rt_block;

static void (*rtsan_enter)(void);
static void (*rtsan_exit)(void);
static void (*rtsan_disable)(void);
static void (*rtsan_enable)(void);

#define NEED(name) do { if (!real_##name) real_##name = dlsym(RTLD_NEXT, #name); } while (0)

static int (*real_clock_gettime)(clockid_t, struct timespec *);
static int (*real_gettimeofday)(struct timeval *, void *);
static time_t (*real_time)(time_t *);
static int (*real_nanosleep)(const struct timespec *, struct timespec *);
static int (*real_clock_nanosleep)(clockid_t, int, const struct timespec *, struct timespec *);
static int (*real_usleep)(useconds_t);
static unsigned (*real_sleep)(unsigned);
static int (*real_sched_yield)(void);
static int (*real_pthread_create)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
static void (*real_pthread_exit)(void *);
static int (*real_pthread_join)(pthread_t, void **);
static int (*real_pthread_mutex_lock)(pthread_mutex_t *);
static int (*real_pthread_mutex_trylock)(pthread_mutex_t *);
static int (*real_pthread_mutex_timedlock)(pthread_mutex_t *, const struct timespec *);
static int (*real_pthread_mutex_unlock)(pthread_mutex_t *);
static int (*real_pthread_cond_init)(pthread_cond_t *, const pthread_condattr_t *);
static int (*real_pthread_cond_wait)(pthread_cond_t *, pthread_mutex_t *);
static int (*real_pthread_cond_timedwait)(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
static int (*real_pthread_cond_signal)(pthread_cond_t *);
static int (*real_pthread_cond_broadcast)(pthread_cond_t *);
static int (*real_sem_wait)(sem_t *);
static int (*real_sem_trywait)(sem_t *);
static int (*real_sem_timedwait)(sem_t *, const struct timespec *);
static int (*real_sem_post)(sem_t *);
static long (*real_syscall)(long, ...);
static int (*real_poll)(struct pollfd *, nfds_t, int);
static int (*real_ppoll)(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *);
static int (*real_select)(int, fd_set *, fd_set *, fd_set *, struct timeval *);
static int (*real_pselect)(int, fd_set *, fd_set *, fd_set *, const struct timespec *, const sigset_t *);
static int (*real_epoll_wait)(int, struct epoll_event *, int, int);
static int (*real_epoll_pwait)(int, struct epoll_event *, int, int, const sigset_t *);
static ssize_t (*real_read)(int, void *, size_t);
static ssize_t (*real_write)(int, const void *, size_t);
static ssize_t (*real_recv)(int, void *, size_t, int);
static ssize_t (*real_recvfrom)(int, void *, size_t, int, struct sockaddr *, socklen_t *);
static ssize_t (*real_recvmsg)(int, struct msghdr *, int);
static int (*real_accept)(int, struct sockaddr *, socklen_t *);
static int (*real_accept4)(int, struct sockaddr *, socklen_t *, int);
static int (*real_setsockopt)(int, int, int, const void *, socklen_t);
static int (*real_close)(int);
static int (*real_fcntl)(int, int, ...);
static int (*real_timerfd_create)(int, int);
static int (*real_timerfd_settime)(int, int, const struct itimerspec *, struct itimerspec *);
static int (*real_timerfd_gettime)(int, struct itimerspec *);
static int (*real_eventfd)(unsigned, int);

static void say(const char *format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (n < 0) return;
    if (n > (int)sizeof line - 1) n = (int)sizeof line - 1;
    NEED(write);
    if (real_write(2, line, (size_t)n) < 0) return;
}

static void lock(void) { NEED(pthread_mutex_lock); real_pthread_mutex_lock(&g_lock); }
static void unlock(void) { NEED(pthread_mutex_unlock); real_pthread_mutex_unlock(&g_lock); }

static long raw_futex(_Atomic uint32_t *word, int op, uint32_t value) {
    NEED(syscall);
    return real_syscall(SYS_futex, word, op, value, NULL, NULL, 0);
}

int64_t vclock_real_ns(void) {
    NEED(clock_gettime);
    struct timespec t;
    real_clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

int vclock_on(void) { return g_on; }
int vclock_has_player(void) { return g_on && g_player_expected_at_start; }
int64_t vclock_now(void) { return kMonotonicBase + atomic_load(&g_vt); }
int vclock_ended(void) { return atomic_load(&g_ended); }
int64_t vclock_end_at(void) { return atomic_load(&g_ended) ? kMonotonicBase + atomic_load(&g_end_at) : kVclockForever; }

void vclock_finish(void) {
    if (atomic_exchange(&g_finished, 1)) return;
    say("[vclock] stopping aloop at %.6f s virtual\n", (double)atomic_load(&g_vt) * 1e-9);
    kill(getpid(), SIGINT);
}

static int64_t ts_ns(const struct timespec *t) { return (int64_t)t->tv_sec * 1000000000LL + t->tv_nsec; }
static struct timespec ns_ts(int64_t ns) { struct timespec t = { ns / 1000000000LL, ns % 1000000000LL }; return t; }

static int is_cpu_clock(clockid_t c) {
    return c == CLOCK_PROCESS_CPUTIME_ID || c == CLOCK_THREAD_CPUTIME_ID || c < 0;
}

static int is_realtime_clock(clockid_t c) {
    return c == CLOCK_REALTIME || c == CLOCK_REALTIME_COARSE || c == CLOCK_TAI || c == CLOCK_REALTIME_ALARM;
}

static int64_t clock_base(clockid_t c) { return is_realtime_clock(c) ? kRealtimeBase : kMonotonicBase; }

static int64_t deadline_after(int64_t ns) {
    const int64_t now = atomic_load(&g_vt);
    return ns >= kVclockForever - now ? kVclockForever : now + (ns < 0 ? 0 : ns);
}

static int64_t deadline_at(clockid_t c, const struct timespec *abs) {
    const int64_t at = ts_ns(abs) - clock_base(c);
    return at < 0 ? 0 : at;
}

static struct vthread *current(void) {
    if (!g_on || t_index < 0) return NULL;
    return &g_th[t_index];
}

static void hand_to(int i);
static void run_next(void);

static void wake(struct vthread *t) {
    if (t->state != V_BLOCKED) return;
    t->state = V_RUNNABLE;
    t->timed_out = 0;
}

static void wake_all_on(enum vkind kind, const void *obj, int most) {
    int woken = 0;
    for (int i = 0; i < g_count && woken < most; i++)
        if (g_th[i].state == V_BLOCKED && g_th[i].kind == kind && g_th[i].obj == obj) { wake(&g_th[i]); woken++; }
}

static int pick_runnable(void) {
    int yielded = -1;
    for (int i = 0; i < g_count; i++) {
        if (g_th[i].state != V_RUNNABLE) continue;
        if (!g_th[i].yielded) return i;
        if (yielded < 0) yielded = i;
    }
    if (yielded >= 0) g_th[yielded].yielded = 0;
    return yielded;
}

static int poll_ready(const struct pollfd *fds, nfds_t n) {
    static struct pollfd probe[kMaxProbeFds];
    if (n > kMaxProbeFds) return 1;
    const volatile struct pollfd *waiting = fds;
    for (nfds_t i = 0; i < n; i++) {
        probe[i].fd = waiting[i].fd;
        probe[i].events = waiting[i].events;
        probe[i].revents = 0;
    }
    NEED(poll);
    return real_poll(probe, n, 0) != 0;
}

static int probe_waiters(void) {
    int found = 0;
    for (int i = 0; i < g_count; i++) {
        struct vthread *t = &g_th[i];
        if (t->state == V_BLOCKED && t->kind == K_POLL && poll_ready(t->fds, t->nfds)) { wake(t); found = 1; }
    }
    if (g_player.state == V_BLOCKED && g_player.waits_on_fd) {
        struct pollfd p = { g_player.watch, POLLIN, 0 };
        if (poll_ready(&p, 1)) { g_player.state = V_RUNNABLE; g_player.timed_out = 0; g_player.why = "ready"; found = 1; }
    }
    return found;
}

static int64_t next_deadline(void) {
    int64_t at = kVclockForever;
    for (int i = 0; i < g_count; i++)
        if (g_th[i].state == V_BLOCKED && g_th[i].deadline < at) at = g_th[i].deadline;
    for (int fd = 0; fd < g_timer_top; fd++)
        if (g_timers[fd].on && g_timers[fd].expiry < at) at = g_timers[fd].expiry;
    if (g_player.state == V_BLOCKED && g_player.deadline < at) at = g_player.deadline;
    if (g_stop_at < at) at = g_stop_at;
    if (!atomic_load(&g_ended) && g_end_planned < at) at = g_end_planned;
    return at;
}

static void fire_timers(int64_t now) {
    for (int fd = 0; fd < g_timer_top; fd++) {
        struct vtimer *v = &g_timers[fd];
        if (!v->on || v->expiry > now) continue;
        uint64_t count = 1;
        if (v->interval > 0) {
            count += (uint64_t)((now - v->expiry) / v->interval);
            v->expiry += (int64_t)count * v->interval;
        } else {
            v->expiry = kVclockForever;
        }
        NEED(write);
        if (real_write(fd, &count, sizeof count) < 0) say("[vclock] timer %d not written: %s\n", fd, strerror(errno));
    }
}

static void advance_to(int64_t at) {
    if (at > atomic_load(&g_vt)) atomic_store(&g_vt, at);
    for (int i = 0; i < g_count; i++) {
        struct vthread *t = &g_th[i];
        if (t->state == V_BLOCKED && t->deadline <= at) { t->state = V_RUNNABLE; t->timed_out = 1; }
    }
    fire_timers(at);
    if (g_player.state == V_BLOCKED && g_player.deadline <= at) { g_player.state = V_RUNNABLE; g_player.timed_out = 1; g_player.why = "timeout"; }
    if (!atomic_load(&g_ended) && at >= g_end_planned) {
        atomic_store(&g_end_at, g_end_planned);
        atomic_store(&g_ended, 1);
        g_stop_at = g_end_planned + kStopGrace;
    }
    if (at >= g_stop_at) vclock_finish();
}

static void player_reply(void) {
    char line[96];
    const int n = snprintf(line, sizeof line, "now %lld %s\n", (long long)(kMonotonicBase + atomic_load(&g_vt)), g_player.why);
    NEED(write);
    if (g_player.conn >= 0 && real_write(g_player.conn, line, (size_t)n) != n) say("[vclock] player reply lost: %s\n", strerror(errno));
}

static void hand_to(int i) {
    g_holder = i;
    g_switches++;
    if (i == kPlayer) {
        g_player.state = V_RUNNING;
        player_reply();
        return;
    }
    g_th[i].state = V_RUNNING;
    atomic_fetch_add(&g_th[i].park, 1);
    raw_futex(&g_th[i].park, FUTEX_WAKE_PRIVATE, 1);
}

static void run_next(void) {
    for (;;) {
        const int i = pick_runnable();
        if (i >= 0) { hand_to(i); return; }
        if (g_player.state == V_RUNNABLE) { hand_to(kPlayer); return; }
        if (probe_waiters()) continue;
        const int64_t at = next_deadline();
        if (at == kVclockForever || (g_player.expected && !g_player.seen)) {
            g_holder = kIdle;
            if (atomic_load(&g_ended)) vclock_finish();
            return;
        }
        advance_to(at);
    }
}

static void park(struct vthread *me) {
    while (me->state != V_RUNNING) {
        const uint32_t seen = atomic_load(&me->park);
        atomic_store(&me->parked, 1);
        unlock();
        raw_futex(&me->park, FUTEX_WAIT_PRIVATE, seen);
        lock();
        atomic_store(&me->parked, 0);
    }
}

static int block_here(struct vthread *me, enum vkind kind, const void *obj, int64_t deadline, const char *call) {
    const int index = (int)(me - g_th);
    me->state = V_BLOCKED;
    me->kind = kind;
    me->obj = obj;
    me->deadline = deadline;
    me->timed_out = 0;
    me->call = call;
    if (g_holder == index || g_holder == kIdle) run_next();
    park(me);
    me->kind = K_NONE;
    me->fds = NULL;
    me->nfds = 0;
    return me->timed_out;
}

static int block_until(enum vkind kind, const void *obj, int64_t deadline, const char *call) {
    struct vthread *me = current();
    lock();
    const int timed = block_here(me, kind, obj, deadline, call);
    unlock();
    return timed;
}

void vclock_sleep_until(int64_t monotonic_at, const char *call) {
    if (!current()) return;
    const int64_t at = monotonic_at - kMonotonicBase;
    block_until(K_SLEEP, NULL, at < 0 ? 0 : at, call);
}

static int block_on_fds(struct pollfd *fds, nfds_t n, int64_t deadline, const char *call) {
    struct vthread *me = current();
    lock();
    me->fds = fds;
    me->nfds = n;
    const int timed = block_here(me, K_POLL, NULL, deadline, call);
    unlock();
    return timed;
}

int vclock_rt_quiet_begin(void) {
    if (!t_rt_block || !rtsan_disable) return 0;
    rtsan_disable();
    return 1;
}

void vclock_rt_quiet_end(void) {
    if (rtsan_enable) rtsan_enable();
}

void vclock_rt_block_start(void) {
    if (!rtsan_enter || t_rt_block) return;
    t_rt_block = 1;
    rtsan_enter();
}

void vclock_rt_block_end(void) {
    if (!rtsan_exit || !t_rt_block) return;
    t_rt_block = 0;
    rtsan_exit();
}

static void *thread_start(void *slot) {
    struct vthread *me = slot;
    t_index = (int)(me - g_th);
    lock();
    me->tid = (pid_t)syscall(SYS_gettid);
    me->self = pthread_self();
    me->has_self = 1;
    if (!g_start_detached) park(me);
    unlock();
    void *(*start)(void *) = me->start;
    void *arg = me->arg;
    void *result = start(arg);
    lock();
    me->state = V_DEAD;
    wake_all_on(K_JOIN, me, kMaxThreads);
    if (g_holder == t_index || g_holder == kIdle) run_next();
    unlock();
    t_index = -1;
    return result;
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) {
    NEED(pthread_create);
    if (!g_on || t_index < 0) return real_pthread_create(thread, attr, start, arg);
    lock();
    if (g_count >= kMaxThreads) { unlock(); return EAGAIN; }
    struct vthread *slot = &g_th[g_count++];
    memset(slot, 0, sizeof *slot);
    slot->state = g_start_detached ? V_DETACHED : V_RUNNABLE;
    slot->kind = K_START;
    slot->deadline = kVclockForever;
    slot->start = start;
    slot->arg = arg;
    slot->call = "start";
    unlock();
    const int rc = real_pthread_create(thread, attr, thread_start, slot);
    lock();
    if (rc != 0) slot->state = V_DEAD;
    else { slot->self = *thread; slot->has_self = 1; }
    unlock();
    return rc;
}

void pthread_exit(void *value) {
    NEED(pthread_exit);
    struct vthread *me = current();
    if (me) {
        lock();
        me->state = V_DEAD;
        wake_all_on(K_JOIN, me, kMaxThreads);
        if (g_holder == t_index || g_holder == kIdle) run_next();
        unlock();
        t_index = -1;
    }
    real_pthread_exit(value);
    __builtin_unreachable();
}

int pthread_join(pthread_t thread, void **value) {
    NEED(pthread_join);
    struct vthread *me = current();
    if (me) {
        lock();
        struct vthread *target = NULL;
        me->joining = kIdle;
        for (int i = 0; i < g_count; i++) {
            if (g_th[i].state == V_FREE || !g_th[i].has_self || !pthread_equal(g_th[i].self, thread)) continue;
            me->joining = i;
            if (g_th[i].state != V_DEAD) target = &g_th[i];
        }
        if (target) block_here(me, K_JOIN, target, kVclockForever, "pthread_join");
        me->call = "pthread_join, then the real join";
        unlock();
    }
    return real_pthread_join(thread, value);
}

int sched_yield(void) {
    NEED(sched_yield);
    struct vthread *me = current();
    if (!me) return real_sched_yield();
    lock();
    int others = 0;
    for (int i = 0; i < g_count; i++) if (&g_th[i] != me && g_th[i].state == V_RUNNABLE) others = 1;
    if (g_holder != t_index) {
        unlock();
        return real_sched_yield();
    }
    if (others) {
        me->state = V_RUNNABLE;
        me->yielded = 1;
        me->call = "sched_yield";
        run_next();
        park(me);
    } else {
        const int64_t next = next_deadline();
        const int64_t soon = deadline_after(kYieldStep);
        block_here(me, K_YIELD, NULL, next < soon ? next : soon, "sched_yield");
    }
    unlock();
    return 0;
}

static int kernel_clock_gettime(clockid_t c, struct timespec *t) {
    long result;
#if defined(__aarch64__)
    register long number __asm__("x8") = SYS_clock_gettime;
    register long first __asm__("x0") = c;
    register long second __asm__("x1") = (long)t;
    __asm__ volatile("svc #0" : "+r"(first) : "r"(number), "r"(second) : "memory");
    result = first;
#elif defined(__x86_64__)
    register long second __asm__("rsi") = (long)t;
    __asm__ volatile("syscall" : "=a"(result) : "a"(SYS_clock_gettime), "D"((long)c), "r"(second) : "rcx", "r11", "memory");
#else
#error "no raw clock_gettime for this architecture"
#endif
    if (result == 0) return 0;
    errno = (int)-result;
    return -1;
}

int clock_gettime(clockid_t c, struct timespec *t) {
    if (!real_clock_gettime) return kernel_clock_gettime(c, t);
    if (!g_on || (is_cpu_clock(c) && !g_cpu_virtual)) return real_clock_gettime(c, t);
    *t = ns_ts(clock_base(c) + atomic_load(&g_vt));
    return 0;
}

int gettimeofday(struct timeval *tv, void *tz) {
    NEED(gettimeofday);
    if (!g_on) return real_gettimeofday(tv, tz);
    const int64_t ns = kRealtimeBase + atomic_load(&g_vt);
    tv->tv_sec = ns / 1000000000LL;
    tv->tv_usec = (ns % 1000000000LL) / 1000;
    return 0;
}

time_t time(time_t *out) {
    NEED(time);
    if (!g_on) return real_time(out);
    const time_t s = (time_t)((kRealtimeBase + atomic_load(&g_vt)) / 1000000000LL);
    if (out) *out = s;
    return s;
}

int nanosleep(const struct timespec *request, struct timespec *remain) {
    NEED(nanosleep);
    if (!current()) return real_nanosleep(request, remain);
    block_until(K_SLEEP, NULL, deadline_after(ts_ns(request)), "nanosleep");
    if (remain) *remain = ns_ts(0);
    return 0;
}

int clock_nanosleep(clockid_t c, int flags, const struct timespec *request, struct timespec *remain) {
    NEED(clock_nanosleep);
    if (!current() || is_cpu_clock(c)) return real_clock_nanosleep(c, flags, request, remain);
    const int64_t at = flags & TIMER_ABSTIME ? deadline_at(c, request) : deadline_after(ts_ns(request));
    block_until(K_SLEEP, NULL, at, "clock_nanosleep");
    if (remain && !(flags & TIMER_ABSTIME)) *remain = ns_ts(0);
    return 0;
}

int usleep(useconds_t us) {
    NEED(usleep);
    if (!current()) return real_usleep(us);
    block_until(K_SLEEP, NULL, deadline_after((int64_t)us * 1000), "usleep");
    return 0;
}

unsigned sleep(unsigned seconds) {
    NEED(sleep);
    if (!current()) return real_sleep(seconds);
    block_until(K_SLEEP, NULL, deadline_after((int64_t)seconds * 1000000000LL), "sleep");
    return 0;
}

static int mutex_take(struct vthread *me, pthread_mutex_t *m, int64_t deadline, const char *call) {
    NEED(pthread_mutex_trylock);
    for (;;) {
        const int r = real_pthread_mutex_trylock(m);
        if (r != EBUSY) return r;
        lock();
        atomic_fetch_add(&g_mutex_waiters, 1);
        const int again = real_pthread_mutex_trylock(m);
        if (again != EBUSY) {
            atomic_fetch_sub(&g_mutex_waiters, 1);
            unlock();
            return again;
        }
        const int timed = block_here(me, K_MUTEX, m, deadline, call);
        atomic_fetch_sub(&g_mutex_waiters, 1);
        unlock();
        if (timed) return ETIMEDOUT;
    }
}

static void mutex_released(pthread_mutex_t *m) {
    if (!g_on || atomic_load(&g_mutex_waiters) == 0) return;
    lock();
    wake_all_on(K_MUTEX, m, kMaxThreads);
    if (g_holder == kIdle) run_next();
    unlock();
}

int pthread_mutex_lock(pthread_mutex_t *m) {
    NEED(pthread_mutex_lock);
    struct vthread *me = current();
    if (!me) return real_pthread_mutex_lock(m);
    return mutex_take(me, m, kVclockForever, "pthread_mutex_lock");
}

int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *at) {
    NEED(pthread_mutex_timedlock);
    struct vthread *me = current();
    if (!me) return real_pthread_mutex_timedlock(m, at);
    return mutex_take(me, m, deadline_at(CLOCK_REALTIME, at), "pthread_mutex_timedlock");
}

int pthread_mutex_unlock(pthread_mutex_t *m) {
    NEED(pthread_mutex_unlock);
    const int r = real_pthread_mutex_unlock(m);
    mutex_released(m);
    return r;
}

static void resolve_cond(void) {
#if defined(__GLIBC__) && defined(__x86_64__)
    if (!real_pthread_cond_wait) real_pthread_cond_wait = dlvsym(RTLD_NEXT, "pthread_cond_wait", "GLIBC_2.3.2");
    if (!real_pthread_cond_timedwait) real_pthread_cond_timedwait = dlvsym(RTLD_NEXT, "pthread_cond_timedwait", "GLIBC_2.3.2");
    if (!real_pthread_cond_signal) real_pthread_cond_signal = dlvsym(RTLD_NEXT, "pthread_cond_signal", "GLIBC_2.3.2");
    if (!real_pthread_cond_broadcast) real_pthread_cond_broadcast = dlvsym(RTLD_NEXT, "pthread_cond_broadcast", "GLIBC_2.3.2");
    if (!real_pthread_cond_init) real_pthread_cond_init = dlvsym(RTLD_NEXT, "pthread_cond_init", "GLIBC_2.3.2");
#endif
    NEED(pthread_cond_wait);
    NEED(pthread_cond_timedwait);
    NEED(pthread_cond_signal);
    NEED(pthread_cond_broadcast);
    NEED(pthread_cond_init);
}

static clockid_t cond_clock(const void *cond) {
    for (int i = 0; i < kCondClocks; i++) if (g_cond_clocks[i].cond == cond) return g_cond_clocks[i].clock;
    return CLOCK_REALTIME;
}

int pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr) {
    resolve_cond();
    clockid_t c = CLOCK_REALTIME;
    if (attr) pthread_condattr_getclock(attr, &c);
    if (g_on) {
        lock();
        int free_slot = -1;
        for (int i = 0; i < kCondClocks; i++) {
            if (g_cond_clocks[i].cond == cond) { free_slot = i; break; }
            if (free_slot < 0 && !g_cond_clocks[i].cond) free_slot = i;
        }
        if (free_slot >= 0) { g_cond_clocks[free_slot].cond = cond; g_cond_clocks[free_slot].clock = c; }
        unlock();
    }
    return real_pthread_cond_init(cond, attr);
}

static int cond_wait_until(struct vthread *me, pthread_cond_t *cond, pthread_mutex_t *m, int64_t deadline, const char *call) {
    lock();
    NEED(pthread_mutex_unlock);
    real_pthread_mutex_unlock(m);
    if (atomic_load(&g_mutex_waiters)) wake_all_on(K_MUTEX, m, kMaxThreads);
    const int timed = block_here(me, K_COND, cond, deadline, call);
    unlock();
    mutex_take(me, m, kVclockForever, call);
    return timed ? ETIMEDOUT : 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *m) {
    resolve_cond();
    struct vthread *me = current();
    if (!me) return real_pthread_cond_wait(cond, m);
    return cond_wait_until(me, cond, m, kVclockForever, "pthread_cond_wait");
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *m, const struct timespec *at) {
    resolve_cond();
    struct vthread *me = current();
    if (!me) return real_pthread_cond_timedwait(cond, m, at);
    return cond_wait_until(me, cond, m, deadline_at(cond_clock(cond), at), "pthread_cond_timedwait");
}

int pthread_cond_clockwait(pthread_cond_t *cond, pthread_mutex_t *m, clockid_t c, const struct timespec *at) {
    resolve_cond();
    struct vthread *me = current();
    if (!me) {
        static int (*real_pthread_cond_clockwait)(pthread_cond_t *, pthread_mutex_t *, clockid_t, const struct timespec *);
        NEED(pthread_cond_clockwait);
        return real_pthread_cond_clockwait(cond, m, c, at);
    }
    return cond_wait_until(me, cond, m, deadline_at(c, at), "pthread_cond_clockwait");
}

static int cond_wake(pthread_cond_t *cond, int most, int (*real)(pthread_cond_t *)) {
    if (!g_on) return real(cond);
    lock();
    wake_all_on(K_COND, cond, most);
    if (g_holder == kIdle) run_next();
    unlock();
    return real(cond);
}

int pthread_cond_signal(pthread_cond_t *cond) { resolve_cond(); return cond_wake(cond, 1, real_pthread_cond_signal); }
int pthread_cond_broadcast(pthread_cond_t *cond) { resolve_cond(); return cond_wake(cond, kMaxThreads, real_pthread_cond_broadcast); }

static int sem_take(struct vthread *me, sem_t *s, int64_t deadline, const char *call) {
    NEED(sem_trywait);
    for (;;) {
        if (real_sem_trywait(s) == 0) return 0;
        lock();
        if (real_sem_trywait(s) == 0) { unlock(); return 0; }
        const int timed = block_here(me, K_SEM, s, deadline, call);
        unlock();
        if (timed) { errno = ETIMEDOUT; return -1; }
    }
}

int sem_wait(sem_t *s) {
    NEED(sem_wait);
    struct vthread *me = current();
    if (!me) return real_sem_wait(s);
    return sem_take(me, s, kVclockForever, "sem_wait");
}

int sem_timedwait(sem_t *s, const struct timespec *at) {
    NEED(sem_timedwait);
    struct vthread *me = current();
    if (!me) return real_sem_timedwait(s, at);
    return sem_take(me, s, deadline_at(CLOCK_REALTIME, at), "sem_timedwait");
}

int sem_clockwait(sem_t *s, clockid_t c, const struct timespec *at) {
    struct vthread *me = current();
    if (!me) {
        static int (*real_sem_clockwait)(sem_t *, clockid_t, const struct timespec *);
        NEED(sem_clockwait);
        return real_sem_clockwait(s, c, at);
    }
    return sem_take(me, s, deadline_at(c, at), "sem_clockwait");
}

int sem_post(sem_t *s) {
    NEED(sem_post);
    const int r = real_sem_post(s);
    if (g_on) {
        lock();
        wake_all_on(K_SEM, s, kMaxThreads);
        if (g_holder == kIdle) run_next();
        unlock();
    }
    return r;
}

static uint64_t next_random(void) {
    uint64_t z = (g_random_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static void fill_random(void *buffer, size_t n) {
    lock();
    uint8_t *b = buffer;
    for (size_t i = 0; i < n; i += 8) {
        const uint64_t r = next_random();
        memcpy(b + i, &r, n - i < 8 ? n - i : 8);
    }
    unlock();
}

ssize_t getrandom(void *buffer, size_t n, unsigned flags) {
    if (!g_on) {
        static ssize_t (*real_getrandom)(void *, size_t, unsigned);
        NEED(getrandom);
        return real_getrandom(buffer, n, flags);
    }
    fill_random(buffer, n);
    return (ssize_t)n;
}

int getentropy(void *buffer, size_t n) {
    if (!g_on) {
        static int (*real_getentropy)(void *, size_t);
        NEED(getentropy);
        return real_getentropy(buffer, n);
    }
    fill_random(buffer, n);
    return 0;
}

static long futex_call(long a1, long a2, long a3, long a4, long a5, long a6) {
    struct vthread *me = current();
    const int op = (int)a2 & FUTEX_CMD_MASK;
    uint32_t *word = (uint32_t *)a1;
    if (op == FUTEX_WAKE || op == FUTEX_WAKE_BITSET) {
        lock();
        int woken = 0;
        for (int i = 0; i < g_count && woken < (int)a3; i++)
            if (g_th[i].state == V_BLOCKED && g_th[i].kind == K_FUTEX && g_th[i].obj == word) { wake(&g_th[i]); woken++; }
        if (g_holder == kIdle) run_next();
        unlock();
        const long others = real_syscall(SYS_futex, a1, a2, a3, a4, a5, a6);
        return woken + (others > 0 ? others : 0);
    }
    if ((op == FUTEX_WAIT || op == FUTEX_WAIT_BITSET) && me) {
        const struct timespec *timeout = (const struct timespec *)a4;
        int64_t deadline = kVclockForever;
        if (timeout) deadline = op == FUTEX_WAIT ? deadline_after(ts_ns(timeout)) : deadline_at((int)a2 & FUTEX_CLOCK_REALTIME ? CLOCK_REALTIME : CLOCK_MONOTONIC, timeout);
        lock();
        if (atomic_load((_Atomic uint32_t *)word) != (uint32_t)a3) { unlock(); errno = EAGAIN; return -1; }
        const int timed = block_here(me, K_FUTEX, word, deadline, "futex");
        unlock();
        if (timed) { errno = ETIMEDOUT; return -1; }
        return 0;
    }
    return real_syscall(SYS_futex, a1, a2, a3, a4, a5, a6);
}

long syscall(long number, ...) {
    NEED(syscall);
    va_list args;
    va_start(args, number);
    const long a1 = va_arg(args, long), a2 = va_arg(args, long), a3 = va_arg(args, long);
    const long a4 = va_arg(args, long), a5 = va_arg(args, long), a6 = va_arg(args, long);
    va_end(args);
    if (g_on) {
        if (number == SYS_futex) return futex_call(a1, a2, a3, a4, a5, a6);
        if (number == SYS_clock_gettime) return clock_gettime((clockid_t)a1, (struct timespec *)a2);
        if (number == SYS_getrandom) return getrandom((void *)a1, (size_t)a2, (unsigned)a3);
        if (number == SYS_clock_nanosleep) {
            const int r = clock_nanosleep((clockid_t)a1, (int)a2, (const struct timespec *)a3, (struct timespec *)a4);
            if (r) { errno = r; return -1; }
            return 0;
        }
    }
    return real_syscall(number, a1, a2, a3, a4, a5, a6);
}

static int blocking_fd(int fd) {
    NEED(fcntl);
    const int flags = real_fcntl(fd, F_GETFL);
    return flags >= 0 && !(flags & O_NONBLOCK);
}

static int64_t receive_deadline(int fd) {
    return fd >= 0 && fd < kMaxFd && g_rcvtimeo[fd] > 0 ? deadline_after(g_rcvtimeo[fd]) : kVclockForever;
}

static int wait_readable(int fd, int64_t deadline, const char *call) {
    struct pollfd p = { fd, POLLIN, 0 };
    NEED(poll);
    for (;;) {
        if (real_poll(&p, 1, 0) != 0) return 1;
        if (block_on_fds(&p, 1, deadline, call)) return 0;
    }
}

int poll(struct pollfd *fds, nfds_t n, int timeout) {
    NEED(poll);
    if (!current() || timeout == 0) return real_poll(fds, n, timeout);
    const int64_t deadline = timeout < 0 ? kVclockForever : deadline_after((int64_t)timeout * 1000000LL);
    for (;;) {
        const int r = real_poll(fds, n, 0);
        if (r != 0) return r;
        if (block_on_fds(fds, n, deadline, "poll")) return real_poll(fds, n, 0);
    }
}

int ppoll(struct pollfd *fds, nfds_t n, const struct timespec *timeout, const sigset_t *mask) {
    NEED(ppoll);
    if (!current() || (timeout && ts_ns(timeout) == 0)) return real_ppoll(fds, n, timeout, mask);
    const int64_t deadline = timeout ? deadline_after(ts_ns(timeout)) : kVclockForever;
    NEED(poll);
    for (;;) {
        const int r = real_poll(fds, n, 0);
        if (r != 0) return r;
        if (block_on_fds(fds, n, deadline, "ppoll")) return real_poll(fds, n, 0);
    }
}

static nfds_t sets_to_poll(int nfds, fd_set *r, fd_set *w, fd_set *e, struct pollfd *out, nfds_t space) {
    nfds_t n = 0;
    for (int fd = 0; fd < nfds && n < space; fd++) {
        short events = 0;
        if (r && FD_ISSET(fd, r)) events |= POLLIN;
        if (w && FD_ISSET(fd, w)) events |= POLLOUT;
        if (e && FD_ISSET(fd, e)) events |= POLLPRI;
        if (events) { out[n].fd = fd; out[n].events = events; out[n].revents = 0; n++; }
    }
    return n;
}

static int select_now(int nfds, fd_set *r, fd_set *w, fd_set *e) {
    struct timeval zero = { 0, 0 };
    NEED(select);
    return real_select(nfds, r, w, e, &zero);
}

static int select_virtual(int nfds, fd_set *r, fd_set *w, fd_set *e, int64_t deadline, const char *call) {
    fd_set r0, w0, e0;
    if (r) r0 = *r;
    if (w) w0 = *w;
    if (e) e0 = *e;
    struct pollfd fds[FD_SETSIZE];
    const nfds_t n = sets_to_poll(nfds, r, w, e, fds, FD_SETSIZE);
    for (;;) {
        const int got = select_now(nfds, r, w, e);
        if (got != 0) return got;
        const int timed = block_on_fds(fds, n, deadline, call);
        if (r) *r = r0;
        if (w) *w = w0;
        if (e) *e = e0;
        if (timed) return select_now(nfds, r, w, e);
    }
}

int select(int nfds, fd_set *r, fd_set *w, fd_set *e, struct timeval *timeout) {
    NEED(select);
    if (!current() || (timeout && timeout->tv_sec == 0 && timeout->tv_usec == 0)) return real_select(nfds, r, w, e, timeout);
    const int64_t deadline = timeout ? deadline_after((int64_t)timeout->tv_sec * 1000000000LL + (int64_t)timeout->tv_usec * 1000) : kVclockForever;
    const int got = select_virtual(nfds, r, w, e, deadline, "select");
    if (timeout) { timeout->tv_sec = 0; timeout->tv_usec = 0; }
    return got;
}

int pselect(int nfds, fd_set *r, fd_set *w, fd_set *e, const struct timespec *timeout, const sigset_t *mask) {
    NEED(pselect);
    if (!current() || (timeout && ts_ns(timeout) == 0)) return real_pselect(nfds, r, w, e, timeout, mask);
    return select_virtual(nfds, r, w, e, timeout ? deadline_after(ts_ns(timeout)) : kVclockForever, "pselect");
}

static int epoll_virtual(int epfd, struct epoll_event *events, int most, int timeout, const char *call) {
    NEED(epoll_wait);
    const int64_t deadline = timeout < 0 ? kVclockForever : deadline_after((int64_t)timeout * 1000000LL);
    struct pollfd p = { epfd, POLLIN, 0 };
    for (;;) {
        const int r = real_epoll_wait(epfd, events, most, 0);
        if (r != 0) return r;
        if (block_on_fds(&p, 1, deadline, call)) return real_epoll_wait(epfd, events, most, 0);
    }
}

int epoll_wait(int epfd, struct epoll_event *events, int most, int timeout) {
    NEED(epoll_wait);
    if (!current() || timeout == 0) return real_epoll_wait(epfd, events, most, timeout);
    return epoll_virtual(epfd, events, most, timeout, "epoll_wait");
}

int epoll_pwait(int epfd, struct epoll_event *events, int most, int timeout, const sigset_t *mask) {
    NEED(epoll_pwait);
    if (!current() || timeout == 0) return real_epoll_pwait(epfd, events, most, timeout, mask);
    return epoll_virtual(epfd, events, most, timeout, "epoll_pwait");
}

ssize_t read(int fd, void *buffer, size_t n) {
    NEED(read);
    if (current() && blocking_fd(fd) && !wait_readable(fd, kVclockForever, "read")) return real_read(fd, buffer, 0);
    return real_read(fd, buffer, n);
}

ssize_t recv(int fd, void *buffer, size_t n, int flags) {
    NEED(recv);
    if (current() && !(flags & MSG_DONTWAIT) && blocking_fd(fd) && !wait_readable(fd, receive_deadline(fd), "recv")) { errno = EAGAIN; return -1; }
    return real_recv(fd, buffer, n, flags);
}

ssize_t recvfrom(int fd, void *buffer, size_t n, int flags, struct sockaddr *from, socklen_t *size) {
    NEED(recvfrom);
    if (current() && !(flags & MSG_DONTWAIT) && blocking_fd(fd) && !wait_readable(fd, receive_deadline(fd), "recvfrom")) { errno = EAGAIN; return -1; }
    return real_recvfrom(fd, buffer, n, flags, from, size);
}

ssize_t recvmsg(int fd, struct msghdr *message, int flags) {
    NEED(recvmsg);
    if (current() && !(flags & MSG_DONTWAIT) && blocking_fd(fd) && !wait_readable(fd, receive_deadline(fd), "recvmsg")) { errno = EAGAIN; return -1; }
    return real_recvmsg(fd, message, flags);
}

int accept(int fd, struct sockaddr *from, socklen_t *size) {
    NEED(accept);
    if (current() && blocking_fd(fd)) wait_readable(fd, kVclockForever, "accept");
    return real_accept(fd, from, size);
}

int accept4(int fd, struct sockaddr *from, socklen_t *size, int flags) {
    NEED(accept4);
    if (current() && blocking_fd(fd)) wait_readable(fd, kVclockForever, "accept4");
    return real_accept4(fd, from, size, flags);
}

int setsockopt(int fd, int level, int name, const void *value, socklen_t size) {
    NEED(setsockopt);
    if (g_on && level == SOL_SOCKET && name == SO_RCVTIMEO && fd >= 0 && fd < kMaxFd && value && size >= sizeof(struct timeval)) {
        const struct timeval *tv = value;
        g_rcvtimeo[fd] = (int64_t)tv->tv_sec * 1000000000LL + (int64_t)tv->tv_usec * 1000;
    }
    return real_setsockopt(fd, level, name, value, size);
}

int close(int fd) {
    NEED(close);
    if (g_on && fd >= 0 && fd < kMaxFd) {
        lock();
        g_timers[fd].on = 0;
        g_rcvtimeo[fd] = 0;
        unlock();
    }
    return real_close(fd);
}

int timerfd_create(int c, int flags) {
    NEED(timerfd_create);
    if (!g_on || is_cpu_clock(c)) return real_timerfd_create(c, flags);
    NEED(eventfd);
    const int fd = real_eventfd(0, flags & (EFD_NONBLOCK | EFD_CLOEXEC));
    if (fd < 0 || fd >= kMaxFd) return fd;
    lock();
    g_timers[fd] = (struct vtimer){ 1, c, kVclockForever, 0 };
    if (fd >= g_timer_top) g_timer_top = fd + 1;
    unlock();
    return fd;
}

static void drain_eventfd(int fd) {
    NEED(fcntl);
    NEED(read);
    const int flags = real_fcntl(fd, F_GETFL);
    real_fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    uint64_t count;
    while (real_read(fd, &count, sizeof count) == (ssize_t)sizeof count) {}
    real_fcntl(fd, F_SETFL, flags);
}

static struct itimerspec timer_left(const struct vtimer *v) {
    struct itimerspec out;
    memset(&out, 0, sizeof out);
    if (v->expiry != kVclockForever) out.it_value = ns_ts(v->expiry > atomic_load(&g_vt) ? v->expiry - atomic_load(&g_vt) : 1);
    out.it_interval = ns_ts(v->interval);
    return out;
}

int timerfd_settime(int fd, int flags, const struct itimerspec *next, struct itimerspec *old) {
    NEED(timerfd_settime);
    if (!g_on || fd < 0 || fd >= kMaxFd || !g_timers[fd].on) return real_timerfd_settime(fd, flags, next, old);
    lock();
    struct vtimer *v = &g_timers[fd];
    if (old) *old = timer_left(v);
    drain_eventfd(fd);
    const int64_t value = ts_ns(&next->it_value);
    v->interval = ts_ns(&next->it_interval);
    if (value == 0) v->expiry = kVclockForever;
    else v->expiry = flags & TFD_TIMER_ABSTIME ? deadline_at(v->clock, &next->it_value) : deadline_after(value);
    if (g_holder == kIdle) run_next();
    unlock();
    return 0;
}

int timerfd_gettime(int fd, struct itimerspec *out) {
    NEED(timerfd_gettime);
    if (!g_on || fd < 0 || fd >= kMaxFd || !g_timers[fd].on) return real_timerfd_gettime(fd, out);
    lock();
    *out = timer_left(&g_timers[fd]);
    unlock();
    return 0;
}

__attribute__((weak)) void shim_player_midi(const uint8_t *bytes, size_t n) { (void)bytes; (void)n; }

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void player_midi(const char *hex) {
    uint8_t bytes[512];
    size_t n = 0;
    for (const char *p = hex; p[0] && p[1] && n < sizeof bytes; p += 2) {
        const int hi = hex_value(p[0]), lo = hex_value(p[1]);
        if (hi < 0 || lo < 0) break;
        bytes[n++] = (uint8_t)(hi << 4 | lo);
    }
    shim_player_midi(bytes, n);
}

static void report_threads(const char *why);

static void player_gone(void) {
    lock();
    g_player.expected = 0;
    g_player.state = V_DEAD;
    atomic_store(&g_end_at, atomic_load(&g_vt));
    atomic_store(&g_ended, 1);
    g_stop_at = atomic_load(&g_vt) + kStopGrace;
    say("[vclock] player left at %.6f s virtual after %llu switches, %llu forced\n", (double)atomic_load(&g_vt) * 1e-9,
        (unsigned long long)g_switches, (unsigned long long)g_forced);
    report_threads("threads when the player left");
    if (g_holder == kPlayer || g_holder == kIdle) run_next();
    unlock();
}

static void player_line(char *line) {
    if (strncmp(line, "midi ", 5) == 0) { player_midi(line + 5); return; }
    long long arg = 0;
    lock();
    if (strcmp(line, "hello") == 0) {
        g_player.seen = 1;
        g_player.state = V_RUNNABLE;
        g_player.why = "hello";
        if (g_holder == kIdle) run_next();
    } else if (sscanf(line, "sleep %lld", &arg) == 1 || sscanf(line, "wait %lld", &arg) == 1) {
        g_player.state = V_BLOCKED;
        g_player.waits_on_fd = line[0] == 'w';
        g_player.deadline = arg < 0 ? kVclockForever : arg - kMonotonicBase;
        g_player.timed_out = 0;
        if (g_holder == kPlayer || g_holder == kIdle) run_next();
    }
    unlock();
}

static int take_watch_fd(struct msghdr *m) {
    for (struct cmsghdr *c = CMSG_FIRSTHDR(m); c; c = CMSG_NXTHDR(m, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            int fd;
            memcpy(&fd, CMSG_DATA(c), sizeof fd);
            return fd;
        }
    return -1;
}

static void serve_player(int conn) {
    char buffer[8192];
    size_t used = 0;
    g_player.conn = conn;
    for (;;) {
        char control[CMSG_SPACE(sizeof(int))];
        struct iovec io = { buffer + used, sizeof buffer - 1 - used };
        struct msghdr m = { 0 };
        m.msg_iov = &io;
        m.msg_iovlen = 1;
        m.msg_control = control;
        m.msg_controllen = sizeof control;
        NEED(recvmsg);
        const ssize_t got = real_recvmsg(conn, &m, 0);
        if (got <= 0) break;
        const int fd = take_watch_fd(&m);
        if (fd >= 0) g_player.watch = fd;
        used += (size_t)got;
        buffer[used] = 0;
        char *start = buffer;
        for (char *end; (end = strchr(start, '\n')); start = end + 1) {
            *end = 0;
            if (strcmp(start, "bye") == 0) { player_gone(); return; }
            player_line(start);
        }
        used = (size_t)(buffer + used - start);
        memmove(buffer, start, used);
        if (used == sizeof buffer - 1) used = 0;
    }
    player_gone();
}

static void *player_server(void *path) {
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", (const char *)path);
    unlink(a.sun_path);
    if (listener < 0 || bind(listener, (struct sockaddr *)&a, sizeof a) != 0 || listen(listener, 1) != 0) {
        say("[vclock] player socket %s: %s\n", a.sun_path, strerror(errno));
        return NULL;
    }
    NEED(accept);
    const int conn = real_accept(listener, NULL, NULL);
    if (conn < 0) { say("[vclock] player accept: %s\n", strerror(errno)); return NULL; }
    serve_player(conn);
    return NULL;
}

static char task_state(pid_t tid) {
    char path[64], text[512];
    snprintf(path, sizeof path, "/proc/self/task/%d/stat", (int)tid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return '?';
    NEED(read);
    const ssize_t n = real_read(fd, text, sizeof text - 1);
    NEED(close);
    real_close(fd);
    if (n <= 0) return '?';
    text[n] = 0;
    const char *paren = strrchr(text, ')');
    return paren && paren[1] && paren[2] ? paren[2] : '?';
}

static void task_name(pid_t tid, char *out, size_t size) {
    char path[64];
    snprintf(path, sizeof path, "/proc/self/task/%d/comm", (int)tid);
    snprintf(out, size, "?");
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    NEED(read);
    const ssize_t n = real_read(fd, out, size - 1);
    NEED(close);
    real_close(fd);
    out[n > 0 ? n : 0] = 0;
    char *newline = strchr(out, '\n');
    if (newline) *newline = 0;
}

static void report_threads(const char *why) {
    say("[vclock] %s at %.6f s virtual, holder %d, %d threads:\n", why, (double)atomic_load(&g_vt) * 1e-9, g_holder, g_count);
    static const char *const kStates[] = { "free", "runnable", "running", "blocked", "detached", "dead" };
    for (int i = 0; i < g_count; i++) {
        if (g_th[i].state == V_DEAD || g_th[i].state == V_FREE) continue;
        char name[32];
        task_name(g_th[i].tid, name, sizeof name);
        say("[vclock]   #%d tid %d %s %s %s (%s) deadline %lld\n", i, (int)g_th[i].tid, name, kStates[g_th[i].state],
            kKindNames[g_th[i].kind], g_th[i].call ? g_th[i].call : "-", (long long)g_th[i].deadline);
        if (g_th[i].call && strncmp(g_th[i].call, "pthread_join", 12) == 0) {
            const int j = g_th[i].joining;
            if (j < 0) say("[vclock]     joining a thread this clock never started\n");
            else {
                char joined[32];
                task_name(g_th[j].tid, joined, sizeof joined);
                say("[vclock]     joining #%d tid %d %s, %s, last in %s\n", j, (int)g_th[j].tid, joined, kStates[g_th[j].state], g_th[j].call ? g_th[j].call : "-");
            }
        }
    }
}

static void *watchdog(void *unused) {
    (void)unused;
    const int64_t blocked_grace = (int64_t)(atof(getenv("KO_VIRTUAL_BLOCKED_GRACE_MS") ? getenv("KO_VIRTUAL_BLOCKED_GRACE_MS") : "300") * 1e6);
    const int64_t running_grace = (int64_t)(atof(getenv("KO_VIRTUAL_RUNNING_GRACE_MS") ? getenv("KO_VIRTUAL_RUNNING_GRACE_MS") : "60000") * 1e6);
    uint64_t seen = 0;
    int64_t since = vclock_real_ns();
    int64_t asleep_since = 0;
    const struct timespec step = { 0, 2000000 };
    for (;;) {
        NEED(nanosleep);
        real_nanosleep(&step, NULL);
        lock();
        const int64_t now = vclock_real_ns();
        if (g_switches != seen) { seen = g_switches; since = now; asleep_since = 0; }
        if (g_holder == kIdle) {
            run_next();
        } else if (g_holder >= 0 && now - since > blocked_grace / 4) {
            struct vthread *t = &g_th[g_holder];
            const char state = task_state(t->tid);
            const int sleeping = state == 'S' && !atomic_load(&t->parked);
            if (!sleeping) asleep_since = 0;
            else if (!asleep_since) asleep_since = now;
            if ((asleep_since && now - asleep_since > blocked_grace) || now - since > running_grace) {
                char name[32];
                task_name(t->tid, name, sizeof name);
                say("[vclock] thread #%d tid %d %s held time for %.0f ms real in state %c, last in %s: it runs on outside virtual time\n",
                    g_holder, (int)t->tid, name, (double)(now - since) * 1e-6, state, t->call ? t->call : "-");
                g_forced++;
                if (g_forced <= 3) report_threads("forced handoff");
                t->state = V_DETACHED;
                run_next();
                seen = g_switches;
                since = now;
                asleep_since = 0;
            }
        }
        unlock();
    }
    return NULL;
}

__attribute__((destructor)) static void vclock_report(void) {
    if (g_on) say("[vclock] exit at %.6f s virtual, %llu switches, %llu forced\n", (double)atomic_load(&g_vt) * 1e-9,
                  (unsigned long long)g_switches, (unsigned long long)g_forced);
}

static char g_maps[262144];
static size_t g_maps_len;

static void crash_text(const char *s) {
    if (real_write(2, s, strlen(s)) < 0) return;
}

static void crash_hex(uint64_t v) {
    char text[19];
    text[0] = '0';
    text[1] = 'x';
    for (int i = 0; i < 16; i++) text[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15];
    text[18] = 0;
    crash_text(text);
}

static uint64_t crash_parse_hex(const char **at) {
    uint64_t v = 0;
    for (;; (*at)++) {
        const char c = **at;
        if (c >= '0' && c <= '9') v = v * 16 + (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (uint64_t)(c - 'a' + 10);
        else return v;
    }
}

static void crash_read_maps(void) {
    g_maps_len = 0;
    const int fd = (int)real_syscall(SYS_openat, AT_FDCWD, "/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    for (;;) {
        const ssize_t n = real_read(fd, g_maps + g_maps_len, sizeof g_maps - 1 - g_maps_len);
        if (n <= 0) break;
        g_maps_len += (size_t)n;
    }
    g_maps[g_maps_len] = 0;
    real_close(fd);
}

static const char *crash_mapping(uint64_t address, uint64_t *offset, char *perms) {
    for (const char *line = g_maps; line < g_maps + g_maps_len;) {
        const char *at = line;
        const uint64_t start = crash_parse_hex(&at);
        at++;
        const uint64_t end = crash_parse_hex(&at);
        at++;
        const char *flags = at;
        at += 5;
        const uint64_t file_offset = crash_parse_hex(&at);
        const char *next = strchr(line, '\n');
        if (!next) next = g_maps + g_maps_len;
        if (address >= start && address < end) {
            memcpy(perms, flags, 4);
            *offset = address - start + file_offset;
            const char *path = at;
            while (path < next && *path != '/' && *path != '[') path++;
            return path;
        }
        line = next + 1;
    }
    return NULL;
}

static int crash_frame(int *number, uint64_t address, const char *kind) {
    uint64_t offset = 0;
    char perms[5] = { 0 };
    const char *path = crash_mapping(address, &offset, perms);
    if (!path || perms[2] != 'x') return 0;
    char label[16];
    snprintf(label, sizeof label, "  #%02d %s ", (*number)++, kind);
    crash_text(label);
    crash_hex(address);
    crash_text(" ");
    const char *end = strchr(path, '\n');
    if (real_write(2, path, end ? (size_t)(end - path) : strlen(path)) < 0) return 1;
    crash_text("+");
    crash_hex(offset);
    crash_text("\n");
    return 1;
}

static int crash_readable(uint64_t address) {
    uint64_t offset;
    char perms[5] = { 0 };
    return crash_mapping(address, &offset, perms) && perms[0] == 'r' && crash_mapping(address + 15, &offset, perms) && perms[0] == 'r';
}

static void crash_report(int sig, siginfo_t *info, void *context) {
    const ucontext_t *uc = context;
#if defined(__aarch64__)
    const uint64_t pc = uc->uc_mcontext.pc, sp = uc->uc_mcontext.sp, fp = uc->uc_mcontext.regs[29], lr = uc->uc_mcontext.regs[30];
#elif defined(__x86_64__)
    const uint64_t pc = (uint64_t)uc->uc_mcontext.gregs[REG_RIP], sp = (uint64_t)uc->uc_mcontext.gregs[REG_RSP], fp = (uint64_t)uc->uc_mcontext.gregs[REG_RBP], lr = 0;
#else
    const uint64_t pc = 0, sp = 0, fp = 0, lr = 0;
#endif
    crash_read_maps();
    char head[160];
    const int me = t_index;
    snprintf(head, sizeof head, "[vclock] signal %d at virtual %lld ns in thread %d (%s), address ", sig, (long long)atomic_load(&g_vt), me, me >= 0 && me < kMaxThreads && g_th[me].call ? g_th[me].call : "?");
    crash_text(head);
    crash_hex((uint64_t)(uintptr_t)info->si_addr);
    crash_text("\n");
    int number = 0;
    crash_frame(&number, pc, "pc");
    if (lr) crash_frame(&number, lr, "lr");
    uint64_t frame = fp;
    for (int depth = 0; depth < 48 && frame && !(frame & 7) && crash_readable(frame); depth++) {
        const uint64_t *record = (const uint64_t *)(uintptr_t)frame;
        if (!crash_frame(&number, record[1], "fp")) break;
        if (record[0] <= frame || record[0] - frame > (16u << 20)) break;
        frame = record[0];
    }
    int found = 0;
    for (uint64_t word = sp & ~(uint64_t)7; found < 32 && word < sp + 8192 && crash_readable(word); word += 8) found += crash_frame(&number, *(const uint64_t *)(uintptr_t)word, "sp");
}

static void crash_reporter_install(void) {
    NEED(read);
    NEED(write);
    NEED(close);
    NEED(syscall);
    static const int fatal[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    for (size_t i = 0; i < sizeof fatal / sizeof fatal[0]; i++) {
        struct sigaction old;
        if (sigaction(fatal[i], NULL, &old) != 0 || (old.sa_flags & SA_SIGINFO) || old.sa_handler != SIG_DFL) continue;
        struct sigaction report = { 0 };
        report.sa_sigaction = crash_report;
        report.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_NODEFER;
        sigemptyset(&report.sa_mask);
        sigaction(fatal[i], &report, NULL);
    }
}

__attribute__((constructor)) static void vclock_start(void) {
    NEED(clock_gettime);
    const char *on = getenv("KO_VIRTUAL");
    if (!on || strcmp(on, "1") != 0) return;
    const char *program = getenv("KO_VIRTUAL_PROGRAM");
    if (program && *program && strcmp(program, program_invocation_short_name) != 0) return;
    rtsan_enter = (void (*)(void))dlsym(RTLD_DEFAULT, "__rtsan_realtime_enter");
    rtsan_exit = (void (*)(void))dlsym(RTLD_DEFAULT, "__rtsan_realtime_exit");
    rtsan_disable = (void (*)(void))dlsym(RTLD_DEFAULT, "__rtsan_disable");
    rtsan_enable = (void (*)(void))dlsym(RTLD_DEFAULT, "__rtsan_enable");
    const char *detached = getenv("KO_VIRTUAL_START_DETACHED");
    g_start_detached = detached ? strcmp(detached, "1") == 0 : dlsym(RTLD_DEFAULT, "__tsan_init") != NULL;
    const char *cpu = getenv("KO_VIRTUAL_CPU_CLOCKS");
    g_cpu_virtual = !(cpu && strcmp(cpu, "real") == 0);
    const char *planned = getenv("KO_VIRTUAL_SECONDS");
    if (planned) g_end_planned = (int64_t)(atof(planned) * 1e9);
    const char *seed = getenv("KO_VIRTUAL_SEED");
    g_random_state = seed ? strtoull(seed, NULL, 10) : 1;
    resolve_cond();
    crash_reporter_install();
    g_th[0].state = V_RUNNING;
    g_th[0].tid = getpid();
    g_th[0].self = pthread_self();
    g_th[0].has_self = 1;
    g_th[0].deadline = kVclockForever;
    g_th[0].call = "main";
    g_count = 1;
    g_holder = 0;
    t_index = 0;
    pthread_t t;
    static char path[108];
    const char *asked = getenv("KO_VIRTUAL_SOCKET");
    snprintf(path, sizeof path, "%s", asked ? asked : "");
    unsetenv("KO_VIRTUAL");
    unsetenv("KO_VIRTUAL_SOCKET");
    sigset_t stops, before;
    sigemptyset(&stops);
    sigaddset(&stops, SIGINT);
    sigaddset(&stops, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &stops, &before);
    if (*path) {
        g_player.expected = 1;
        g_player_expected_at_start = 1;
        pthread_create(&t, NULL, player_server, path);
        pthread_detach(t);
    }
    pthread_create(&t, NULL, watchdog, NULL);
    pthread_detach(t);
    pthread_sigmask(SIG_SETMASK, &before, NULL);
    g_on = 1;
    say("[vclock] virtual time on%s%s\n", g_player.expected ? ", waiting for the player on " : "", g_player.expected ? path : "");
}

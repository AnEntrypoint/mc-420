#define _GNU_SOURCE
#include <arpa/inet.h>
#include <alsa/asoundlib.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

enum { kApcCard = 1, kKoCard = 2, kRate = 48000, kUsbFrames = 48 };

static double env_num(const char *name, double fallback) {
    const char *v = getenv(name);
    return v ? atof(v) : fallback;
}

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void nap_ns(int64_t ns) {
    if (ns <= 0) return;
    struct timespec t = { ns / 1000000000LL, ns % 1000000000LL };
    nanosleep(&t, NULL);
}

static void record(char kind, int64_t at, long value) {
    static _Atomic(FILE *) out;
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    FILE *f = atomic_load(&out);
    if (!f) {
        FILE *(*open_file)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen");
        f = open_file(getenv("KO_LOG"), "w");
        setvbuf(f, NULL, _IOFBF, 1 << 16);
        atomic_store(&out, f);
    }
    fprintf(f, "%c %lld %ld\n", kind, (long long)at, value);
    if (kind != 'k') fflush(f);
    pthread_mutex_unlock(&lock);
}

static const char *fake_path(const char *path, char *buf, size_t n) {
    static const char kProc[] = "/proc/asound";
    if (!path || strncmp(path, kProc, sizeof kProc - 1) != 0) return path;
    snprintf(buf, n, "%s%s", getenv("KO_ASOUND"), path + sizeof kProc - 1);
    return buf;
}

FILE *fopen(const char *path, const char *mode) {
    static FILE *(*real)(const char *, const char *);
    if (!real) real = dlsym(RTLD_NEXT, "fopen");
    char buf[512];
    return real(fake_path(path, buf, sizeof buf), mode);
}

FILE *fopen64(const char *path, const char *mode) { return fopen(path, mode); }

int __fprintf_chk(FILE *f, int flag, const char *format, ...) {
    static const char kTempoLine[] = "[link] first loop owns the tempo";
    (void)flag;
    if (strncmp(format, kTempoLine, sizeof kTempoLine - 1) == 0) nap_ns((int64_t)(env_num("KO_TEMPO_LOG_STALL_MS", 0.0) * 1e6));
    va_list args;
    va_start(args, format);
    const int n = vfprintf(f, format, args);
    va_end(args);
    return n;
}

DIR *opendir(const char *path) {
    static DIR *(*real)(const char *);
    if (!real) real = dlsym(RTLD_NEXT, "opendir");
    char buf[512];
    return real(fake_path(path, buf, sizeof buf));
}

int bind(int fd, const struct sockaddr *addr, socklen_t len) {
    static int (*real)(int, const struct sockaddr *, socklen_t);
    if (!real) real = dlsym(RTLD_NEXT, "bind");
    if (addr && addr->sa_family == AF_INET) {
        struct sockaddr_in moved = *(const struct sockaddr_in *)addr;
        const int port = ntohs(moved.sin_port);
        if (port == 4445 || port == 4446 || port == 9401) {
            moved.sin_port = htons((uint16_t)(port + (int)env_num("KO_PORT_OFFSET", 10000)));
            return real(fd, (struct sockaddr *)&moved, len);
        }
    }
    return real(fd, addr, len);
}

int getifaddrs(struct ifaddrs **list) {
    *list = NULL;
    return 0;
}

struct _snd_rawmidi {
    int card;
    int fds[2];
    int64_t drained_at;
    double queued;
};

static struct _snd_rawmidi apc = { kApcCard, { -1, -1 }, 0, 0.0 };
static struct _snd_rawmidi ko = { kKoCard, { -1, -1 }, 0, 0.0 };
static _Atomic int64_t loop_started_ns;
static _Thread_local size_t last_room;

enum { kChirp = 480, kWindow = 9600 };
static _Atomic int64_t window_at;
static _Atomic int bass_on = 1;
static _Atomic int sample_chirp;
static float window_audio[kWindow];

static int32_t chirp_at(long frame) {
    const double c = (double)frame / kRate;
    return (int32_t)(3.0e8 * sin(2.0 * M_PI * (1000.0 * c + 250000.0 * c * c)));
}

static void open_window(int64_t at, long kind) {
    if (atomic_load(&window_at)) {
        record('W', at, kind);
        return;
    }
    memset(window_audio, 0, sizeof window_audio);
    record('w', at, kind);
    atomic_store(&window_at, at);
}

static void keep_window(int64_t at, float v) {
    const int64_t from = atomic_load(&window_at);
    if (!from || at < from) return;
    const long i = (long)((double)(at - from) * 1e-9 * kRate + 0.5);
    if (i < kWindow) { window_audio[i] = v; return; }
    char path[512];
    snprintf(path, sizeof path, "%s.windows", getenv("KO_LOG"));
    static FILE *(*open_file)(const char *, const char *);
    if (!open_file) open_file = dlsym(RTLD_NEXT, "fopen");
    FILE *f = open_file(path, "a");
    fwrite(window_audio, sizeof(float), kWindow, f);
    fclose(f);
    atomic_store(&window_at, 0);
}

static void apc_send(uint8_t a, uint8_t b, uint8_t c) {
    const uint8_t m[3] = { a, b, c };
    if (write(apc.fds[1], m, 3) != 3) record('d', now_ns(), 1);
}

static void *apc_player(void *unused) {
    (void)unused;
    nap_ns((int64_t)(env_num("KO_LOOP_AT", 8.0) * 1e9));
    const double take = env_num("KO_TAKE", 2.0);
    const int64_t press = now_ns();
    record('p', press, 1);
    atomic_store(&loop_started_ns, press);
    apc_send(0x90, 2, 127);
    nap_ns(30000000);
    apc_send(0x80, 2, 0);
    nap_ns(press + (int64_t)(take * 1e9) - now_ns());
    record('p', now_ns(), 2);
    apc_send(0x90, 2, 127);
    nap_ns(30000000);
    apc_send(0x80, 2, 0);
    nap_ns(10000000000LL);
    const double rate = env_num("KO_FLOOD", 1000.0);
    if (rate <= 0.0) return NULL;
    record('f', now_ns(), (long)rate);
    static const uint8_t knobs[] = { 48, 49, 50, 51, 53, 54, 55, 57 };
    const int64_t begun = now_ns();
    for (long n = 0;; n++) {
        nap_ns(begun + (int64_t)((double)n / rate * 1e9) - now_ns());
        const long k = n % 40;
        if (k < 32) apc_send(0xB0, knobs[k % 8], knobs[k % 8] == 50 || knobs[k % 8] == 51 ? 127 : 0);
        else if (k < 36) apc_send(0x91, (uint8_t)(48 + (n / 40 * 4 + k) % 25), 100);
        else apc_send(0x81, (uint8_t)(48 + (n / 40 * 4 + k - 4) % 25), 0);
        if (n % 400 == 399) {
            const uint8_t pad = (uint8_t)(10 + (n / 800) % 4);
            apc_send(n / 400 % 2 ? 0x80 : 0x90, pad, n / 400 % 2 ? 0 : 127);
        }
    }
}

int snd_rawmidi_open(snd_rawmidi_t **in, snd_rawmidi_t **out, const char *name, int mode) {
    (void)mode;
    int card = -1;
    sscanf(name, "hw:%d", &card);
    if (card == kApcCard) {
        if (apc.fds[0] < 0) {
            const char *fifo = getenv("KO_APC_FIFO");
            if (fifo) {
                apc.fds[0] = open(fifo, O_RDWR | O_NONBLOCK);
                if (apc.fds[0] < 0) return -errno;
            } else {
                if (pipe2(apc.fds, O_NONBLOCK) != 0) return -errno;
                pthread_t t;
                pthread_create(&t, NULL, apc_player, NULL);
            }
        }
        if (in) *in = &apc;
        if (out) *out = &apc;
        return 0;
    }
    if (card == kKoCard && out) {
        record('o', now_ns(), 1);
        *out = &ko;
        if (in) *in = &ko;
        return 0;
    }
    return -ENODEV;
}

int snd_rawmidi_close(snd_rawmidi_t *m) {
    if (m == &ko) record('o', now_ns(), 0);
    return 0;
}

static double drain(struct _snd_rawmidi *m, double bytes_per_second) {
    const int64_t t = now_ns();
    m->queued -= (double)(t - m->drained_at) * 1e-9 * bytes_per_second;
    if (m->queued < 0.0) m->queued = 0.0;
    m->drained_at = t;
    return m->queued;
}

ssize_t snd_rawmidi_write(snd_rawmidi_t *m, const void *data, size_t n) {
    if (m == &apc) {
        drain(m, 3125.0);
        m->queued += (double)n;
        const uint8_t *led = data;
        for (size_t i = 0; i + 2 < n; i += 3)
            if (led[i + 1] == 15) record('l', now_ns(), led[i + 2]);
        return (ssize_t)n;
    }
    static _Atomic long writes;
    const long stall_every = (long)env_num("KO_CLOCK_STALL_EVERY", 0);
    if (stall_every > 0 && atomic_fetch_add(&writes, 1) % stall_every == stall_every - 1) {
        record('s', now_ns(), (long)env_num("KO_CLOCK_STALL_MS", 0));
        nap_ns((int64_t)(env_num("KO_CLOCK_STALL_MS", 0) * 1e6));
    }
    const long full_every = (long)env_num("KO_FULL_EVERY", 0);
    static _Atomic long tries;
    if (full_every > 0 && atomic_fetch_add(&tries, 1) % full_every == full_every - 1) {
        record('e', now_ns(), 1);
        return -EAGAIN;
    }
    const int64_t t = now_ns();
    for (size_t i = 0; i < n; i++) record('k', t, ((const uint8_t *)data)[i]);
    return (ssize_t)n;
}

ssize_t snd_rawmidi_read(snd_rawmidi_t *m, void *data, size_t n) {
    const ssize_t r = read(m->fds[0], data, n);
    if (r < 0) return -errno;
    uint8_t *b = data;
    ssize_t kept = 0;
    for (ssize_t i = 0; i < r; i++) {
        if (b[i] == 0xF9) atomic_store(&bass_on, 0);
        else if (b[i] == 0xFD) atomic_store(&bass_on, 1);
        else if (b[i] == 0xF5) open_window(now_ns(), 2);
        else if (b[i] == 0xF6) atomic_store(&sample_chirp, 1);
        else b[kept++] = b[i];
    }
    return kept ? kept : -EAGAIN;
}

int snd_rawmidi_poll_descriptors_count(snd_rawmidi_t *m) { (void)m; return 1; }

int snd_rawmidi_poll_descriptors(snd_rawmidi_t *m, struct pollfd *fds, unsigned space) {
    if (space < 1) return 0;
    fds->fd = m->fds[0];
    fds->events = POLLIN;
    fds->revents = 0;
    return 1;
}

int snd_rawmidi_status(snd_rawmidi_t *m, snd_rawmidi_status_t *st) {
    (void)st;
    const double queued = drain(m, 3125.0);
    last_room = queued >= 4096.0 ? 0 : (size_t)(4096.0 - queued);
    return 0;
}

size_t snd_rawmidi_status_get_avail(const snd_rawmidi_status_t *st) { (void)st; return last_room; }

int stat(const char *path, struct stat *st) {
    static int (*real)(const char *, struct stat *);
    if (!real) real = dlsym(RTLD_NEXT, "stat");
    if (strcmp(path, "/dev/snd/midiC1D0") == 0) return fstat(apc.fds[0], st);
    char buf[512];
    return real(fake_path(path, buf, sizeof buf), st);
}

enum { kMaxSamples = 1 << 20 };
static uintptr_t *profile;
static _Atomic long profiled;

static void take_sample(int sig, siginfo_t *info, void *context) {
    (void)sig;
    (void)info;
    const ucontext_t *u = context;
    const long at = atomic_fetch_add(&profiled, 1);
#if defined(__x86_64__)
    if (at < kMaxSamples) profile[at] = (uintptr_t)u->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
    if (at < kMaxSamples) profile[at] = (uintptr_t)u->uc_mcontext.pc;
#endif
}

static void profile_this_thread(void) {
    static _Thread_local int armed;
    if (armed || !getenv("KO_PROFILE")) return;
    armed = 1;
    if (!profile) profile = calloc(kMaxSamples, sizeof *profile);
    struct sigaction sa = { .sa_sigaction = take_sample, .sa_flags = SA_SIGINFO | SA_RESTART };
    sigaction(SIGPROF, &sa, NULL);
    struct sigevent ev = { .sigev_notify = SIGEV_THREAD_ID, .sigev_signo = SIGPROF };
    ev._sigev_un._tid = gettid();
    timer_t id;
    if (timer_create(CLOCK_THREAD_CPUTIME_ID, &ev, &id) != 0) return;
    const struct itimerspec every = { { 0, 250000 }, { 0, 250000 } };
    timer_settime(id, 0, &every, NULL);
}

__attribute__((destructor)) static void write_profile(void) {
    if (!profile) return;
    static FILE *(*real)(const char *, const char *);
    real = dlsym(RTLD_NEXT, "fopen");
    FILE *f = real(getenv("KO_PROFILE"), "w");
    const long n = atomic_load(&profiled) < kMaxSamples ? atomic_load(&profiled) : kMaxSamples;
    for (long i = 0; i < n; i++) {
        Dl_info where;
        if (dladdr((void *)profile[i], &where) && where.dli_fname)
            fprintf(f, "%s %lx\n", where.dli_fname, (unsigned long)(profile[i] - (uintptr_t)where.dli_fbase));
        else
            fprintf(f, "? %lx\n", (unsigned long)profile[i]);
    }
    fclose(f);
}

struct hw { unsigned long period, ring; unsigned channels; };

struct _snd_pcm {
    int playback;
    struct hw hw;
    int64_t started;
    long long appl;
    long long base;
    int running;
    int xrun;
    int64_t quiet_until;
    char name[32];
    struct _snd_pcm *linked;
    long avail_min;
};

static int card_lacks(snd_pcm_stream_t stream) {
    const char *shape = getenv("KO_SHAPE");
    if (!shape) return 0;
    if (strcmp(shape, "playback") == 0) return stream == SND_PCM_STREAM_CAPTURE;
    if (strcmp(shape, "capture") == 0) return stream == SND_PCM_STREAM_PLAYBACK;
    return 0;
}

int snd_pcm_open(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int mode) {
    (void)mode;
    if (strncmp(name, "hw:Virtual", 10) != 0) return -ENOENT;
    if (card_lacks(stream)) return -ENOENT;
    struct _snd_pcm *p = calloc(1, sizeof *p);
    p->playback = stream == SND_PCM_STREAM_PLAYBACK;
    snprintf(p->name, sizeof p->name, "%s", name);
    *out = p;
    return 0;
}

int snd_pcm_close(snd_pcm_t *p) { free(p); return 0; }
const char *snd_pcm_name(snd_pcm_t *p) { return p->name; }
snd_pcm_stream_t snd_pcm_stream(snd_pcm_t *p) { return p->playback ? SND_PCM_STREAM_PLAYBACK : SND_PCM_STREAM_CAPTURE; }
size_t snd_pcm_hw_params_sizeof(void) { return 512; }
size_t snd_pcm_sw_params_sizeof(void) { return 512; }
#define HW(p) ((struct hw *)(p))
int snd_pcm_hw_params_any(snd_pcm_t *p, snd_pcm_hw_params_t *h) { (void)p; memset(h, 0, 512); return 0; }
int snd_pcm_hw_params_set_access(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_access_t a) { (void)p; (void)h; (void)a; return 0; }
int snd_pcm_hw_params_test_format(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_format_t f) { (void)p; (void)h; return f == SND_PCM_FORMAT_S32_LE ? 0 : -EINVAL; }
int snd_pcm_hw_params_set_format(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_format_t f) { return snd_pcm_hw_params_test_format(p, h, f); }
int snd_pcm_hw_params_get_channels_min(const snd_pcm_hw_params_t *h, unsigned *v) { (void)h; *v = 2; return 0; }
int snd_pcm_hw_params_get_channels_max(const snd_pcm_hw_params_t *h, unsigned *v) { (void)h; *v = 2; return 0; }
int snd_pcm_hw_params_set_channels(snd_pcm_t *p, snd_pcm_hw_params_t *h, unsigned v) { (void)p; HW(h)->channels = v; return v == 2 ? 0 : -EINVAL; }
int snd_pcm_hw_params_set_rate(snd_pcm_t *p, snd_pcm_hw_params_t *h, unsigned v, int d) { (void)p; (void)h; (void)d; return v == kRate ? 0 : -EINVAL; }
int snd_pcm_hw_params_set_rate_near(snd_pcm_t *p, snd_pcm_hw_params_t *h, unsigned *v, int *d) { (void)p; (void)h; (void)d; *v = kRate; return 0; }
int snd_pcm_hw_params_set_period_size_near(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_uframes_t *v, int *d) { (void)p; (void)d; HW(h)->period = *v; return 0; }
int snd_pcm_hw_params_set_buffer_size_near(snd_pcm_t *p, snd_pcm_hw_params_t *h, snd_pcm_uframes_t *v) {
    (void)p;
    const unsigned long least = (unsigned long)env_num("KO_RING", 256);
    if (*v < least) return -EINVAL;
    HW(h)->ring = *v;
    return 0;
}
int snd_pcm_hw_params(snd_pcm_t *p, snd_pcm_hw_params_t *h) { p->hw = *HW(h); return 0; }
int snd_pcm_sw_params_current(snd_pcm_t *p, snd_pcm_sw_params_t *s) { (void)p; (void)s; return 0; }
int snd_pcm_sw_params_set_avail_min(snd_pcm_t *p, snd_pcm_sw_params_t *s, snd_pcm_uframes_t v) { (void)s; p->avail_min = (long)v; return 0; }
int snd_pcm_sw_params_set_tstamp_mode(snd_pcm_t *p, snd_pcm_sw_params_t *s, snd_pcm_tstamp_t v) { (void)p; (void)s; (void)v; return 0; }
int snd_pcm_sw_params_set_tstamp_type(snd_pcm_t *p, snd_pcm_sw_params_t *s, snd_pcm_tstamp_type_t v) { (void)p; (void)s; (void)v; return 0; }
int snd_pcm_sw_params_set_start_threshold(snd_pcm_t *p, snd_pcm_sw_params_t *s, snd_pcm_uframes_t v) { (void)p; (void)s; (void)v; return 0; }
int snd_pcm_sw_params(snd_pcm_t *p, snd_pcm_sw_params_t *s) { (void)p; (void)s; return 0; }
int snd_pcm_get_params(snd_pcm_t *p, snd_pcm_uframes_t *ring, snd_pcm_uframes_t *period) { *ring = p->hw.ring; *period = p->hw.period; return 0; }

static double card_rate(void) {
    static double rate;
    if (rate == 0.0) rate = kRate * (1.0 + env_num("KO_PPM", 0.0) * 1e-6);
    return rate;
}

static long long hw_frames(const struct _snd_pcm *p) {
    if (!p->running) return 0;
    const double f = (double)(now_ns() - p->started) * 1e-9 * card_rate();
    return (long long)(f / kUsbFrames) * kUsbFrames;
}

static long avail(struct _snd_pcm *p) {
    if (p->xrun) return -EPIPE;
    const long long hw = hw_frames(p);
    const long a = p->playback ? (long)(p->hw.ring - (unsigned long)(p->appl - hw)) : (long)(hw - p->appl);
    const long slack = (long)env_num("KO_HOST_SLACK_FRAMES", 1920);
    const int broke = p->playback ? hw > p->appl + slack : a > (long)p->hw.ring + slack;
    if (p->running && broke) {
        p->xrun = 1;
        record('x', now_ns(), p->playback);
        return -EPIPE;
    }
    return a;
}

int snd_pcm_prepare(snd_pcm_t *p) {
    p->base += p->appl;
    p->appl = 0;
    p->running = 0;
    p->xrun = 0;
    return 0;
}
int snd_pcm_drop(snd_pcm_t *p) { p->running = 0; return 0; }
static void start_together(struct _snd_pcm *p, int64_t at) {
    if (!p->running) { p->started = at; p->running = 1; }
    if (p->linked && !p->linked->running) { p->linked->started = p->started; p->linked->running = 1; }
}
int snd_pcm_start(snd_pcm_t *p) {
    start_together(p, now_ns());
    return 0;
}
int snd_pcm_link(snd_pcm_t *a, snd_pcm_t *b) {
    a->linked = b;
    b->linked = a;
    return 0;
}
int snd_pcm_unlink(snd_pcm_t *p) {
    if (p->linked) p->linked->linked = NULL;
    p->linked = NULL;
    return 0;
}
int snd_pcm_recover(snd_pcm_t *p, int err, int silent) { (void)silent; return err == -EPIPE ? snd_pcm_prepare(p) : err; }
snd_pcm_sframes_t snd_pcm_avail_update(snd_pcm_t *p) { return avail(p); }
int snd_pcm_delay(snd_pcm_t *p, snd_pcm_sframes_t *d) {
    const long a = avail(p);
    if (a < 0) return (int)a;
    *d = p->playback ? (long)p->hw.ring - a : a;
    return 0;
}

struct status {
    snd_pcm_state_t state;
    snd_pcm_uframes_t avail;
    snd_pcm_sframes_t delay;
    snd_htimestamp_t stamp;
};
#define STATUS(p) ((struct status *)(p))
size_t snd_pcm_status_sizeof(void) { return sizeof(struct status); }
int snd_pcm_status(snd_pcm_t *p, snd_pcm_status_t *s) {
    const long a = avail(p);
    memset(s, 0, sizeof(struct status));
    clock_gettime(CLOCK_MONOTONIC, &STATUS(s)->stamp);
    STATUS(s)->state = a < 0 ? SND_PCM_STATE_XRUN : p->running ? SND_PCM_STATE_RUNNING : SND_PCM_STATE_PREPARED;
    if (a < 0) return 0;
    STATUS(s)->avail = (snd_pcm_uframes_t)a;
    if (p->running) STATUS(s)->delay = p->playback ? (long)p->hw.ring - a : a;
    return 0;
}
snd_pcm_state_t snd_pcm_status_get_state(const snd_pcm_status_t *s) { return ((const struct status *)s)->state; }
snd_pcm_uframes_t snd_pcm_status_get_avail(const snd_pcm_status_t *s) { return ((const struct status *)s)->avail; }
snd_pcm_sframes_t snd_pcm_status_get_delay(const snd_pcm_status_t *s) { return ((const struct status *)s)->delay; }
void snd_pcm_status_get_htstamp(const snd_pcm_status_t *s, snd_htimestamp_t *at) { *at = ((const struct status *)s)->stamp; }
snd_pcm_state_t snd_pcm_state(snd_pcm_t *p) {
    const long a = avail(p);
    return a < 0 ? SND_PCM_STATE_XRUN : p->running ? SND_PCM_STATE_RUNNING : SND_PCM_STATE_PREPARED;
}

static long wait_for(struct _snd_pcm *p, long want) {
    for (;;) {
        const long a = avail(p);
        if (a < 0 || a >= want) return a;
        nap_ns((int64_t)((double)(want - a) / kRate * 1e9 * 0.5) + 50000);
    }
}

int snd_pcm_wait(snd_pcm_t *p, int timeout_ms) {
    const long want = p->avail_min > 0 ? p->avail_min : 1;
    const int64_t until = now_ns() + (int64_t)timeout_ms * 1000000LL;
    for (;;) {
        const long a = avail(p);
        if (a < 0) return (int)a;
        if (a >= want) return 1;
        if (timeout_ms >= 0 && now_ns() >= until) return 0;
        nap_ns((int64_t)((double)(want - a) / kRate * 1e9 * 0.5) + 50000);
    }
}

snd_pcm_sframes_t snd_pcm_readi(snd_pcm_t *p, void *data, snd_pcm_uframes_t n) {
    profile_this_thread();
    static double next_stall;
    const double every = env_num("KO_AUDIO_STALL_EVERY_S", 0);
    const double t = (double)now_ns() * 1e-9;
    if (every > 0.0) {
        if (next_stall == 0.0) next_stall = t + 30.0;
        if (t >= next_stall) {
            next_stall = t + every;
            record('z', now_ns(), (long)env_num("KO_AUDIO_STALL_MS", 0));
            nap_ns((int64_t)(env_num("KO_AUDIO_STALL_MS", 0) * 1e6));
        }
    }
    snd_pcm_start(p);
    const long late = avail(p) - (long)n;
    if (late > 64) record('L', now_ns(), late);
    const long a = wait_for(p, (long)n);
    if (a < 0) return a;
    int32_t *x = data;
    const int64_t loop_at = atomic_load(&loop_started_ns);
    const double probe_every = env_num("KO_PROBE_EVERY_S", 5.0);
    static int64_t next_probe, jam_probe;
    static int took_click;
    static long chirp = kChirp, sampled = kChirp;
    const int jam = getenv("KO_APC_FIFO") != NULL;
    for (snd_pcm_uframes_t i = 0; i < n; i++) {
        const int64_t at = p->started + (int64_t)((double)(p->appl + (long long)i) / card_rate() * 1e9);
        x[2 * i] = 0;
        x[2 * i + 1] = 0;
        if (jam) {
            const double t = (double)(p->base + p->appl + (long long)i) / kRate;
            const double bar = fmod(t, 2.0);
            if (atomic_load(&bass_on)) x[2 * i] = (int32_t)(2.0e8 * exp(-3.0 * fmod(t, 0.5)) * sin(2.0 * M_PI * (55.0 + 13.75 * floor(bar * 2.0)) * t));
            if (!jam_probe) jam_probe = at + 20000000000LL;
            if (atomic_exchange(&sample_chirp, 0)) sampled = 0;
            if (sampled < kChirp) x[2 * i] = chirp_at(sampled++);
            if (at >= jam_probe && atomic_load(&bass_on) && !atomic_load(&window_at)) {
                jam_probe += 10000000000LL;
                chirp = 0;
                open_window(at, 1);
            }
            if (chirp < kChirp) x[2 * i + 1] = chirp_at(chirp++);
            continue;
        }
        if (loop_at && !took_click && at >= loop_at + 500000000LL) {
            took_click = 1;
            next_probe = at + 20000000000LL;
            x[2 * i] = 1700000000;
            record('i', at, 1);
        } else if (next_probe && at >= next_probe) {
            next_probe = at + (int64_t)(probe_every * 1e9);
            x[2 * i + 1] = 500000000;
            record('i', at, 2);
        }
    }
    p->appl += (long long)n;
    return (snd_pcm_sframes_t)n;
}

snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *p, const void *data, snd_pcm_uframes_t n) {
    const long a = p->running ? wait_for(p, (long)n) : avail(p);
    if (a < 0) return a;
    const int32_t *x = data;
    if (!p->running) start_together(p, now_ns());
    const int jam = getenv("KO_APC_FIFO") != NULL;
    for (snd_pcm_uframes_t i = 0; i < n; i++) {
        const double v = fabs((double)x[2 * i]) / 2147483648.0;
        const int64_t at = p->started + (int64_t)((double)(p->appl + (long long)i) / card_rate() * 1e9);
        if (jam) { keep_window(at, (float)((double)x[2 * i] / 2147483648.0)); continue; }
        if (v < 0.02) continue;
        if (at < p->quiet_until) continue;
        p->quiet_until = at + 30000000;
        record('a', at, (long)(v * 10000.0));
    }
    p->appl += (long long)n;
    p->running = 1;
    return (snd_pcm_sframes_t)n;
}

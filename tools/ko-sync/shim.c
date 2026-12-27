#define _GNU_SOURCE
#include <arpa/inet.h>
#include <alsa/asoundlib.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <math.h>
#include <net/if.h>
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
#include <sys/statvfs.h>
#include <time.h>
#include <glob.h>
#include <sys/inotify.h>
#include <sys/random.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#include "vclock.h"

enum { kApcCard = 1, kKoCard = 2, kKeyboardCard = 3, kRate = 48000, kUsbFrames = 48 };

static double env_num(const char *name, double fallback) {
    const char *v = getenv(name);
    return v ? atof(v) : fallback;
}

static void rt_quiet_leave(int *quieted) { if (*quieted) vclock_rt_quiet_end(); }
#define RT_QUIET __attribute__((cleanup(rt_quiet_leave))) int rt_quiet_guard = vclock_rt_quiet_begin(); (void)rt_quiet_guard

static int jam_mode(void) { return getenv("KO_APC_FIFO") != NULL || vclock_has_player(); }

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
    static const struct { const char *prefix; const char *env; } kMoved[] = { { "/proc/asound", "KO_ASOUND" }, { "/run/aloop", "KO_RUN_DIR" } };
    if (!path) return path;
    for (size_t i = 0; i < sizeof kMoved / sizeof kMoved[0]; i++) {
        const size_t len = strlen(kMoved[i].prefix);
        const char *to = getenv(kMoved[i].env);
        if (to && strncmp(path, kMoved[i].prefix, len) == 0 && (path[len] == 0 || path[len] == '/')) {
            snprintf(buf, n, "%s%s", to, path + len);
            return buf;
        }
    }
    return path;
}

static int is_random_device(const char *path) {
    return vclock_on() && path && (strcmp(path, "/dev/urandom") == 0 || strcmp(path, "/dev/random") == 0);
}

static int random_file(void) {
    const int fd = memfd_create("ko-random", MFD_CLOEXEC);
    if (fd < 0) return fd;
    uint8_t block[65536];
    const int filled = getrandom(block, sizeof block, 0) == (ssize_t)sizeof block;
    if (!filled || write(fd, block, sizeof block) != (ssize_t)sizeof block || lseek(fd, 0, SEEK_SET) != 0) { close(fd); return -1; }
    return fd;
}

FILE *fopen(const char *path, const char *mode) {
    static FILE *(*real)(const char *, const char *);
    if (!real) real = dlsym(RTLD_NEXT, "fopen");
    if (is_random_device(path)) {
        const int fd = random_file();
        return fd < 0 ? NULL : fdopen(fd, "r");
    }
    char buf[512];
    return real(fake_path(path, buf, sizeof buf), mode);
}

typedef int (*open_fn)(const char *, int, ...);
typedef int (*openat_fn)(int, const char *, int, ...);

static open_fn real_open(const char *name) {
    static open_fn plain, wide;
    open_fn *slot = strcmp(name, "open") == 0 ? &plain : &wide;
    if (!*slot) *slot = (open_fn)dlsym(RTLD_NEXT, name);
    return *slot;
}

static int open_moved(const char *name, const char *path, int flags, mode_t mode) {
    if (is_random_device(path)) return random_file();
    char buf[512];
    return real_open(name)(fake_path(path, buf, sizeof buf), flags, mode);
}

static mode_t open_mode(int flags, va_list args) {
    return (flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE ? (mode_t)va_arg(args, int) : 0;
}

int open(const char *path, int flags, ...) {
    va_list args;
    va_start(args, flags);
    const mode_t mode = open_mode(flags, args);
    va_end(args);
    return open_moved("open", path, flags, mode);
}

int open64(const char *path, int flags, ...) {
    va_list args;
    va_start(args, flags);
    const mode_t mode = open_mode(flags, args);
    va_end(args);
    return open_moved("open64", path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...) {
    static openat_fn real;
    if (!real) real = (openat_fn)dlsym(RTLD_NEXT, "openat");
    va_list args;
    va_start(args, flags);
    const mode_t mode = open_mode(flags, args);
    va_end(args);
    if (is_random_device(path)) return random_file();
    char buf[512];
    return real(dirfd, fake_path(path, buf, sizeof buf), flags, mode);
}

int access(const char *path, int how) {
    static int (*real)(const char *, int);
    if (!real) real = dlsym(RTLD_NEXT, "access");
    char buf[512];
    return real(fake_path(path, buf, sizeof buf), how);
}

int mkdir(const char *path, mode_t mode) {
    static int (*real)(const char *, mode_t);
    if (!real) real = dlsym(RTLD_NEXT, "mkdir");
    char buf[512];
    return real(fake_path(path, buf, sizeof buf), mode);
}

int unlink(const char *path) {
    static int (*real)(const char *);
    if (!real) real = dlsym(RTLD_NEXT, "unlink");
    char buf[512];
    return real(fake_path(path, buf, sizeof buf));
}

int rename(const char *from, const char *to) {
    static int (*real)(const char *, const char *);
    if (!real) real = dlsym(RTLD_NEXT, "rename");
    char a[512], b[512];
    return real(fake_path(from, a, sizeof a), fake_path(to, b, sizeof b));
}

int inotify_add_watch(int fd, const char *path, uint32_t mask) {
    static int (*real)(int, const char *, uint32_t);
    if (!real) real = dlsym(RTLD_NEXT, "inotify_add_watch");
    char buf[512];
    return real(fd, fake_path(path, buf, sizeof buf), mask);
}

int glob(const char *pattern, int flags, int (*on_error)(const char *, int), glob_t *out) {
    static int (*real)(const char *, int, int (*)(const char *, int), glob_t *);
    if (!real) real = dlsym(RTLD_NEXT, "glob");
    char buf[512];
    return real(fake_path(pattern, buf, sizeof buf), flags, on_error, out);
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

static int wlan_has_address(void) {
    const char *periods = getenv("KO_WLAN");
    if (!periods) return 0;
    static _Atomic int64_t began;
    int64_t none = 0;
    const int64_t now = now_ns();
    atomic_compare_exchange_strong(&began, &none, now);
    const double at = (double)(now - atomic_load(&began)) * 1e-9;
    while (*periods) {
        char *end;
        const double from = strtod(periods, &end);
        if (end == periods || *end != '-') return 0;
        periods = end + 1;
        double to = strtod(periods, &end);
        if (end == periods) to = INFINITY;
        if (at >= from && at < to) return 1;
        if (*end != ',') return 0;
        periods = end + 1;
    }
    return 0;
}

int getifaddrs(struct ifaddrs **list) {
    static char name[] = "wlan0";
    static struct sockaddr_in address;
    static struct ifaddrs wlan;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    wlan.ifa_name = name;
    wlan.ifa_flags = IFF_UP | IFF_RUNNING | IFF_MULTICAST;
    wlan.ifa_addr = (struct sockaddr *)&address;
    *list = wlan_has_address() ? &wlan : NULL;
    return 0;
}

void freeifaddrs(struct ifaddrs *list) { (void)list; }

int connect(int fd, const struct sockaddr *addr, socklen_t len) {
    static int (*real)(int, const struct sockaddr *, socklen_t);
    if (!real) real = dlsym(RTLD_NEXT, "connect");
    if (getenv("KO_WLAN") && addr && addr->sa_family == AF_INET && ntohs(((const struct sockaddr_in *)addr)->sin_port) == 20808) {
        if (wlan_has_address()) return 0;
        errno = ENETUNREACH;
        return -1;
    }
    return real(fd, addr, len);
}

struct hw { unsigned long period, ring; unsigned channels; };

struct _snd_pcm {
    int gone;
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

static double card_rate(void) {
    static double rate;
    if (rate == 0.0) rate = kRate * (1.0 + env_num("KO_PPM", 0.0) * 1e-6);
    return rate;
}

static struct _snd_pcm *_Atomic instrument_playback;

struct _snd_rawmidi {
    int card;
    int fds[2];
    int64_t drained_at;
    double queued;
    int stamped;
};

static struct _snd_rawmidi apc = { kApcCard, { -1, -1 }, 0, 0.0, 0 };
static struct _snd_rawmidi ko = { kKoCard, { -1, -1 }, 0, 0.0, 0 };
static struct _snd_rawmidi keyboard = { kKeyboardCard, { -1, -1 }, 0, 0.0, 0 };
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

static int apc_is_off(void) {
    static char path[512];
    static _Atomic int pulls = -1;
    if (atomic_load(&pulls) < 0) atomic_store(&pulls, getenv("KO_CONTROLLER_PULL") != NULL);
    if (!atomic_load(&pulls)) return 0;
    if (!path[0]) snprintf(path, sizeof path, "%s/apc.off", getenv("KO_ASOUND") ? getenv("KO_ASOUND") : "");
    return access(path, F_OK) == 0;
}

static _Atomic int apc_handle_dead;

static void drop_apc_bytes(void) {
    uint8_t gone[256];
    while (apc.fds[0] >= 0 && read(apc.fds[0], gone, sizeof gone) > 0) {}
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

static int played_by_socket(void) { return vclock_has_player(); }

static int open_apc_input(void) {
    static pthread_mutex_t opening = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&opening);
    int result = 0;
    if (apc.fds[0] < 0) {
        const char *fifo = getenv("KO_APC_FIFO");
        if (fifo && !played_by_socket()) {
            apc.fds[0] = open(fifo, O_RDWR | O_NONBLOCK);
            if (apc.fds[0] < 0) result = -errno;
        } else if (pipe2(apc.fds, O_NONBLOCK) != 0) {
            result = -errno;
        } else if (!played_by_socket()) {
            pthread_t t;
            pthread_create(&t, NULL, apc_player, NULL);
        }
    }
    pthread_mutex_unlock(&opening);
    return result;
}

void shim_player_midi(const uint8_t *bytes, size_t n) {
    if (apc_is_off()) {
        static const uint8_t wake = 0xFE;
        if (!atomic_exchange(&apc_handle_dead, 1) && open_apc_input() == 0 && write(apc.fds[1], &wake, 1) != 1) record('d', now_ns(), 1);
        return;
    }
    if (open_apc_input() != 0 || write(apc.fds[1], bytes, n) != (ssize_t)n) record('d', now_ns(), (long)n);
}

int snd_rawmidi_open(snd_rawmidi_t **in, snd_rawmidi_t **out, const char *name, int mode) {
    (void)mode;
    int card = -1;
    sscanf(name, "hw:%d", &card);
    fprintf(stderr, "[shim] rawmidi %s opened for%s%s\n", name, in ? " input" : "", out ? " output" : "");
    if (card == kApcCard) {
        if (apc_is_off()) return -ENODEV;
        const int failed = open_apc_input();
        if (failed) return failed;
        if (atomic_exchange(&apc_handle_dead, 0)) drop_apc_bytes();
        if (in) *in = &apc;
        if (out) *out = &apc;
        return 0;
    }
    if (card == kKeyboardCard && getenv("KO_KEYBOARD")) {
        if (keyboard.fds[0] < 0 && pipe2(keyboard.fds, O_NONBLOCK) != 0) return -errno;
        if (in) *in = &keyboard;
        if (out) *out = &keyboard;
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
    if (m == &apc && apc_is_off()) drop_apc_bytes();
    return 0;
}

static double drain(struct _snd_rawmidi *m, double bytes_per_second) {
    const int64_t t = now_ns();
    m->queued -= (double)(t - m->drained_at) * 1e-9 * bytes_per_second;
    if (m->queued < 0.0) m->queued = 0.0;
    m->drained_at = t;
    return m->queued;
}

static long long playback_sample(int64_t t) {
    const struct _snd_pcm *play = atomic_load(&instrument_playback);
    if (!vclock_on() || !play || !play->running) return -1;
    return play->base + (long long)floor((double)(t - play->started) * 1e-9 * card_rate());
}

static void keyboard_says(const uint8_t *bytes, size_t n) {
    if (write(keyboard.fds[1], bytes, n) != (ssize_t)n) record('d', now_ns(), 3);
}

static void keyboard_frame(uint8_t type, uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    const uint8_t m[11] = { 0xF0, 0x7D, 0x4D, 0x34, 1, type, a, b, c, d, 0xF7 };
    keyboard_says(m, sizeof m);
}

static _Atomic int keyboard_session;

static void keyboard_lives(void) {
    enum { kHello = 0x41, kMode, kTempo, kElite = 3, kOurControls = 1, kWantsTheBeat = 8 };
    enum { kSmkSideAt = 20, kBackAt = 22, kItsTempoAt = 25, kGoneFrom = 40, kGoneUntil = 50 };
    static const uint8_t its_own_transport_and_track[] = { 0xFA, 0xF8, 0x90, 60, 100, 0x80, 60, 0, 0xFC };
    static int64_t next;
    static int second;
    if (keyboard.fds[0] < 0) return;
    const int64_t t = now_ns();
    if (next == 0) next = t;
    if (t < next) return;
    next += 1000000000LL;
    second++;
    if (second >= kGoneFrom && second < kGoneUntil) return;
    const int session = atomic_load(&keyboard_session);
    keyboard_frame(kHello, kElite, (uint8_t)(session & 127), (uint8_t)(session >> 7), kOurControls | kWantsTheBeat);
    if (second == kSmkSideAt) keyboard_frame(kMode, 0, 0, 0, 0);
    if (second == kBackAt) keyboard_frame(kMode, kOurControls, 0, 0, 0);
    if (second == kItsTempoAt) keyboard_frame(kTempo, 1330 & 127, 1330 >> 7, 1, 0);
    if (second % 5 == 3) keyboard_says(its_own_transport_and_track, sizeof its_own_transport_and_track);
}

static void keyboard_hears(const uint8_t *m, size_t n, long long sample) {
    enum { kAnnounce = 0x01, kBye = 0x0F, kBeat = 0x17 };
    static int frames;
    if (n < 7 || m[1] != 0x7D) return;
    if (m[5] == kAnnounce) {
        const int session = m[7] | m[8] << 7;
        if (session != atomic_load(&keyboard_session)) frames = 0;
        atomic_store(&keyboard_session, session);
        if (m[9] != frames) record('m', now_ns(), m[9]);
        frames = m[9];
        return;
    }
    if (m[5] != kBye) frames = (frames + 1) & 127;
    record('h', sample, m[5]);
    if (m[5] == kBeat) record('b', sample, m[9] | m[10] << 7 | m[11] << 14);
}

static ssize_t keyboard_takes(const uint8_t *data, size_t n) {
    static uint8_t message[256];
    static size_t have;
    drain(&keyboard, 30000.0);
    keyboard.queued += (double)n;
    const long long sample = playback_sample(now_ns());
    for (size_t i = 0; i < n; i++) {
        const uint8_t b = data[i];
        if (b == 0xF0) have = 0;
        const int in_message = have > 0 || b == 0xF0;
        if (!in_message || b >= 0xF8) { record('Q', sample, b); continue; }
        if (have < sizeof message) message[have++] = b;
        if (b != 0xF7) continue;
        keyboard_hears(message, have, sample);
        have = 0;
    }
    return (ssize_t)n;
}

ssize_t snd_rawmidi_write(snd_rawmidi_t *m, const void *data, size_t n) {
    if (m == &keyboard) return keyboard_takes(data, n);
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
    const long long sample = playback_sample(t);
    if (sample >= 0) {
        for (size_t i = 0; i < n; i++) record('K', sample, ((const uint8_t *)data)[i]);
    }
    return (ssize_t)n;
}

static int steady_input(void) {
    static int steady = -1;
    if (steady < 0) steady = getenv("KO_STEADY_INPUT") != NULL;
    return steady;
}

ssize_t snd_rawmidi_read(snd_rawmidi_t *m, void *data, size_t n) {
    if (m == &apc && (apc_is_off() || atomic_load(&apc_handle_dead))) {
        drop_apc_bytes();
        return -ENODEV;
    }
    const ssize_t r = read(m->fds[0], data, n);
    if (r < 0) return -errno;
    if (m == &keyboard) return r;
    uint8_t *b = data;
    ssize_t kept = 0;
    for (ssize_t i = 0; i < r; i++) {
        if (b[i] == 0xF9) { if (!steady_input()) atomic_store(&bass_on, 0); }
        else if (b[i] == 0xFD) { if (!steady_input()) atomic_store(&bass_on, 1); }
        else if (b[i] == 0xF5) { if (!steady_input()) open_window(now_ns(), 2); }
        else if (b[i] == 0xF6) { if (!steady_input()) atomic_store(&sample_chirp, 1); }
        else b[kept++] = b[i];
    }
    return kept ? kept : -EAGAIN;
}

#if defined(SND_LIB_VERSION) && SND_LIB_VERSION >= 0x010206
struct _snd_rawmidi_params {
    int stamped;
};

int snd_rawmidi_params_malloc(snd_rawmidi_params_t **p) {
    *p = calloc(1, sizeof **p);
    return *p ? 0 : -ENOMEM;
}

void snd_rawmidi_params_free(snd_rawmidi_params_t *p) { free(p); }

int snd_rawmidi_params_current(snd_rawmidi_t *m, snd_rawmidi_params_t *p) {
    p->stamped = m->stamped;
    return 0;
}

int snd_rawmidi_params_set_read_mode(const snd_rawmidi_t *m, snd_rawmidi_params_t *p, snd_rawmidi_read_mode_t mode) {
    (void)m;
    p->stamped = mode == SND_RAWMIDI_READ_TSTAMP;
    return 0;
}

int snd_rawmidi_params_set_clock_type(const snd_rawmidi_t *m, snd_rawmidi_params_t *p, snd_rawmidi_clock_t clock) {
    (void)m;
    (void)p;
    return clock == SND_RAWMIDI_CLOCK_MONOTONIC_RAW || clock == SND_RAWMIDI_CLOCK_MONOTONIC ? 0 : -EINVAL;
}

int snd_rawmidi_params(snd_rawmidi_t *m, snd_rawmidi_params_t *p) {
    m->stamped = p->stamped;
    return 0;
}

ssize_t snd_rawmidi_tread(snd_rawmidi_t *m, struct timespec *stamp, void *data, size_t n) {
    const ssize_t got = snd_rawmidi_read(m, data, n);
    if (got > 0 && stamp) clock_gettime(CLOCK_MONOTONIC_RAW, stamp);
    return got;
}
#endif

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

static int under_usb_mount(const char *path, int parent_only) {
    const char *mount = getenv("KO_USB_MOUNT");
    if (!mount || !path) return 0;
    const size_t n = strlen(mount);
    if (strncmp(path, mount, n) != 0) return 0;
    return parent_only ? strcmp(path + n, "/..") == 0 : path[n] == 0 || path[n] == '/';
}

static void fixed_drive(struct statvfs *sv) {
    memset(sv, 0, sizeof *sv);
    sv->f_bsize = sv->f_frsize = 4096;
    sv->f_blocks = (16ULL << 30) / 4096;
    sv->f_bfree = sv->f_bavail = (15ULL << 30) / 4096;
    sv->f_files = sv->f_ffree = sv->f_favail = 1 << 20;
    sv->f_namemax = 255;
}

int statvfs(const char *path, struct statvfs *sv) {
    static int (*real)(const char *, struct statvfs *);
    if (!real) real = dlsym(RTLD_NEXT, "statvfs");
    if (under_usb_mount(path, 0)) { fixed_drive(sv); return 0; }
    return real(path, sv);
}

static int stat_moved(const char *path, struct stat *st) {
    static int (*real)(const char *, struct stat *);
    if (!real) real = dlsym(RTLD_NEXT, "stat");
    char buf[512];
    const int r = real(fake_path(path, buf, sizeof buf), st);
    if (r == 0 && under_usb_mount(path, 1)) st->st_dev ^= 1;
    return r;
}

#if defined(__GLIBC__)
int statvfs64(const char *path, struct statvfs64 *sv) {
    static int (*real)(const char *, struct statvfs64 *);
    if (!real) real = dlsym(RTLD_NEXT, "statvfs64");
    if (under_usb_mount(path, 0)) {
        struct statvfs fixed;
        fixed_drive(&fixed);
        memset(sv, 0, sizeof *sv);
        sv->f_bsize = fixed.f_bsize;
        sv->f_frsize = fixed.f_frsize;
        sv->f_blocks = fixed.f_blocks;
        sv->f_bfree = fixed.f_bfree;
        sv->f_bavail = fixed.f_bavail;
        sv->f_files = fixed.f_files;
        sv->f_ffree = fixed.f_ffree;
        sv->f_favail = fixed.f_favail;
        sv->f_namemax = fixed.f_namemax;
        return 0;
    }
    return real(path, sv);
}

int stat64(const char *path, struct stat64 *st) {
    static int (*real)(const char *, struct stat64 *);
    if (!real) real = dlsym(RTLD_NEXT, "stat64");
    char buf[512];
    const int r = real(fake_path(path, buf, sizeof buf), st);
    if (r == 0 && under_usb_mount(path, 1)) st->st_dev ^= 1;
    return r;
}
#endif

int stat(const char *path, struct stat *st) {
    if (strcmp(path, "/dev/snd/midiC3D0") == 0 && keyboard.fds[0] >= 0) return fstat(keyboard.fds[0], st);
    if (strcmp(path, "/dev/snd/midiC1D0") == 0) {
        if (apc_is_off()) {
            errno = ENOENT;
            return -1;
        }
        if (played_by_socket()) open_apc_input();
        return fstat(apc.fds[0], st);
    }
    return stat_moved(path, st);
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
#if defined(sigev_notify_thread_id)
    ev.sigev_notify_thread_id = gettid();
#else
    ev._sigev_un._tid = gettid();
#endif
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


static int card_lacks(snd_pcm_stream_t stream) {
    const char *shape = getenv("KO_SHAPE");
    if (!shape) return 0;
    if (strcmp(shape, "playback") == 0) return stream == SND_PCM_STREAM_CAPTURE;
    if (strcmp(shape, "capture") == 0) return stream == SND_PCM_STREAM_PLAYBACK;
    return 0;
}

static int card_is_off(void) {
    static char path[512];
    if (!path[0]) snprintf(path, sizeof path, "%s/card.off", getenv("KO_ASOUND") ? getenv("KO_ASOUND") : "");
    return access(path, F_OK) == 0;
}

int snd_pcm_open(snd_pcm_t **out, const char *name, snd_pcm_stream_t stream, int mode) {
    (void)mode;
    if (strncmp(name, "hw:Virtual", 10) != 0) return -ENOENT;
    if (card_lacks(stream)) return -ENOENT;
    if (getenv("KO_CARD_PULL") && card_is_off()) return -ENODEV;
    struct _snd_pcm *p = calloc(1, sizeof *p);
    p->playback = stream == SND_PCM_STREAM_PLAYBACK;
    snprintf(p->name, sizeof p->name, "%s", name);
    if (p->playback) atomic_store(&instrument_playback, p);
    *out = p;
    return 0;
}

int snd_pcm_close(snd_pcm_t *p) {
    struct _snd_pcm *expected = p;
    atomic_compare_exchange_strong(&instrument_playback, &expected, NULL);
    free(p);
    return 0;
}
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


static int64_t hw_reaches(const struct _snd_pcm *p, long long frames) {
    const long long packets = frames <= 0 ? 0 : (frames + kUsbFrames - 1) / kUsbFrames;
    return p->started + (int64_t)ceil((double)(packets * kUsbFrames) / card_rate() * 1e9);
}

static long long hw_needed(const struct _snd_pcm *p, long want) {
    return p->playback ? p->appl + want - (long long)p->hw.ring : p->appl + want;
}

static void sleep_until_room(const struct _snd_pcm *p, long want, int64_t limit) {
    const int64_t now = now_ns();
    int64_t at = p->running ? hw_reaches(p, hw_needed(p, want)) : limit;
    if (at > limit) at = limit;
    vclock_sleep_until(at > now ? at : now + 1, "snd_pcm room");
}

static struct {
    FILE *file;
    long long frames;
    int finished;
    pthread_mutex_t lock;
} out_wav = { NULL, 0, 0, PTHREAD_MUTEX_INITIALIZER };

static void put_le(uint8_t *at, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; i++) at[i] = (uint8_t)(v >> (8 * i));
}

static void wav_header(uint8_t *h, long long frames, unsigned channels, unsigned bytes_per_sample) {
    const unsigned long long whole = (unsigned long long)frames * channels * bytes_per_sample;
    const uint32_t data = whole > 0xFFFFFFD0ULL ? 0xFFFFFFD0U : (uint32_t)whole;
    memcpy(h, "RIFF", 4);
    put_le(h + 4, data + 36, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le(h + 16, 16, 4);
    put_le(h + 20, 1, 2);
    put_le(h + 22, channels, 2);
    put_le(h + 24, kRate, 4);
    put_le(h + 28, kRate * channels * bytes_per_sample, 4);
    put_le(h + 32, channels * bytes_per_sample, 2);
    put_le(h + 34, bytes_per_sample * 8, 2);
    memcpy(h + 36, "data", 4);
    put_le(h + 40, data, 4);
}

static void finish_out_wav(void) {
    pthread_mutex_lock(&out_wav.lock);
    if (out_wav.file && !out_wav.finished) {
        uint8_t h[44];
        wav_header(h, out_wav.frames, 2, 4);
        fflush(out_wav.file);
        if (pwrite(fileno(out_wav.file), h, sizeof h, 0) != (ssize_t)sizeof h) record('d', now_ns(), 44);
        fclose(out_wav.file);
        out_wav.file = NULL;
    }
    out_wav.finished = 1;
    pthread_mutex_unlock(&out_wav.lock);
}

__attribute__((destructor)) static void close_out_wav(void) { finish_out_wav(); }

static void keep_output(const struct _snd_pcm *p, const int32_t *x, snd_pcm_uframes_t n) {
    const char *path = getenv("KO_OUT_WAV");
    if (!path || p != atomic_load(&instrument_playback) || p->hw.channels != 2) return;
    pthread_mutex_lock(&out_wav.lock);
    if (!out_wav.file && !out_wav.finished) {
        static FILE *(*real)(const char *, const char *);
        if (!real) real = dlsym(RTLD_NEXT, "fopen");
        out_wav.file = real(path, "wb");
        uint8_t h[44];
        wav_header(h, 0, 2, 4);
        if (out_wav.file) {
            setvbuf(out_wav.file, NULL, _IOFBF, 1 << 20);
            fwrite(h, 1, sizeof h, out_wav.file);
        }
    }
    snd_pcm_uframes_t kept = n;
    int reached_end = 0;
    if (vclock_ended()) {
        const int64_t end = vclock_end_at();
        for (kept = 0; kept < n; kept++)
            if (p->started + (int64_t)((double)(p->appl + (long long)kept) / card_rate() * 1e9) >= end) { reached_end = 1; break; }
    }
    if (out_wav.file && kept > 0 && fwrite(x, 8, kept, out_wav.file) == kept) out_wav.frames += (long long)kept;
    pthread_mutex_unlock(&out_wav.lock);
    if (reached_end) {
        finish_out_wav();
        vclock_finish();
    }
}

static struct {
    float *samples;
    long long frames;
} input_audio;

static uint32_t get_le(const uint8_t *at, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++) v |= (uint32_t)at[i] << (8 * i);
    return v;
}

static float wav_sample(const uint8_t *at, unsigned format, unsigned width) {
    if (format == 3 && width == 4) { float f; memcpy(&f, at, 4); return f; }
    const uint32_t raw = get_le(at, (int)width) << (32 - 8 * width);
    return (float)((double)(int32_t)raw / 2147483648.0);
}

static long long append_wav(const char *path, float **samples, long long have) {
    static FILE *(*real)(const char *, const char *);
    if (!real) real = dlsym(RTLD_NEXT, "fopen");
    FILE *f = real(path, "rb");
    if (!f) { fprintf(stderr, "[ko] input %s: %s\n", path, strerror(errno)); return have; }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *bytes = malloc((size_t)size);
    const int read_whole = bytes && fread(bytes, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    unsigned format = 0, channels = 0, rate = 0, width = 0;
    const uint8_t *data = NULL;
    size_t data_size = 0;
    for (long at = 12; read_whole && at + 8 <= size;) {
        const uint32_t chunk = get_le(bytes + at + 4, 4);
        if (memcmp(bytes + at, "fmt ", 4) == 0 && chunk >= 16) {
            format = get_le(bytes + at + 8, 2);
            channels = get_le(bytes + at + 10, 2);
            rate = get_le(bytes + at + 12, 4);
            width = get_le(bytes + at + 22, 2) / 8;
            if (format == 0xFFFE && chunk >= 40) format = get_le(bytes + at + 32, 2);
        } else if (memcmp(bytes + at, "data", 4) == 0) {
            data = bytes + at + 8;
            data_size = (size_t)(size - at - 8) < chunk ? (size_t)(size - at - 8) : chunk;
        }
        at += 8 + (long)chunk + (chunk & 1);
    }
    if (!data || rate != kRate || !channels || width < 2 || width > 4 || (format != 1 && format != 3)) {
        fprintf(stderr, "[ko] input %s skipped: wants 48 kHz PCM or float WAV\n", path);
        free(bytes);
        return have;
    }
    const long long frames = (long long)(data_size / (channels * width));
    const long long gap = (long long)(env_num("KO_INPUT_GAP_S", 0.5) * kRate);
    const float gain = (float)env_num("KO_INPUT_GAIN", 0.25);
    float *grown = realloc(*samples, (size_t)(have + frames + gap) * sizeof(float));
    if (!grown) { free(bytes); return have; }
    for (long long i = 0; i < frames; i++) {
        float sum = 0.0f;
        for (unsigned c = 0; c < channels; c++) sum += wav_sample(data + (i * channels + c) * width, format, width);
        grown[have + i] = sum / (float)channels * gain;
    }
    memset(grown + have + frames, 0, (size_t)gap * sizeof(float));
    *samples = grown;
    free(bytes);
    return have + frames + gap;
}

static float jam_bass(double t) {
    const double bar = fmod(t, 2.0);
    return (float)(2.0e8 / 2147483648.0 * exp(-3.0 * fmod(t, 0.5)) * sin(2.0 * M_PI * (55.0 + 13.75 * floor(bar * 2.0)) * t));
}

static long long append_bass(double seconds, float **samples, long long have) {
    const long long frames = (long long)(seconds * kRate);
    float *grown = realloc(*samples, (size_t)(have + frames) * sizeof(float));
    if (!grown) return have;
    for (long long i = 0; i < frames; i++) grown[have + i] = jam_bass((double)i / kRate);
    *samples = grown;
    return have + frames;
}

static void load_input_audio(void) {
    const char *list = getenv("KO_INPUT_WAV");
    if (!list) return;
    char paths[4096];
    snprintf(paths, sizeof paths, "%s", list);
    float *samples = NULL;
    long long frames = 0;
    char *rest = paths;
    for (char *path; (path = strsep(&rest, ":"));) {
        if (strncmp(path, "bass=", 5) == 0) frames = append_bass(atof(path + 5), &samples, frames);
        else if (*path) frames = append_wav(path, &samples, frames);
    }
    input_audio.samples = samples;
    input_audio.frames = frames;
    fprintf(stderr, "[ko] input audio: %lld frames from %s\n", frames, list);
}

static int32_t input_at(long long frame) {
    const double scaled = (double)input_audio.samples[frame % input_audio.frames] * 2147483647.0;
    return (int32_t)(scaled > 2147483647.0 ? 2147483647.0 : scaled < -2147483648.0 ? -2147483648.0 : scaled);
}

static long long hw_frames(const struct _snd_pcm *p) {
    if (!p->running) return 0;
    const double f = (double)(now_ns() - p->started) * 1e-9 * card_rate();
    return (long long)(f / kUsbFrames) * kUsbFrames;
}

static long avail(struct _snd_pcm *p) {
    RT_QUIET;
    static int pulls = -1;
    if (pulls < 0) pulls = getenv("KO_CARD_PULL") != NULL;
    if (pulls && !p->gone && card_is_off()) p->gone = 1;
    if (p->gone) return -ENODEV;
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
    RT_QUIET;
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
        if (vclock_on()) sleep_until_room(p, want, kVclockForever);
        else nap_ns((int64_t)((double)(want - a) / kRate * 1e9 * 0.5) + 50000);
    }
}

int snd_pcm_wait(snd_pcm_t *p, int timeout_ms) {
    RT_QUIET;
    const long want = p->avail_min > 0 ? p->avail_min : 1;
    const int64_t until = timeout_ms < 0 ? kVclockForever : now_ns() + (int64_t)timeout_ms * 1000000LL;
    for (;;) {
        const long a = avail(p);
        if (a < 0) return (int)a;
        if (a >= want) return 1;
        if (timeout_ms >= 0 && now_ns() >= until) return 0;
        if (vclock_on()) sleep_until_room(p, want, until);
        else nap_ns((int64_t)((double)(want - a) / kRate * 1e9 * 0.5) + 50000);
    }
}

static snd_pcm_sframes_t entered_realtime(snd_pcm_sframes_t frames) {
    vclock_rt_block_start();
    return frames;
}

static void read_input_audio_once(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, load_input_audio);
}

snd_pcm_sframes_t snd_pcm_readi(snd_pcm_t *p, void *data, snd_pcm_uframes_t n) {
    RT_QUIET;
    profile_this_thread();
    read_input_audio_once();
    keyboard_lives();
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
    const int jam = jam_mode();
    for (snd_pcm_uframes_t i = 0; i < n; i++) {
        const int64_t at = p->started + (int64_t)((double)(p->appl + (long long)i) / card_rate() * 1e9);
        x[2 * i] = 0;
        x[2 * i + 1] = 0;
        if (jam) {
            const double t = (double)(p->base + p->appl + (long long)i) / kRate;
            const double bar = fmod(t, 2.0);
            if (atomic_load(&bass_on))
                x[2 * i] = input_audio.frames ? input_at(p->base + p->appl + (long long)i)
                                              : (int32_t)(2.0e8 * exp(-3.0 * fmod(t, 0.5)) * sin(2.0 * M_PI * (55.0 + 13.75 * floor(bar * 2.0)) * t));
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
    return entered_realtime((snd_pcm_sframes_t)n);
}

snd_pcm_sframes_t snd_pcm_writei(snd_pcm_t *p, const void *data, snd_pcm_uframes_t n) {
    vclock_rt_block_end();
    const long a = p->running ? wait_for(p, (long)n) : avail(p);
    if (a < 0) return a;
    const int32_t *x = data;
    if (!p->running) start_together(p, now_ns());
    static int output_began;
    if (!output_began && p == atomic_load(&instrument_playback)) {
        output_began = 1;
        record('W', p->started + (int64_t)((double)p->appl / card_rate() * 1e9), 0);
    }
    keep_output(p, x, n);
    const int jam = jam_mode();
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

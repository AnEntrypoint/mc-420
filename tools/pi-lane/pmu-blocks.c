#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef PERF_RECORD_MISC_SWITCH_OUT_PREEMPT
#define PERF_RECORD_MISC_SWITCH_OUT_PREEMPT (1 << 14)
#endif

enum { kCounters = 3, kRingPages = 128, kMaxTasks = 256 };
enum { kCycles, kInstructions, kL2Refills };
static const char* const kCounterNames[kCounters] = {"cycles", "instructions", "l2_refills"};
static const uint64_t kArmL2DataRefill = 0x17;

struct series { uint32_t* v; size_t n, cap; };
struct options { int pid, tid, rate, block, json, core, windowOnly; double seconds, windowMs, reportEvery; };
struct task { int tid, policy, priority, pinnedCore; unsigned long long cpu; char comm[32]; };
struct counters { int fd[kCounters + 1], slot[kCounters], members; };

static struct series perBlock[kCounters];
static size_t voluntary, preempted, lost, samples;

static void push(struct series* s, uint64_t x) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 65536;
        s->v = realloc(s->v, s->cap * sizeof *s->v);
        if (!s->v) { fprintf(stderr, "pmu-blocks: out of memory\n"); exit(3); }
    }
    s->v[s->n++] = x > UINT32_MAX ? UINT32_MAX : (uint32_t)x;
}

static double monotonic(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void napUntil(double t) {
    struct timespec until = {(time_t)t, (long)((t - (double)(time_t)t) * 1e9)};
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, NULL);
}

static int readTask(int pid, int tid, struct task* t) {
    char path[96], text[1024];
    snprintf(path, sizeof path, "/proc/%d/task/%d/stat", pid, tid);
    FILE* f = fopen(path, "r");
    if (!f) return -1;
    const size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    char* open = strchr(text, '(');
    char* close = strrchr(text, ')');
    if (!open || !close) return -1;
    t->tid = tid;
    snprintf(t->comm, sizeof t->comm, "%.*s", (int)(close - open - 1), open + 1);
    unsigned long long utime = 0, stime = 0;
    int field = 3;
    for (char* token = strtok(close + 2, " "); token; token = strtok(NULL, " "), field++) {
        if (field == 14) utime = strtoull(token, NULL, 10);
        else if (field == 15) stime = strtoull(token, NULL, 10);
        else if (field == 40) t->priority = atoi(token);
        else if (field == 41) t->policy = atoi(token);
    }
    t->cpu = utime + stime;
    t->pinnedCore = -1;
    snprintf(path, sizeof path, "/proc/%d/task/%d/status", pid, tid);
    f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    static const char kAllowed[] = "Cpus_allowed_list:";
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, kAllowed, sizeof kAllowed - 1) != 0) continue;
        const char* list = line + sizeof kAllowed - 1;
        while (*list == ' ' || *list == '\t') list++;
        char* end;
        const long core = strtol(list, &end, 10);
        if (end != list && (*end == '\n' || *end == 0)) t->pinnedCore = (int)core;
        break;
    }
    fclose(f);
    return 0;
}

static int listTasks(int pid, struct task* tasks) {
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/task", pid);
    DIR* d = opendir(path);
    if (!d) return 0;
    int count = 0;
    struct dirent* e;
    while ((e = readdir(d)) && count < kMaxTasks)
        if (e->d_name[0] != '.' && readTask(pid, atoi(e->d_name), &tasks[count]) == 0) count++;
    closedir(d);
    return count;
}

static int isRealtime(int policy) { return policy == 1 || policy == 2; }

static int prefer(const struct task* candidate, unsigned long long candidateCpu, const struct task* best, unsigned long long bestCpu, int core) {
    if (isRealtime(candidate->policy) != isRealtime(best->policy)) return isRealtime(candidate->policy);
    const int candidateOnCore = core >= 0 && candidate->pinnedCore == core, bestOnCore = core >= 0 && best->pinnedCore == core;
    if (candidateOnCore != bestOnCore) return candidateOnCore;
    if (candidate->priority != best->priority) return candidate->priority > best->priority;
    return candidateCpu > bestCpu;
}

static int audioThreadOf(int pid, int core, struct task* chosen) {
    static struct task before[kMaxTasks], after[kMaxTasks];
    const int n = listTasks(pid, before);
    sleep(1);
    const int m = listTasks(pid, after);
    int best = -1;
    unsigned long long bestCpu = 0;
    for (int i = 0; i < m; i++) {
        unsigned long long used = after[i].cpu;
        for (int j = 0; j < n; j++) if (before[j].tid == after[i].tid) used = after[i].cpu - before[j].cpu;
        if (best >= 0 && !prefer(&after[i], used, &after[best], bestCpu, core)) continue;
        best = i;
        bestCpu = used;
    }
    if (best < 0) return -1;
    *chosen = after[best];
    return 0;
}

static int openEvent(uint32_t type, uint64_t config, int tid, int group, int leaderSamplesSwitches) {
    struct perf_event_attr a;
    memset(&a, 0, sizeof a);
    a.size = sizeof a;
    a.type = type;
    a.config = config;
    a.exclude_hv = 1;
    if (group < 0) {
        a.disabled = 1;
        a.read_format = PERF_FORMAT_GROUP;
    }
    if (leaderSamplesSwitches) {
        a.sample_period = 1;
        a.sample_type = PERF_SAMPLE_TIME | PERF_SAMPLE_READ;
        a.context_switch = 1;
        a.sample_id_all = 1;
    }
    return (int)syscall(SYS_perf_event_open, &a, tid, -1, group, 0);
}

static void openMembers(struct counters* c, int tid) {
    const uint32_t types[kCounters] = {PERF_TYPE_HARDWARE, PERF_TYPE_HARDWARE, PERF_TYPE_RAW};
    const uint64_t configs[kCounters] = {PERF_COUNT_HW_CPU_CYCLES, PERF_COUNT_HW_INSTRUCTIONS, kArmL2DataRefill};
    for (int k = 0; k < kCounters; k++) {
        c->slot[k] = -1;
        if (c->fd[0] < 0) continue;
        const int fd = openEvent(types[k], configs[k], tid, c->fd[0], 0);
        if (fd < 0) continue;
        c->fd[++c->members] = fd;
        c->slot[k] = c->members;
    }
}

static int openSwitchGroup(struct counters* c, int tid) {
    memset(c, 0, sizeof *c);
    c->fd[0] = openEvent(PERF_TYPE_SOFTWARE, PERF_COUNT_SW_CONTEXT_SWITCHES, tid, -1, 1);
    openMembers(c, tid);
    return c->fd[0] >= 0 && c->slot[kCycles] >= 0 ? 0 : -1;
}

static int openWindowGroup(struct counters* c, int tid) {
    memset(c, 0, sizeof *c);
    c->fd[0] = openEvent(PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES, tid, -1, 0);
    if (c->fd[0] < 0) return -1;
    c->slot[kCycles] = 0;
    const int fd = openEvent(PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS, tid, c->fd[0], 0);
    if (fd >= 0) { c->fd[++c->members] = fd; c->slot[kInstructions] = c->members; } else c->slot[kInstructions] = -1;
    const int l2 = openEvent(PERF_TYPE_RAW, kArmL2DataRefill, tid, c->fd[0], 0);
    if (l2 >= 0) { c->fd[++c->members] = l2; c->slot[kL2Refills] = c->members; } else c->slot[kL2Refills] = -1;
    return 0;
}

static void closeGroup(struct counters* c) {
    for (int i = 0; i <= c->members; i++) if (c->fd[i] > 0) close(c->fd[i]);
}

static void copyOut(const uint8_t* ring, uint64_t size, uint64_t from, void* to, size_t n) {
    const uint64_t at = from % size, first = n < size - at ? n : size - at;
    memcpy(to, ring + at, first);
    if (first < n) memcpy((uint8_t*)to + first, ring, n - first);
}

struct switchState { uint64_t at[kCounters + 1], start[kCounters + 1]; int haveSample, haveStart; };

static void closeInterval(struct switchState* s, const struct counters* c) {
    if (s->haveStart)
        for (int k = 0; k < kCounters; k++)
            if (c->slot[k] >= 0) push(&perBlock[k], s->at[c->slot[k]] - s->start[c->slot[k]]);
    memcpy(s->start, s->at, sizeof s->start);
    s->haveStart = 1;
}

static void drain(struct perf_event_mmap_page* meta, const uint8_t* ring, uint64_t size, struct switchState* s, const struct counters* c, int* sawSwitchRecords) {
    const uint64_t head = __atomic_load_n(&meta->data_head, __ATOMIC_ACQUIRE);
    uint64_t tail = meta->data_tail;
    static uint8_t record[4096];
    while (tail < head) {
        struct perf_event_header h;
        copyOut(ring, size, tail, &h, sizeof h);
        if (h.size < sizeof h || h.size > sizeof record) break;
        copyOut(ring, size, tail, record, h.size);
        tail += h.size;
        if (h.type == PERF_RECORD_SAMPLE) {
            const uint64_t* body = (const uint64_t*)(record + sizeof h);
            const uint64_t nr = body[1];
            for (uint64_t i = 0; i < nr && i <= (uint64_t)kCounters; i++) s->at[i] = body[2 + i];
            s->haveSample = 1;
            samples++;
            if (!*sawSwitchRecords && samples > 64) closeInterval(s, c), voluntary++;
        } else if (h.type == PERF_RECORD_SWITCH && (h.misc & PERF_RECORD_MISC_SWITCH_OUT)) {
            *sawSwitchRecords = 1;
            if (!s->haveSample) continue;
            if (h.misc & PERF_RECORD_MISC_SWITCH_OUT_PREEMPT) { preempted++; continue; }
            voluntary++;
            closeInterval(s, c);
        } else if (h.type == PERF_RECORD_LOST) {
            lost += ((const uint64_t*)(record + sizeof h))[1];
            s->haveStart = 0;
        }
    }
    __atomic_store_n(&meta->data_tail, tail, __ATOMIC_RELEASE);
}

static int byValue(const void* a, const void* b) {
    const uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return x < y ? -1 : x > y;
}

static void mergeEvery(struct series* s, size_t k) {
    if (k < 2) return;
    size_t out = 0;
    for (size_t i = 0; i + k <= s->n; i += k) {
        uint64_t sum = 0;
        for (size_t j = 0; j < k; j++) sum += s->v[i + j];
        s->v[out++] = sum > UINT32_MAX ? UINT32_MAX : (uint32_t)sum;
    }
    s->n = out;
}

static void printQuantiles(const char* name, struct series* s, int known) {
    printf(",\"%s\":", name);
    if (!known || !s->n) { printf("null"); return; }
    double sum = 0;
    for (size_t i = 0; i < s->n; i++) sum += s->v[i];
    qsort(s->v, s->n, sizeof *s->v, byValue);
    printf("{\"p50\":%u,\"p99\":%u,\"max\":%u,\"mean\":%.0f}", s->v[s->n / 2], s->v[s->n * 99 / 100], s->v[s->n - 1], sum / (double)s->n);
}

static double mean(const struct series* s) {
    double sum = 0;
    for (size_t i = 0; i < s->n; i++) sum += s->v[i];
    return s->n ? sum / (double)s->n : 0.0;
}

static void report(const struct options* o, const struct task* t, const char* mode, const struct counters* c, double span, size_t intervalsPerBlock) {
    const double expected = (double)o->rate / o->block;
    printf("{\"mode\":\"%s\",\"tid\":%d,\"comm\":\"%s\",\"policy\":%d,\"rt_priority\":%d,\"pinned_core\":%d,\"seconds\":%.1f,\"rate\":%d,\"block\":%d", mode, t->tid, t->comm, t->policy, t->priority, t->pinnedCore, span, o->rate, o->block);
    const int windows = strcmp(mode, "window") == 0;
    printf(",\"per\":\"%s\",\"values\":%zu,\"expected_blocks_per_s\":%.1f", windows ? "block_mean_of_window" : "block", perBlock[kCycles].n, expected);
    if (windows) printf(",\"window_ms\":%.2f", o->windowMs);
    else printf(",\"voluntary_per_s\":%.1f,\"preempted_per_s\":%.1f,\"intervals_per_block\":%zu,\"lost\":%zu", voluntary / span, preempted / span, intervalsPerBlock, lost);
    const double cycles = mean(&perBlock[kCycles]), instructions = mean(&perBlock[kInstructions]);
    if (c->slot[kInstructions] >= 0 && cycles > 0) printf(",\"ipc\":%.3f", instructions / cycles);
    else printf(",\"ipc\":null");
    const double blocksPerSecond = windows ? expected : (double)perBlock[kCycles].n / span;
    printf(",\"blocks_per_s\":%.1f", blocksPerSecond);
    if (c->slot[kCycles] >= 0 && cycles > 0) printf(",\"cycles_per_s\":%.0f", cycles * blocksPerSecond);
    else printf(",\"cycles_per_s\":null");
    for (int k = 0; k < kCounters; k++) printQuantiles(kCounterNames[k], &perBlock[k], c->slot[k] >= 0);
    printf("}\n");
}

static int parse(int argc, char** argv, struct options* o) {
    *o = (struct options){.rate = 48000, .block = 64, .core = -1, .seconds = 60, .windowMs = 10, .reportEvery = 10};
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (sscanf(a, "--pid=%d", &o->pid) == 1 || sscanf(a, "--tid=%d", &o->tid) == 1 || sscanf(a, "--rate=%d", &o->rate) == 1 ||
            sscanf(a, "--block=%d", &o->block) == 1 || sscanf(a, "--core=%d", &o->core) == 1 || sscanf(a, "--seconds=%lf", &o->seconds) == 1 ||
            sscanf(a, "--window-ms=%lf", &o->windowMs) == 1 || sscanf(a, "--report-every=%lf", &o->reportEvery) == 1)
            continue;
        if (strcmp(a, "--json") == 0) { o->json = 1; continue; }
        if (strcmp(a, "--windows") == 0) { o->windowOnly = 1; continue; }
        return -1;
    }
    return (o->pid > 0 || o->tid > 0) && o->rate > 0 && o->block > 0 && o->seconds > 0 && o->windowMs > 0 ? 0 : -1;
}

static void unmeasured(const char* why) {
    printf("{\"mode\":\"none\",\"error\":\"%s\",\"errno\":%d}\n", why, errno);
}

static size_t intervalsPerBlockFor(const struct options* o, double span) {
    const double ratio = (voluntary / span) / ((double)o->rate / o->block);
    return ratio < 1.5 ? 1 : (size_t)(ratio + 0.5);
}

static int runSwitchMode(const struct options* o, const struct task* t, struct counters* c) {
    const long page = sysconf(_SC_PAGESIZE);
    const size_t length = (size_t)(1 + kRingPages) * (size_t)page;
    void* base = mmap(NULL, length, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd[0], 0);
    if (base == MAP_FAILED) return -1;
    struct perf_event_mmap_page* meta = base;
    const uint8_t* ring = (const uint8_t*)base + page;
    const uint64_t size = (uint64_t)kRingPages * (uint64_t)page;
    struct switchState state = {0};
    int sawSwitchRecords = 0;
    ioctl(c->fd[0], PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
    const double start = monotonic();
    double nextReport = start + o->reportEvery;
    size_t reportedBlocks = 0;
    for (double now = start; now - start < o->seconds; now = monotonic()) {
        napUntil(now + 0.02);
        drain(meta, ring, size, &state, c, &sawSwitchRecords);
        if (!o->json || monotonic() < nextReport) continue;
        nextReport += o->reportEvery;
        const size_t blocks = perBlock[kCycles].n - reportedBlocks;
        uint64_t sum = 0;
        for (size_t i = reportedBlocks; i < perBlock[kCycles].n; i++) sum += perBlock[kCycles].v[i];
        printf("{\"t\":%.1f,\"intervals\":%zu,\"cycles_mean\":%.0f,\"lost\":%zu}\n", monotonic() - start, blocks, blocks ? (double)sum / blocks : 0.0, lost);
        fflush(stdout);
        reportedBlocks = perBlock[kCycles].n;
    }
    ioctl(c->fd[0], PERF_EVENT_IOC_DISABLE, PERF_IOC_FLAG_GROUP);
    drain(meta, ring, size, &state, c, &sawSwitchRecords);
    const double span = monotonic() - start;
    const size_t k = intervalsPerBlockFor(o, span);
    for (int i = 0; i < kCounters; i++) mergeEvery(&perBlock[i], k);
    report(o, t, sawSwitchRecords ? "switch" : "sample", c, span, k);
    munmap(base, length);
    return 0;
}

static int readGroup(int fd, uint64_t* values, int members) {
    uint64_t buffer[kCounters + 2];
    if (read(fd, buffer, sizeof buffer) < (ssize_t)(sizeof(uint64_t) * (size_t)(members + 2))) return -1;
    for (int i = 0; i <= members; i++) values[i] = buffer[1 + i];
    return 0;
}

static int runWindowMode(const struct options* o, const struct task* t, struct counters* c) {
    uint64_t before[kCounters + 1], after[kCounters + 1];
    ioctl(c->fd[0], PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
    if (readGroup(c->fd[0], before, c->members)) return -1;
    const double start = monotonic(), blocksPerWindow = o->windowMs / 1000.0 * o->rate / o->block;
    double at = start;
    while (at - start < o->seconds) {
        at += o->windowMs / 1000.0;
        napUntil(at);
        if (readGroup(c->fd[0], after, c->members)) return -1;
        for (int k = 0; k < kCounters; k++)
            if (c->slot[k] >= 0) push(&perBlock[k], (uint64_t)((double)(after[c->slot[k]] - before[c->slot[k]]) / blocksPerWindow + 0.5));
        memcpy(before, after, sizeof before);
    }
    report(o, t, "window", c, monotonic() - start, 1);
    return 0;
}

int main(int argc, char** argv) {
    struct options o;
    if (parse(argc, argv, &o)) {
        fprintf(stderr, "usage: pmu-blocks --pid=<aloop pid> [--core=<core the thread is pinned to>]|--tid=<thread> [--seconds=60] [--rate=48000] [--block=64] [--window-ms=10] [--windows] [--report-every=10] [--json]\n");
        return 2;
    }
    struct task t = {0};
    if (o.tid > 0) {
        if (readTask(o.pid > 0 ? o.pid : o.tid, o.tid, &t)) { unmeasured("no such thread"); return 4; }
    } else if (audioThreadOf(o.pid, o.core, &t)) {
        unmeasured("no threads in that process");
        return 4;
    }
    struct counters c;
    if (!o.windowOnly && openSwitchGroup(&c, t.tid) == 0 && runSwitchMode(&o, &t, &c) == 0) return 0;
    if (!o.windowOnly) closeGroup(&c);
    if (openWindowGroup(&c, t.tid) == 0 && runWindowMode(&o, &t, &c) == 0) return 0;
    unmeasured("perf_event_open refused the cycle counter");
    return 4;
}

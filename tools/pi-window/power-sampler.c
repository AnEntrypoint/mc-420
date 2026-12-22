#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define PROPERTY_IOCTL _IOWR(100, 0, char*)
#define TAG_GET_VOLTAGE 0x00030003u
#define TAG_GET_TEMPERATURE 0x00030006u
#define TAG_GET_THROTTLED 0x00030046u
#define TAG_GET_CLOCK_MEASURED 0x00030047u
#define ARM_CLOCK 3u
#define CORE_VOLTAGE 1u
#define MAX_TASKS 512
#define MAX_CPUS 8

struct task { int tid, inAloop, seen; char name[20]; unsigned long long runNs, firstRunNs, switches, firstSwitches; double worstPct; };
struct system { unsigned long long busy[MAX_CPUS], total[MAX_CPUS], interrupts, switches; int cpus; };

static struct task tasks[MAX_TASKS];
static int taskCount;

static uint32_t property(int fd, uint32_t tag, uint32_t id) {
    uint32_t message[8] __attribute__((aligned(16))) = {sizeof message, 0, tag, 8, 0, id, 0, 0};
    if (fd < 0 || ioctl(fd, PROPERTY_IOCTL, message) < 0 || message[1] != 0x80000000u) return 0;
    return tag == TAG_GET_THROTTLED ? message[5] : message[6];
}

static int readFile(const char* path, char* out, int cap) {
    const int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int used = 0, n;
    while (used < cap - 1 && (n = (int)read(fd, out + used, (size_t)(cap - 1 - used))) > 0) used += n;
    close(fd);
    out[used] = 0;
    return used;
}

static void readSystem(struct system* s) {
    static char text[65536];
    memset(s, 0, sizeof *s);
    if (readFile("/proc/stat", text, sizeof text) < 0) return;
    for (char* line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        int cpu;
        unsigned long long f[8];
        if (sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu", &cpu, f, f + 1, f + 2, f + 3, f + 4, f + 5, f + 6, f + 7) == 9 && cpu < MAX_CPUS) {
            for (int i = 0; i < 8; i++) s->total[cpu] += f[i];
            s->busy[cpu] = s->total[cpu] - f[3] - f[4];
            if (cpu >= s->cpus) s->cpus = cpu + 1;
        }
        sscanf(line, "intr %llu", &s->interrupts);
        sscanf(line, "ctxt %llu", &s->switches);
    }
}

static struct task* taskFor(int tid) {
    for (int i = 0; i < taskCount; i++) if (tasks[i].tid == tid) return &tasks[i];
    if (taskCount == MAX_TASKS) return NULL;
    struct task* t = &tasks[taskCount++];
    t->tid = tid;
    return t;
}

static void readTask(int pid, int tid, int inAloop, int withSwitches, double seconds, int settled) {
    char path[96], text[4096];
    snprintf(path, sizeof path, "/proc/%d/task/%d/schedstat", pid, tid);
    unsigned long long run;
    if (readFile(path, text, sizeof text) <= 0 || sscanf(text, "%llu", &run) != 1) return;
    struct task* t = taskFor(tid);
    if (!t) return;
    if (t->seen) {
        const double pct = (double)(run - t->runNs) / (seconds * 1e7);
        if (settled && pct > t->worstPct) t->worstPct = pct;
    }
    t->runNs = run;
    if (withSwitches || !t->seen) {
        snprintf(path, sizeof path, "/proc/%d/task/%d/status", pid, tid);
        if (readFile(path, text, sizeof text) > 0) {
            unsigned long long voluntary = 0, involuntary = 0;
            const char* v = strstr(text, "\nvoluntary_ctxt_switches:");
            const char* n = strstr(text, "\nnonvoluntary_ctxt_switches:");
            if (v) sscanf(v, "\nvoluntary_ctxt_switches: %llu", &voluntary);
            if (n) sscanf(n, "\nnonvoluntary_ctxt_switches: %llu", &involuntary);
            t->switches = voluntary + involuntary;
            sscanf(text, "Name: %19[^\n]", t->name);
        }
    }
    if (!t->seen) { t->seen = 1; t->inAloop = inAloop; t->firstRunNs = run; t->firstSwitches = t->switches; }
}

static void readTasks(int pid, int inAloop, int withSwitches, double seconds, int settled) {
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/task", pid);
    DIR* d = opendir(path);
    if (!d) return;
    struct dirent* e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') readTask(pid, atoi(e->d_name), inAloop, withSwitches, seconds, settled);
    closedir(d);
}

static int aloopPid(void) {
    DIR* d = opendir("/proc");
    struct dirent* e;
    int found = -1;
    while (d && (e = readdir(d))) {
        char path[300], name[64];
        const int pid = atoi(e->d_name);
        if (pid <= 0) continue;
        snprintf(path, sizeof path, "/proc/%d/comm", pid);
        if (readFile(path, name, sizeof name) > 0 && strcmp(name, "aloop\n") == 0) found = pid;
    }
    if (d) closedir(d);
    return found;
}

static void readEveryTask(int aloop, double seconds) {
    DIR* d = opendir("/proc");
    struct dirent* e;
    while (d && (e = readdir(d))) {
        const int pid = atoi(e->d_name);
        if (pid > 0) readTasks(pid, pid == aloop, 1, seconds, 0);
    }
    if (d) closedir(d);
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int bySwitches(const void* a, const void* b) {
    const struct task *x = a, *y = b;
    const unsigned long long p = x->switches - x->firstSwitches, q = y->switches - y->firstSwitches;
    return p < q ? 1 : p > q ? -1 : 0;
}

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? atoi(argv[1]) : 60, every = argc > 2 ? atoi(argv[2]) : 10;
    const int firmware = open("/dev/vcio", 0), aloop = aloopPid();
    struct system first, line, current;
    readEveryTask(aloop, 1.0);
    readSystem(&first);
    line = first;
    const double start = now();
    double lineAt = start, tick = start;
    for (int s = 1; s <= seconds; s++) {
        struct timespec until = {(time_t)(start + s), (long)((start + s - (double)(time_t)(start + s)) * 1e9)};
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, NULL);
        const double at = now();
        readTasks(aloop, 1, 0, at - tick, s > 3);
        tick = at;
        if (s % every) continue;
        readSystem(&current);
        printf("t=%d temp=%.1f mV=%u MHz=%u throttled=0x%x int/s=%.0f cs/s=%.0f busy=", s, property(firmware, TAG_GET_TEMPERATURE, 0) / 1000.0,
               property(firmware, TAG_GET_VOLTAGE, CORE_VOLTAGE) / 1000u, property(firmware, TAG_GET_CLOCK_MEASURED, ARM_CLOCK) / 1000000u,
               property(firmware, TAG_GET_THROTTLED, 0), (double)(current.interrupts - line.interrupts) / (at - lineAt),
               (double)(current.switches - line.switches) / (at - lineAt));
        for (int c = 0; c < current.cpus; c++) {
            const double total = (double)(current.total[c] - line.total[c]);
            printf("%s%.1f", c ? "/" : "", total > 0 ? 100.0 * (double)(current.busy[c] - line.busy[c]) / total : 0.0);
        }
        printf("\n");
        fflush(stdout);
        line = current;
        lineAt = at;
    }
    readSystem(&current);
    readEveryTask(aloop, now() - tick);
    const double span = now() - start;
    printf("TOTAL seconds=%.1f int/s=%.0f cs/s=%.0f\n", span, (double)(current.interrupts - first.interrupts) / span, (double)(current.switches - first.switches) / span);
    qsort(tasks, (size_t)taskCount, sizeof tasks[0], bySwitches);
    for (int i = 0; i < taskCount; i++) {
        const struct task* t = &tasks[i];
        const double rate = (double)(t->switches - t->firstSwitches) / span, mean = (double)(t->runNs - t->firstRunNs) / (span * 1e7);
        if (rate < 5.0 && mean < 0.3 && !(t->inAloop && t->worstPct > 0.5)) continue;
        printf("TASK %-16s tid=%d switches/s=%.0f mean=%.2f%%%s", t->name, t->tid, rate, mean, t->inAloop ? "" : "\n");
        if (t->inAloop) printf(" worst_second=%.2f%%\n", t->worstPct);
    }
    return 0;
}

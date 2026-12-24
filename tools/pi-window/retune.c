#define _GNU_SOURCE
#include <dirent.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void describe(int tid, const char* comm) {
    struct sched_param p;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getparam(tid, &p) != 0 || sched_getaffinity(tid, sizeof set, &set) != 0) return;
    char cpus[64] = "";
    for (int c = 0; c < 8; c++)
        if (CPU_ISSET(c, &set)) snprintf(cpus + strlen(cpus), sizeof cpus - strlen(cpus), "%d", c);
    printf("tid=%d comm=%s policy=%d prio=%d cpus=%s\n", tid, comm, sched_getscheduler(tid), p.sched_priority, cpus);
}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 5) {
        fprintf(stderr, "usage: retune <pid> [from-priority to-priority core|-1]\n");
        return 2;
    }
    char path[64];
    snprintf(path, sizeof path, "/proc/%s/task", argv[1]);
    DIR* d = opendir(path);
    if (!d) return 1;
    struct dirent* e;
    int changed = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        const int tid = atoi(e->d_name);
        char commPath[128], comm[32] = "";
        snprintf(commPath, sizeof commPath, "%s/%d/comm", path, tid);
        FILE* f = fopen(commPath, "r");
        if (f) {
            if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0;
            fclose(f);
        }
        struct sched_param p;
        if (argc == 5 && sched_getparam(tid, &p) == 0 && p.sched_priority == atoi(argv[2])) {
            struct sched_param to = {.sched_priority = atoi(argv[3])};
            if (sched_setscheduler(tid, to.sched_priority > 0 ? SCHED_FIFO : SCHED_OTHER, &to) != 0) perror("setscheduler");
            const int core = atoi(argv[4]);
            if (core >= 0) {
                cpu_set_t set;
                CPU_ZERO(&set);
                CPU_SET(core, &set);
                if (sched_setaffinity(tid, sizeof set, &set) != 0) perror("setaffinity");
            }
            changed++;
        }
        describe(tid, comm);
    }
    closedir(d);
    printf("changed=%d\n", changed);
    return 0;
}

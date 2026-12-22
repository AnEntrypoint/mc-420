#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

enum { BLOCK_NANOS = 1333333, LIGHT_WORK = 20000, HEAVY_WORK = 80000, HEAVY_EVERY = 100 };

static volatile double sink;
static int blockCore;

static void* blockLoop(void* unused) {
    (void)unused;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(blockCore, &set);
    pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (long block = 0;; block++) {
        next.tv_nsec += BLOCK_NANOS;
        if (next.tv_nsec >= 1000000000) { next.tv_nsec -= 1000000000; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        const int work = block % HEAVY_EVERY == 0 ? HEAVY_WORK : LIGHT_WORK;
        double x = 0;
        for (int i = 0; i < work; i++) x += i * 0.5;
        sink = x;
    }
    return NULL;
}

static void* idleLoop(void* unused) {
    (void)unused;
    for (;;) usleep(100000);
    return NULL;
}

int main(int argc, char** argv) {
    const int seconds = argc > 1 ? atoi(argv[1]) : 30;
    blockCore = argc > 2 ? atoi(argv[2]) : 1;
    pthread_t idle, blocks;
    pthread_create(&idle, NULL, idleLoop, NULL);
    pthread_create(&blocks, NULL, blockLoop, NULL);
    printf("%d\n", getpid());
    fflush(stdout);
    sleep(seconds);
    return 0;
}

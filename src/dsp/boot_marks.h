#ifndef ALOOP_BOOT_MARKS_H
#define ALOOP_BOOT_MARKS_H

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>

namespace aloop {

inline int64_t bootMarkNs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

inline void bootMark(const char* what, int64_t ns = -1) {
    if (ns < 0) ns = bootMarkNs();
    fprintf(stderr, "[boot] %-24s %9.3f s\n", what, (double)ns * 1e-9);
}

inline std::atomic<int64_t>& firstAudioBlockNs() {
    static std::atomic<int64_t> v{0};
    return v;
}

}

#endif

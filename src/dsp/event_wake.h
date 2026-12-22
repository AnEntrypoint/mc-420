#ifndef ALOOP_EVENT_WAKE_H
#define ALOOP_EVENT_WAKE_H

#include <cstdint>
#include <unistd.h>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#define ALOOP_NEVER_WAITS_IN_KERNEL const __rtsan::ScopedDisabler neverWaitsInKernel
#endif
#endif
#ifndef ALOOP_NEVER_WAITS_IN_KERNEL
#define ALOOP_NEVER_WAITS_IN_KERNEL (void)0
#endif

namespace aloop {

inline void wakeEventFd(int eventFd) {
    if (eventFd < 0) return;
    ALOOP_NEVER_WAITS_IN_KERNEL;
    const uint64_t one = 1;
    const ssize_t written = ::write(eventFd, &one, sizeof one);
    (void)written;
}

}

#endif

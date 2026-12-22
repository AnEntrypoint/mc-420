#ifndef ALOOP_RECEIVER_TRANSPORT_H
#define ALOOP_RECEIVER_TRANSPORT_H

#include <atomic>

namespace aloop {

inline std::atomic<bool>& clockReceiversStopped() {
    static std::atomic<bool> stopped{false};
    return stopped;
}

inline void toggleClockReceivers() {
    clockReceiversStopped().store(!clockReceiversStopped().load(std::memory_order_relaxed), std::memory_order_relaxed);
}

}

#endif

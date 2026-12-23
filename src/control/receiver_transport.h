#ifndef ALOOP_RECEIVER_TRANSPORT_H
#define ALOOP_RECEIVER_TRANSPORT_H

#include <atomic>

namespace aloop {

inline std::atomic<bool>& clockReceiversStopped() {
    static std::atomic<bool> stopped{false};
    return stopped;
}

inline std::atomic<int>& clockReceiverCount() {
    static std::atomic<int> count{0};
    return count;
}

inline std::atomic<bool>& koGetsOurClock() {
    static std::atomic<bool> gets{false};
    return gets;
}

inline void toggleClockReceivers() {
    const bool nothingToStop = !clockReceiversStopped().load(std::memory_order_relaxed) && clockReceiverCount().load(std::memory_order_relaxed) == 0;
    if (nothingToStop) return;
    clockReceiversStopped().store(!clockReceiversStopped().load(std::memory_order_relaxed), std::memory_order_relaxed);
}

}

#endif

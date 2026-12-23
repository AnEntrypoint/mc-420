#ifndef ALOOP_RECEIVER_TRANSPORT_H
#define ALOOP_RECEIVER_TRANSPORT_H

#include "clock_follower.h"

#include <atomic>

namespace aloop {

inline std::atomic<ClockFollower::Transport>& wantedTransport() {
    static std::atomic<ClockFollower::Transport> wanted{ClockFollower::Transport::WithTheFirstLoop};
    return wanted;
}

inline std::atomic<ClockFollower::Join>& wantedJoin() {
    static std::atomic<ClockFollower::Join> join{ClockFollower::Join::AtThePressThenOverABeat};
    return join;
}

inline std::atomic<int>& clockReceiverCount() {
    static std::atomic<int> count{0};
    return count;
}

inline std::atomic<bool>& someReceiverPlays() {
    static std::atomic<bool> plays{false};
    return plays;
}

inline std::atomic<bool>& koGetsOurClock() {
    static std::atomic<bool> gets{false};
    return gets;
}

inline bool clockReceiversRun() {
    const ClockFollower::Transport wanted = wantedTransport().load(std::memory_order_relaxed);
    if (clockReceiverCount().load(std::memory_order_relaxed) == 0 || wanted == ClockFollower::Transport::Stopped) return false;
    return wanted == ClockFollower::Transport::OnTheNextBar || someReceiverPlays().load(std::memory_order_relaxed);
}

inline void toggleClockReceivers() {
    const bool stopped = wantedTransport().load(std::memory_order_relaxed) == ClockFollower::Transport::Stopped;
    if (!stopped && clockReceiverCount().load(std::memory_order_relaxed) == 0) return;
    wantedTransport().store(clockReceiversRun() ? ClockFollower::Transport::Stopped : ClockFollower::Transport::OnTheNextBar, std::memory_order_relaxed);
}

}

#endif

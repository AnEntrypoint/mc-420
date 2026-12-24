#ifndef ALOOP_CONTROL_LOOP_H
#define ALOOP_CONTROL_LOOP_H

#include <poll.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace aloop {

class ControlLoop {
public:
    explicit ControlLoop(int64_t tickMicros) : tickMicros_(tickMicros) {
        timer_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (timer_ < 0) return;
        itimerspec every{};
        every.it_interval.tv_sec = (time_t)(tickMicros / 1000000);
        every.it_interval.tv_nsec = (long)(tickMicros % 1000000) * 1000;
        every.it_value = every.it_interval;
        timerfd_settime(timer_, 0, &every, nullptr);
        waits_.push_back(pollfd{timer_, POLLIN, 0});
        handlers_.push_back(nullptr);
    }
    ~ControlLoop() { if (timer_ >= 0) close(timer_); }
    ControlLoop(const ControlLoop&) = delete;
    ControlLoop& operator=(const ControlLoop&) = delete;

    void onTick(std::function<void(uint64_t ticks)> run) { tick_ = std::move(run); }

    void onReadable(int fd, std::function<void()> run) {
        if (fd < 0) return;
        waits_.push_back(pollfd{fd, POLLIN, 0});
        handlers_.push_back(std::move(run));
    }

    void runOnce() {
        const int timeoutMs = timer_ < 0 ? (int)(tickMicros_ / 1000) : -1;
        const int ready = poll(waits_.data(), (nfds_t)waits_.size(), timeoutMs);
        if (ready < 0) return;
        if (timer_ < 0 && ready == 0 && tick_) tick_(1);
        for (size_t i = 0; i < waits_.size(); i++) {
            if (!(waits_[i].revents & (POLLIN | POLLERR | POLLHUP))) continue;
            if (waits_[i].fd == timer_) {
                uint64_t expirations = 0;
                if (read(timer_, &expirations, sizeof expirations) == (ssize_t)sizeof expirations && tick_) tick_(expirations);
                continue;
            }
            handlers_[i]();
        }
    }

    void runWhile(const std::atomic<bool>& keepRunning) {
        while (keepRunning.load(std::memory_order_relaxed)) runOnce();
    }

private:
    int64_t tickMicros_;
    int timer_ = -1;
    std::function<void(uint64_t)> tick_;
    std::vector<pollfd> waits_;
    std::vector<std::function<void()>> handlers_;
};

}

#endif

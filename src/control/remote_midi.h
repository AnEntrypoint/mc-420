#ifndef ALOOP_REMOTE_MIDI_H
#define ALOOP_REMOTE_MIDI_H

#include <sys/eventfd.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace aloop {

class RemoteMidiQueue {
public:
    static constexpr size_t kCapacity = 1024;

    RemoteMidiQueue() : wakeFd_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {
        pending_.reserve(kCapacity);
    }

    ~RemoteMidiQueue() {
        if (wakeFd_ >= 0) close(wakeFd_);
    }

    RemoteMidiQueue(const RemoteMidiQueue&) = delete;
    RemoteMidiQueue& operator=(const RemoteMidiQueue&) = delete;

    bool push(const uint8_t* bytes, size_t count) {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            if (pending_.size() + count > kCapacity) return false;
            pending_.insert(pending_.end(), bytes, bytes + count);
            hasPending_.store(true, std::memory_order_release);
        }
        if (wakeFd_ >= 0) {
            const uint64_t one = 1;
            const ssize_t wrote = write(wakeFd_, &one, sizeof one);
            (void)wrote;
        }
        return true;
    }

    std::vector<uint8_t> drain() {
        std::vector<uint8_t> out;
        drainInto(out);
        return out;
    }

    void drainInto(std::vector<uint8_t>& out) {
        out.clear();
        if (!hasPending_.load(std::memory_order_acquire)) return;
        std::lock_guard<std::mutex> guard(mutex_);
        out.swap(pending_);
        hasPending_.store(false, std::memory_order_relaxed);
    }

    int wakeFd() const { return wakeFd_; }

    void clearWake() {
        if (wakeFd_ < 0) return;
        uint64_t count = 0;
        const ssize_t got = read(wakeFd_, &count, sizeof count);
        (void)got;
    }

private:
    int wakeFd_;
    std::mutex mutex_;
    std::vector<uint8_t> pending_;
    std::atomic<bool> hasPending_{false};
};

inline RemoteMidiQueue& remoteMidiQueue() {
    static RemoteMidiQueue queue;
    return queue;
}

}

#endif

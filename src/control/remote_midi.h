#ifndef ALOOP_REMOTE_MIDI_H
#define ALOOP_REMOTE_MIDI_H

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace aloop {

class RemoteMidiQueue {
public:
    static constexpr size_t kCapacity = 1024;

    bool push(const uint8_t* bytes, size_t count) {
        std::lock_guard<std::mutex> guard(mutex_);
        if (pending_.size() + count > kCapacity) return false;
        pending_.insert(pending_.end(), bytes, bytes + count);
        return true;
    }

    std::vector<uint8_t> drain() {
        std::lock_guard<std::mutex> guard(mutex_);
        std::vector<uint8_t> out;
        out.swap(pending_);
        return out;
    }

private:
    std::mutex mutex_;
    std::vector<uint8_t> pending_;
};

inline RemoteMidiQueue& remoteMidiQueue() {
    static RemoteMidiQueue queue;
    return queue;
}

}

#endif

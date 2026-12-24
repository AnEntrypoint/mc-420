#ifndef ALOOP_RELAXED_CELL_H
#define ALOOP_RELAXED_CELL_H

#include <atomic>

namespace aloop {

template <typename T>
class RelaxedCell {
    static_assert(std::atomic<T>::is_always_lock_free, "a dial shared with the audio thread never takes a lock");

public:
    RelaxedCell() = default;
    explicit RelaxedCell(T v) : m_value(v) {}
    RelaxedCell(const RelaxedCell& other) : m_value((T)other) {}
    RelaxedCell& operator=(const RelaxedCell& other) { return *this = (T)other; }
    RelaxedCell& operator=(T v) {
        m_value.store(v, std::memory_order_relaxed);
        return *this;
    }
    operator T() const { return m_value.load(std::memory_order_relaxed); }

private:
    std::atomic<T> m_value{};
};

}

#endif

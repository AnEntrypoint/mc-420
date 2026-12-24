#ifndef ALOOP_MOVES_JOURNAL_H
#define ALOOP_MOVES_JOURNAL_H

#include "../dsp/sample_pool.h"
#include "../storage/loop_lanes.h"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace aloop {

class MovesJournal {
public:
    static constexpr unsigned kAtMostEveryMs = 250;
    static constexpr size_t kLargestFile = 32u << 20;

    explicit MovesJournal(int loopers) : m_path(besideTheSharedPool()) {
        std::string text;
        StoredMoves before;
        if (on() && access(m_path.c_str(), F_OK) == 0 && readTextFile(m_path, text, kLargestFile) && movesFrom(text, loopers, before)) m_before = std::move(before);
    }
    MovesJournal(const MovesJournal&) = delete;
    MovesJournal& operator=(const MovesJournal&) = delete;
    ~MovesJournal() {
        if (!m_writer.joinable()) return;
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_ends = true;
        }
        m_wake.notify_one();
        m_writer.join();
    }

    bool on() const { return !m_path.empty(); }
    StoredMoves takeWhatWasBefore() { return std::exchange(m_before, StoredMoves{}); }

    void keep(StoredMoves&& moves) {
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            m_next = std::move(moves);
        }
        if (!m_writer.joinable()) m_writer = std::thread([this] { writeEach(); });
        m_wake.notify_one();
    }

private:
    static std::string besideTheSharedPool() {
        const char* const pool = std::getenv(SamplePool::kSharedPathVariable);
        return pool && *pool ? std::string(pool) + "-moves" : std::string();
    }

    static void giveWayToTheSound() {
        const sched_param ordinary{};
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary);
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
    }

    void writeEach() {
        giveWayToTheSound();
        std::unique_lock<std::mutex> lock(m_mutex);
        for (;;) {
            m_wake.wait(lock, [this] { return m_next || m_ends; });
            if (!m_next) return;
            const StoredMoves moves = std::move(*m_next);
            m_next.reset();
            lock.unlock();
            replaceFile(movesJson(moves));
            lock.lock();
        }
    }

    void replaceFile(const std::string& text) const {
        const std::string fresh = m_path + "-new";
        FILE* const f = std::fopen(fresh.c_str(), "w");
        if (!f) return;
        const bool whole = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        if (std::fclose(f) == 0 && whole) std::rename(fresh.c_str(), m_path.c_str());
    }

    const std::string m_path;
    StoredMoves m_before;
    std::thread m_writer;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::optional<StoredMoves> m_next;
    bool m_ends = false;
};

}

#endif

#ifndef ALOOP_TEST_FAKE_ABLETON_LINK_HPP
#define ALOOP_TEST_FAKE_ABLETON_LINK_HPP

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace ableton {
namespace fake {

inline int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

struct Timeline {
    double  tempo      = 120.0;
    double  beatOrigin = 0.0;
    int64_t timeOrigin = 0;

    double beatAt(int64_t micros) const { return beatOrigin + (double)(micros - timeOrigin) * tempo / 60e6; }
    int64_t timeAt(double beat) const { return timeOrigin + (int64_t)std::llround((beat - beatOrigin) * 60e6 / tempo); }
};

struct Commit {
    double          tempo = 0.0;
    std::thread::id thread;
};

struct World {
    std::mutex lock;
    Timeline timeline;
    std::vector<Commit> commits;
    std::size_t peers = 0;
    std::function<void(std::size_t)> peersChanged;
    std::function<void(double)> tempoChanged;
    std::atomic<int64_t> clockStepMicros{0};
    std::atomic<int64_t> clockOffsetMicros{0};
    std::atomic<bool> commitHeld{false};
    std::atomic<bool> heldCommitReleased{false};
    std::atomic<int> heldCommits{0};
    std::atomic<int> heldCommitsTimedOut{0};
};

inline World& world() {
    static World w;
    return w;
}

inline thread_local bool t_holdNextCommit = false;

inline int64_t linkClockMicros() {
    World& w = world();
    const int64_t step = w.clockStepMicros.load(std::memory_order_relaxed);
    if (step <= 0) return monotonicMicros() + w.clockOffsetMicros.load(std::memory_order_relaxed);
    return monotonicMicros() + w.clockOffsetMicros.fetch_add(step, std::memory_order_relaxed) + step;
}

inline void advanceLinkClockOnEveryRead(int64_t stepMicros) { world().clockStepMicros.store(stepMicros, std::memory_order_relaxed); }

inline void holdNextCommitOnThisThread() {
    world().commitHeld.store(false);
    world().heldCommitReleased.store(false);
    t_holdNextCommit = true;
}

inline bool waitUntilCommitHeld(int64_t timeoutMicros) {
    const int64_t until = monotonicMicros() + timeoutMicros;
    while (!world().commitHeld.load(std::memory_order_acquire)) {
        if (monotonicMicros() > until) return false;
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return true;
}

inline void releaseHeldCommit() { world().heldCommitReleased.store(true, std::memory_order_release); }

inline Timeline sessionTimeline() {
    World& w = world();
    const std::lock_guard<std::mutex> guard(w.lock);
    return w.timeline;
}

inline double sessionTempo() { return sessionTimeline().tempo; }

inline std::vector<Commit> commits() {
    World& w = world();
    const std::lock_guard<std::mutex> guard(w.lock);
    return w.commits;
}

inline void setPeers(std::size_t peers) {
    World& w = world();
    std::function<void(std::size_t)> changed;
    {
        const std::lock_guard<std::mutex> guard(w.lock);
        w.peers = peers;
        changed = w.peersChanged;
    }
    if (changed) changed(peers);
}

inline void peerSetsTempo(double bpm) {
    World& w = world();
    std::function<void(double)> changed;
    {
        const std::lock_guard<std::mutex> guard(w.lock);
        const int64_t now = linkClockMicros();
        w.timeline = Timeline{bpm, w.timeline.beatAt(now), now};
        changed = w.tempoChanged;
    }
    if (changed) changed(bpm);
}

}

class Link {
public:
    class Clock {
    public:
        std::chrono::microseconds micros() const { return std::chrono::microseconds(fake::linkClockMicros()); }
    };

    class SessionState {
    public:
        double tempo() const { return timeline.tempo; }
        void setTempo(double bpm, std::chrono::microseconds atTime) {
            timeline = fake::Timeline{bpm, timeline.beatAt(atTime.count()), atTime.count()};
        }
        double beatAtTime(std::chrono::microseconds time, double) const { return timeline.beatAt(time.count()); }
        double phaseAtTime(std::chrono::microseconds time, double quantum) const {
            const double phase = std::fmod(timeline.beatAt(time.count()), quantum);
            return phase < 0.0 ? phase + quantum : phase;
        }
        std::chrono::microseconds timeAtBeat(double beat, double) const { return std::chrono::microseconds(timeline.timeAt(beat)); }
        void forceBeatAtTime(double beat, std::chrono::microseconds time, double) {
            timeline.beatOrigin = beat;
            timeline.timeOrigin = time.count();
        }

        fake::Timeline timeline;
    };

    explicit Link(double bpm) {
        fake::World& w = fake::world();
        const std::lock_guard<std::mutex> guard(w.lock);
        w.timeline = fake::Timeline{bpm, 0.0, fake::linkClockMicros()};
        w.commits.clear();
        w.peers = 0;
    }

    ~Link() {
        fake::World& w = fake::world();
        const std::lock_guard<std::mutex> guard(w.lock);
        w.peersChanged = nullptr;
        w.tempoChanged = nullptr;
    }

    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    void enable(bool on) { enabled_ = on; }
    bool isEnabled() const { return enabled_; }
    void enableStartStopSync(bool) {}

    template <class Callback>
    void setNumPeersCallback(Callback callback) {
        fake::World& w = fake::world();
        const std::lock_guard<std::mutex> guard(w.lock);
        w.peersChanged = callback;
    }

    template <class Callback>
    void setTempoCallback(Callback callback) {
        fake::World& w = fake::world();
        const std::lock_guard<std::mutex> guard(w.lock);
        w.tempoChanged = callback;
    }

    std::size_t numPeers() const {
        fake::World& w = fake::world();
        const std::lock_guard<std::mutex> guard(w.lock);
        return w.peers;
    }

    Clock clock() const { return Clock{}; }

    SessionState captureAppSessionState() const {
        fake::World& w = fake::world();
        SessionState state;
        const std::lock_guard<std::mutex> guard(w.lock);
        state.timeline = w.timeline;
        return state;
    }

    void commitAppSessionState(SessionState state) {
        fake::World& w = fake::world();
        if (fake::t_holdNextCommit) {
            fake::t_holdNextCommit = false;
            w.commitHeld.store(true, std::memory_order_release);
            const int64_t until = fake::monotonicMicros() + 2000000;
            while (!w.heldCommitReleased.load(std::memory_order_acquire)) {
                if (fake::monotonicMicros() > until) {
                    w.heldCommitsTimedOut.fetch_add(1);
                    break;
                }
                std::this_thread::sleep_for(std::chrono::microseconds(50));
            }
            w.heldCommits.fetch_add(1);
        }
        const std::lock_guard<std::mutex> guard(w.lock);
        w.timeline = state.timeline;
        w.commits.push_back(fake::Commit{state.timeline.tempo, std::this_thread::get_id()});
    }

private:
    bool enabled_ = false;
};

}

#endif

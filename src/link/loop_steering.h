#ifndef ALOOP_LOOP_STEERING_H
#define ALOOP_LOOP_STEERING_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace aloop {

struct LoopPhase {
    int64_t atMicros   = 0;
    double  phaseBeats = 0.0;
    double  loopBeats  = 0.0;

    static constexpr int64_t kFreshMicros = 100000;
    bool fresh(int64_t now) const { return loopBeats >= 1.0 && now - atMicros > -kFreshMicros && now - atMicros < kFreshMicros; }

    double errorBeats(int64_t now, double bpm, double linkPhaseBeats) const {
        const double heard = phaseBeats + (double)(now - atMicros) * 1e-6 * bpm / 60.0;
        const double half = loopBeats * 0.5;
        const double e = std::fmod(heard - linkPhaseBeats + half, loopBeats);
        return (e < 0.0 ? e + loopBeats : e) - half;
    }
};

class LoopPhaseCell {
public:
    void write(const LoopPhase& p) {
        const uint32_t s = m_seq.load(std::memory_order_relaxed);
        m_seq.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        m_at.store(p.atMicros, std::memory_order_relaxed);
        m_phase.store(p.phaseBeats, std::memory_order_relaxed);
        m_loop.store(p.loopBeats, std::memory_order_relaxed);
        m_seq.store(s + 2, std::memory_order_release);
    }

    LoopPhase read() const {
        for (int attempt = 0; attempt < 8; attempt++) {
            const uint32_t s = m_seq.load(std::memory_order_acquire);
            const LoopPhase p{m_at.load(std::memory_order_relaxed), m_phase.load(std::memory_order_relaxed), m_loop.load(std::memory_order_relaxed)};
            std::atomic_thread_fence(std::memory_order_acquire);
            if (!(s & 1u) && m_seq.load(std::memory_order_relaxed) == s) return p;
        }
        return LoopPhase{};
    }

private:
    std::atomic<uint32_t> m_seq{0};
    std::atomic<int64_t>  m_at{0};
    std::atomic<double>   m_phase{0.0};
    std::atomic<double>   m_loop{0.0};
};

class LoopSteering {
public:
    static constexpr double kSmoothing = 0.25;
    static constexpr double kPull = 0.25;
    static constexpr double kLargestStepSeconds = 0.002;
    static constexpr double kIgnoredSeconds = 0.00005;

    void reset() { m_primed = false; }

    double stepBeats(double errorBeats, double loopBeats, double bpm) {
        if (!m_primed || loopBeats != m_loopBeats) {
            m_primed = true;
            m_loopBeats = loopBeats;
            m_error = 0.0;
        }
        m_error += kSmoothing * (errorBeats - m_error);
        const double beatsPerSecond = bpm / 60.0;
        if (std::fabs(m_error) < kIgnoredSeconds * beatsPerSecond) return 0.0;
        const double largest = kLargestStepSeconds * beatsPerSecond;
        const double step = std::max(-largest, std::min(largest, m_error * kPull));
        m_error -= step;
        return step;
    }

private:
    bool   m_primed = false;
    double m_loopBeats = 0.0;
    double m_error = 0.0;
};

}

#endif
